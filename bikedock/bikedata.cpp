#include "bikedata.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>

#include "certs.h"


// Remembered across deep sleep so reconnecting skips the network scan (faster
// wake-ups, less battery).
RTC_DATA_ATTR static uint8_t savedBssid[6];
RTC_DATA_ATTR static int32_t savedChannel = 0;

bool wifiConfigured() {
  return strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "your-network-name") != 0;
}

bool wifiConnected() { return WiFi.status() == WL_CONNECTED; }

static bool waitConnected(uint32_t timeoutMs) {
  uint32_t start = millis();
  while (!wifiConnected() && millis() - start < timeoutMs) delay(50);
  return wifiConnected();
}

bool wifiConnect(uint32_t timeoutMs) {
  if (wifiConnected()) return true;
  uint32_t start = millis();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  bool ok = false;
  if (savedChannel > 0) {  // fast path: same access point as last time
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD, savedChannel, savedBssid);
    ok = waitConnected(min<uint32_t>(timeoutMs, 4000));
    if (!ok) {
      Serial.println("wifi: fast reconnect failed, scanning");
      WiFi.disconnect();
      savedChannel = 0;
    }
  }
  if (!ok) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    uint32_t used = millis() - start;
    ok = waitConnected(timeoutMs > used ? timeoutMs - used : 0);
  }
  if (!ok) {
    Serial.println("wifi: not connected");
    return false;
  }
  WiFi.setSleep(false);  // no radio naps between packets: much faster downloads
  memcpy(savedBssid, WiFi.BSSID(), 6);
  savedChannel = WiFi.channel();
  Serial.printf("wifi: connected in %lu ms, IP %s\n", (unsigned long)(millis() - start),
                WiFi.localIP().toString().c_str());
  configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");  // keep the clock right
  return true;
}

void wifiOff() {
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

// Reads an HTTPS download in blocks and *waits* for the next encrypted chunk
// (~16 KB each) to arrive, instead of giving up when none is ready yet.
// Works with ArduinoJson (it only needs read() and readBytes()).
// Set the clock from an HTTP "Date" header, e.g. "Wed, 09 Dec 2026 04:50:09 GMT".
// Right after power-on the internet clock (NTP) can take a few seconds; the
// Bay Wheels server already tells us the time, so use that if needed.
static void setClockFromHttpDate(const String &date) {
  if (time(nullptr) > 1700000000) return;  // clock already set
  int d, y, h, mi, sec;
  char mon[4] = "";
  if (sscanf(date.c_str(), "%*3s, %d %3s %d %d:%d:%d", &d, mon, &y, &h, &mi, &sec) != 6) return;
  const char *months = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *p = strstr(months, mon);
  if (!p) return;
  int m = (p - months) / 3 + 1;
  // days since 1970-01-01 (Howard Hinnant's days_from_civil)
  y -= m <= 2;
  int era = y / 400, yoe = y - era * 400;
  int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = (long)era * 146097 + doe - 719468;
  struct timeval tv = {(time_t)(days * 86400L + h * 3600L + mi * 60L + sec), 0};
  settimeofday(&tv, nullptr);
  Serial.println("clock: set from server time");
}

class PatientReader {
 public:
  PatientReader(WiFiClient &c, uint32_t timeoutMs) : c_(c), timeoutMs_(timeoutMs) {}

  int read() {
    if (pos_ == len_ && !fill()) return -1;
    return buf_[pos_++];
  }
  size_t readBytes(char *out, size_t n) {
    size_t i = 0;
    while (i < n) {
      int ch = read();
      if (ch < 0) break;
      out[i++] = (char)ch;
    }
    return i;
  }
  // Skip ahead until just after `text`. False if the download ended first.
  bool skipPast(const char *text) {
    size_t matched = 0, n = strlen(text);
    while (matched < n) {
      int ch = read();
      if (ch < 0) return false;
      matched = (ch == text[matched]) ? matched + 1 : (ch == text[0] ? 1 : 0);
    }
    return true;
  }
  // Next non-space character (e.g. ',' or ']'), or -1.
  int nextToken() {
    int ch;
    do ch = read(); while (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t');
    return ch;
  }

 private:
  bool fill() {
    uint32_t start = millis();
    while (true) {
      int avail = c_.available();
      if (avail > 0) {
        int got = c_.read(buf_, min<int>(avail, sizeof(buf_)));
        if (got > 0) {
          len_ = got;
          pos_ = 0;
          return true;
        }
      }
      if (!c_.connected() && c_.available() <= 0) return false;  // download finished
      if (millis() - start > timeoutMs_) return false;
      delay(2);
    }
  }
  WiFiClient &c_;
  uint32_t timeoutMs_;
  uint8_t buf_[1024];
  size_t pos_ = 0, len_ = 0;
};

bool fetchStatus(Live out[NUM_STATIONS]) {
  if (!wifiConnected()) return false;
  uint32_t t0 = millis();

  WiFiClientSecure client;
  client.setCACert(AMAZON_ROOT_CA1);  // only trust the real gbfs.lyft.com
  HTTPClient http;
  http.useHTTP10(true);  // plain (non-chunked) response, so we can stream-parse it
  http.setTimeout(15000);
  if (!http.begin(client, STATUS_URL)) return false;
  const char *wantHeaders[] = {"Date"};
  http.collectHeaders(wantHeaders, 1);
  int code = http.GET();
  setClockFromHttpDate(http.header("Date"));
  if (code != HTTP_CODE_OK) {
    Serial.printf("bikes: HTTP %d\n", code);
    http.end();
    return false;
  }

  // The feed lists ~600 stations. Rather than load it all into memory, walk
  // through the "stations" array one station at a time and keep ours.
  PatientReader s(*http.getStreamPtr(), 10000);
  if (!s.skipPast("\"stations\"") || !s.skipPast("[")) {
    Serial.println("bikes: no stations array");
    http.end();
    return false;
  }

  JsonDocument filter;
  filter["station_id"] = true;
  filter["num_bikes_available"] = true;
  filter["num_ebikes_available"] = true;
  filter["num_docks_available"] = true;
  filter["is_renting"] = true;
  filter["is_returning"] = true;

  Live fresh[NUM_STATIONS];
  int found = 0, seen = 0;
  JsonDocument doc;
  do {
    DeserializationError err = deserializeJson(doc, s, DeserializationOption::Filter(filter));
    if (err) {
      Serial.printf("bikes: JSON error after %d stations: %s\n", seen, err.c_str());
      break;
    }
    seen++;
    const char *id = doc["station_id"] | "";
    for (int i = 0; i < NUM_STATIONS; i++) {
      if (fresh[i].valid || strcmp(id, STATIONS[i].id) != 0) continue;
      int bikes = doc["num_bikes_available"] | 0;
      fresh[i].ebikes = doc["num_ebikes_available"] | 0;
      fresh[i].classic = max(0, bikes - fresh[i].ebikes);
      fresh[i].docks = doc["num_docks_available"] | 0;
      fresh[i].renting = (doc["is_renting"] | 1) != 0;
      fresh[i].returning = (doc["is_returning"] | 1) != 0;
      fresh[i].valid = true;
      found++;
    }
  } while (found < NUM_STATIONS && s.nextToken() == ',');
  http.end();

  Serial.printf("bikes: found %d/%d stations (scanned %d) in %lu ms\n", found, NUM_STATIONS, seen,
                (unsigned long)(millis() - t0));
  if (found == 0) return false;
  for (int i = 0; i < NUM_STATIONS; i++) out[i] = fresh[i];
  return true;
}

bool fetchWeather(Weather &out) {
  if (!wifiConnected()) return false;
  uint32_t t0 = millis();

  WiFiClientSecure client;
  client.setCACert(ISRG_ROOT_X1);  // wttr.in uses Let's Encrypt
  HTTPClient http;
  http.setTimeout(15000);
  http.setUserAgent("curl/8 (bike-dock-display)");  // wttr.in answers curl-style clients best
  if (!http.begin(client, WEATHER_URL)) return false;
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("weather: HTTP %d\n", code);
    http.end();
    return false;
  }
  String body = http.getString();  // ~3 KB
  http.end();

  JsonDocument filter;
  JsonObject cc = filter["current_condition"].add<JsonObject>();
  cc["temp_F"] = true;
  cc["FeelsLikeF"] = true;
  cc["humidity"] = true;
  cc["windspeedMiles"] = true;
  cc["winddir16Point"] = true;
  cc["weatherDesc"][0]["value"] = true;
  JsonObject day = filter["weather"].add<JsonObject>();
  day["maxtempF"] = true;
  day["mintempF"] = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err || doc["current_condition"][0].isNull()) {
    Serial.printf("weather: bad response (%s): %.60s\n", err.c_str(), body.c_str());
    return false;
  }
  JsonObject c = doc["current_condition"][0];
  JsonObject d = doc["weather"][0];
  Weather w;  // wttr.in sends numbers as strings, e.g. "58"
  w.tempF = atoi(c["temp_F"] | "0");
  w.feelsF = atoi(c["FeelsLikeF"] | "0");
  w.humidity = atoi(c["humidity"] | "0");
  w.windMph = atoi(c["windspeedMiles"] | "0");
  w.highF = atoi(d["maxtempF"] | "0");
  w.lowF = atoi(d["mintempF"] | "0");
  strlcpy(w.windDir, c["winddir16Point"] | "", sizeof(w.windDir));
  String desc = c["weatherDesc"][0]["value"] | "";
  desc.trim();
  strlcpy(w.desc, desc.c_str(), sizeof(w.desc));
  w.valid = true;
  out = w;
  Serial.printf("weather: %dF (feels %d), %s, H%d L%d in %lu ms\n", w.tempF, w.feelsF, w.desc,
                w.highF, w.lowF, (unsigned long)(millis() - t0));
  return true;
}

void demoData(Live out[NUM_STATIONS], Weather &wx) {
  const int demo[3][3] = {{3, 1, 25}, {5, 14, 8}, {4, 1, 20}};
  for (int i = 0; i < NUM_STATIONS; i++) {
    out[i].valid = true;
    out[i].classic = demo[i % 3][0];
    out[i].ebikes = demo[i % 3][1];
    out[i].docks = demo[i % 3][2];
  }
  wx.valid = true;
  wx.tempF = 58; wx.feelsF = 55; wx.highF = 60; wx.lowF = 47; wx.windMph = 9; wx.humidity = 58;
  strlcpy(wx.desc, "Partly cloudy", sizeof(wx.desc));
  strlcpy(wx.windDir, "WNW", sizeof(wx.windDir));
}
