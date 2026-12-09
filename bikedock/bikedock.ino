// Bike-dock display: live Bay Wheels availability + weather on an Elecrow
// CrowPanel ESP32-S3 2.13" e-paper (v1.2), running on battery.
//
// The board spends almost all its time in deep sleep (the e-paper keeps its
// picture with no power). Turning or pressing the dial wakes it:
//
//   Dial down / up  -> next / previous screen
//   Dial press      -> wake only (data is fetched on every wake)
//   MENU            -> back to the first screen
//   EXIT            -> turn off (screen shows a bike; EXIT or the dial turns it back on)
//
// On waking it shows the requested screen straight away using the saved
// numbers, fetches fresh data over Wi-Fi, and goes back to sleep after
// AWAKE_MS without a button press.
//
// Screens 1-3: your stations. Screen 4: weather (wttr.in).
#include <Arduino.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <soc/gpio_reg.h>
#include <time.h>

#include "bikedata.h"
#include "config.h"
#include "screens.h"

// ---------- state that survives deep sleep (kept in RTC memory) ----------
static const uint32_t STATE_MAGIC = 0xB1CE0005;  // change if the struct below changes
struct SavedState {
  uint32_t magic;
  int8_t screen;
  bool off;  // turned off with the off button (EXIT)
  bool haveData;
  bool lastFetchOk;
  char lastOkTime[16];  // e.g. "7:42 PM"
  Live live[NUM_STATIONS];
  Weather wx;
  // what is on the panel right now, so we only redraw when something changed
  int8_t drawnScreen;
  char drawnKey[96];
};
RTC_DATA_ATTR static SavedState st;

// ---------- buttons ----------
static const int BUTTON_PINS[] = {PIN_DIAL_UP, PIN_DIAL_DOWN, PIN_DIAL_PRESS, PIN_OFF, PIN_TO_FIRST};
static const int NUM_BUTTONS = 5;

// Presses while awake are caught by interrupts, so none are lost during a refresh.
static volatile int8_t navDelta = 0;
static volatile bool otherPressed = false;  // dial press: just keeps it awake
static volatile bool offPressed = false;    // EXIT: turn off
static volatile bool toFirstPressed = false;
// Debouncing: a mechanical switch "bounces" (rapid on/off) for a few ms when it
// is pressed AND when it springs back. We count a press only on the first
// contact after the switch has been fully released (steady HIGH) for at
// least RELEASE_MS. So one physical click = exactly one step.
static const uint32_t RELEASE_MS = 40;
static volatile bool held[NUM_BUTTONS];
static volatile uint32_t releasedAt[NUM_BUTTONS];

static inline bool IRAM_ATTR pinIsLow(int pin) {
  return ((REG_READ(GPIO_IN_REG) >> pin) & 1) == 0;  // safe to call inside an interrupt
}

// Returns true once per real press of button `slot`.
static bool IRAM_ATTR pressEvent(int slot) {
  uint32_t now = millis();
  if (pinIsLow(BUTTON_PINS[slot])) {
    if (!held[slot] && now - releasedAt[slot] >= RELEASE_MS) {
      held[slot] = true;
      return true;
    }
  } else {
    held[slot] = false;  // released (or a bounce): it must stay released for RELEASE_MS
    releasedAt[slot] = now;
  }
  return false;
}
static void IRAM_ATTR onUp() { if (pressEvent(0)) navDelta--; }
static void IRAM_ATTR onDown() { if (pressEvent(1)) navDelta++; }
static void IRAM_ATTR onPress() { if (pressEvent(2)) otherPressed = true; }
static void IRAM_ATTR onOffButton() { if (pressEvent(3)) offPressed = true; }
static void IRAM_ATTR onToFirst() { if (pressEvent(4)) toFirstPressed = true; }

static void setupButtons() {
  void (*handlers[])() = {onUp, onDown, onPress, onOffButton, onToFirst};
  uint32_t now = millis();
  for (int i = 0; i < NUM_BUTTONS; i++) {
    rtc_gpio_deinit((gpio_num_t)BUTTON_PINS[i]);  // back to normal GPIO after sleep
    pinMode(BUTTON_PINS[i], INPUT_PULLUP);        // buttons read LOW when pressed
    // The click that woke us may still be held: it must be released before it counts again.
    held[i] = digitalRead(BUTTON_PINS[i]) == LOW;
    releasedAt[i] = now;
    attachInterrupt(digitalPinToInterrupt(BUTTON_PINS[i]), handlers[i], CHANGE);
  }
}

static bool anyButtonDown() {
  for (int i = 0; i < NUM_BUTTONS; i++)
    if (digitalRead(BUTTON_PINS[i]) == LOW) return true;
  return false;
}

// ---------- runtime (not saved) ----------
static bool demoMode = false;
static bool fetching = false;   // shows "Updating..." while true
static uint32_t lastActivityMs = 0;

static void nowString(char *buf, size_t len) {
  struct tm t;
  if (getLocalTime(&t, 0) && t.tm_year > 120) {
    strftime(buf, len, "%l:%M %p", &t);  // "%l" = hour without leading zero
    if (buf[0] == ' ') memmove(buf, buf + 1, strlen(buf));
  } else {
    strlcpy(buf, "--:--", len);  // clock not set yet
  }
}

static String statusText() {
  if (fetching) return BIKE_STATUS;  // the bike rides while we fetch
  if (demoMode) return "Demo (no Wi-Fi set)";
  if (!st.haveData) return "No data - check Wi-Fi";
  if (!st.lastFetchOk) return String("Offline, as of ") + st.lastOkTime;
  return String("Updated ") + st.lastOkTime;
}

// A short text describing everything on the screen; if it hasn't changed, skip the redraw.
static String screenKey(int screen, const String &status) {
  char buf[96];
  if (screen < NUM_STATIONS) {
    const Live &l = st.live[screen];
    snprintf(buf, sizeof(buf), "%d|%d|%d|%d|%d|%d|%d|", screen, l.valid, l.classic, l.ebikes,
             l.docks, l.renting, l.returning);
  } else {
    const Weather &w = st.wx;
    snprintf(buf, sizeof(buf), "%d|%d|%d|%d|%d|%d|%d|%s|", screen, w.valid, w.tempF, w.feelsF,
             w.highF, w.lowF, w.windMph, w.desc);
  }
  return String(buf) + status;
}

// Returns true if the screen was redrawn.
static bool redrawIfNeeded(bool force) {
  String status = statusText();
  String key = screenKey(st.screen, status);
  if (!force && st.drawnScreen == st.screen && key == st.drawnKey) return false;

  Serial.printf("draw: screen %d, \"%s\"\n", st.screen + 1, status.c_str());
  if (st.screen < NUM_STATIONS)
    drawStationScreen(st.screen, st.live[st.screen], status.c_str());
  else
    drawWeatherScreen(st.screen, st.wx, status.c_str());
  showOnPanel(false);  // full refresh: clean picture (fast refresh leaves ghosts on this panel)
  st.drawnScreen = st.screen;
  strlcpy(st.drawnKey, key.c_str(), sizeof(st.drawnKey));
  return true;
}

// ---------- weather in parallel ----------
static Weather wxResult;
static bool wxOk = false;
static SemaphoreHandle_t wxDone = nullptr;

static void weatherTask(void *) {
  wxOk = fetchWeather(wxResult);
  xSemaphoreGive(wxDone);
  vTaskDelete(nullptr);
}

static void startWeatherFetch() {
  if (!wxDone) wxDone = xSemaphoreCreateBinary();
  xTaskCreatePinnedToCore(weatherTask, "weather", 12288, nullptr, 1, nullptr, 1);
}

static bool finishWeatherFetch(Weather &out) {
  xSemaphoreTake(wxDone, portMAX_DELAY);
  if (wxOk) out = wxResult;
  return wxOk;
}

static void refreshData() {
  fetching = true;
  redrawIfNeeded(false);  // screen with the bike in the footer
  startBikeAnimation();
  bool ok = false;
  if (demoMode) {
    delay(4000);  // pretend to fetch, so the animation can be seen
    demoData(st.live, st.wx);
    ok = true;
  } else if (wifiConnect(12000)) {
    // Weather downloads in a background task while we get the bike numbers.
    startWeatherFetch();
    bool bikesOk = fetchStatus(st.live);
    bool wxOk = finishWeatherFetch(st.wx);
    ok = bikesOk || wxOk;
  }
  Serial.printf("fetch: done %lu ms after wake\n", (unsigned long)millis());
  stopBikeAnimation();
  st.drawnKey[0] = 0;  // the panel now shows a moved bike; force the final redraw
  fetching = false;
  st.lastFetchOk = ok;
  if (ok) {
    st.haveData = true;
    nowString(st.lastOkTime, sizeof(st.lastOkTime));
  }
  // Wi-Fi stays on while awake (another refresh might come); it's off in sleep.
}

// off = true: only the off button (EXIT) or the dial wake it (not MENU).
static void goToSleep(bool off = false) {
  Serial.println(off ? "sleep: turned off, EXIT or dial turns it on"
                     : "sleep: going to deep sleep, turn the dial to wake");
  uint32_t t = millis();
  while (anyButtonDown() && millis() - t < 5000) delay(10);  // don't wake instantly
  wifiOff();
  panelCleanupAndSleep();
  digitalWrite(PIN_POWER_LED, LOW);
  digitalWrite(PIN_SCREEN_POWER, LOW);  // panel keeps its picture without power

  uint64_t mask = 0;
  for (int i = 0; i < NUM_BUTTONS; i++) {
    gpio_num_t pin = (gpio_num_t)BUTTON_PINS[i];
    if (!(off && BUTTON_PINS[i] == PIN_TO_FIRST)) mask |= 1ULL << pin;
    rtc_gpio_init(pin);
    rtc_gpio_set_direction(pin, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pullup_en(pin);  // keep buttons reading HIGH while asleep
    rtc_gpio_pulldown_dis(pin);
  }
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // needed for the pull-ups
  esp_sleep_enable_ext1_wakeup_io(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  Serial.flush();
  esp_deep_sleep_start();
}

static void turnOff() {
  Serial.println("off: off button pressed");
  stopBikeAnimation();
  st.off = true;
  drawOffScreen();
  showOnPanel();
  st.drawnScreen = -1;  // whatever we show next must be drawn fresh
  goToSleep(true);
}

static void applyNav(int8_t delta, bool toFirst) {
  if (toFirst) st.screen = 0;
  if (delta) st.screen = ((st.screen + delta) % NUM_SCREENS + NUM_SCREENS) % NUM_SCREENS;
}

void setup() {
  Serial.begin(115200);
  setenv("TZ", TZ_INFO, 1);  // the clock keeps running in deep sleep; the time zone doesn't
  tzset();

  pinMode(PIN_POWER_LED, OUTPUT);
  digitalWrite(PIN_POWER_LED, HIGH);
  pinMode(PIN_SCREEN_POWER, OUTPUT);
  digitalWrite(PIN_SCREEN_POWER, HIGH);
  delay(10);

  demoMode = !wifiConfigured();

  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1 && st.magic == STATE_MAGIC) {
    uint64_t pins = esp_sleep_get_ext1_wakeup_status();
    Serial.printf("wake: button mask 0x%llx\n", pins);
    if (st.off) {
      st.off = false;  // turning back on: same screen as before
      Serial.println("on: turned back on");
    } else if (pins & (1ULL << PIN_OFF)) {
      turnOff();  // off button while napping = turn off (doesn't return)
    } else {
      if (pins & (1ULL << PIN_DIAL_DOWN)) applyNav(+1, false);
      if (pins & (1ULL << PIN_DIAL_UP)) applyNav(-1, false);
      if (pins & (1ULL << PIN_TO_FIRST)) applyNav(0, true);
    }
  } else {
    Serial.println("bikedock: power on / reset");
    memset(&st, 0, sizeof(st));
    st.magic = STATE_MAGIC;
    st.drawnScreen = -1;
  }
  if (demoMode) Serial.println("bikedock: Wi-Fi not set in my_settings.h -> demo mode");

  setupButtons();
  lastActivityMs = millis();

  refreshData();  // shows the requested screen at once (saved numbers + bike), then fetches
  redrawIfNeeded(false);
  lastActivityMs = millis();
}

void loop() {
  noInterrupts();
  int8_t delta = navDelta;
  navDelta = 0;
  bool other = otherPressed;
  otherPressed = false;
  bool doOff = offPressed;
  offPressed = false;
  bool doRefresh = false;  // only the 'r' debug command refreshes while awake
  bool doToFirst = toFirstPressed;
  toFirstPressed = false;
  interrupts();

  // Debug commands over USB: n = next, p = previous, r = refresh, d = dump picture,
  // s = sleep now, o = turn off, k = stay awake (for testing)
  static bool keepAwake = false;
  bool doDump = false, sleepNow = false;
  while (Serial.available()) {
    switch (Serial.read()) {
      case 'n': delta++; break;
      case 'p': delta--; break;
      case 'r': doRefresh = true; break;
      case 'd': doDump = true; break;
      case 's': sleepNow = true; break;
      case 'o': doOff = true; break;
      case 'y': {  // debug: cycle sky clock / day / night
        extern int skyOverride;
        skyOverride = skyOverride == 1 ? -1 : skyOverride + 1;
        Serial.printf("debug: sky override %d\n", skyOverride);
        break;
      }
      case 'l':  // preview the loading picture of this screen (memory only, for 'd')
        if (st.screen < NUM_STATIONS) drawStationScreen(st.screen, st.live[st.screen], BIKE_STATUS);
        else drawWeatherScreen(st.screen, st.wx, BIKE_STATUS);
        break;
      case 'k': keepAwake = true; Serial.println("debug: staying awake"); break;
    }
  }

  if (doOff) turnOff();  // doesn't return
  if (delta || other || doRefresh || doToFirst) lastActivityMs = millis();
  applyNav(delta, doToFirst);
  if (delta || doToFirst) Serial.printf("button: screen -> %d\n", st.screen + 1);
  if (doRefresh) Serial.println("debug: refresh");

  bool drew = redrawIfNeeded(false);
  if (doRefresh) refreshData();  // debug only; every wake already fetches fresh data
  redrawIfNeeded(false);
  if (drew) {
    // Ignore dial clicks made while the screen was changing (~1 s): otherwise a
    // click during the flash carries you one screen further than you meant.
    noInterrupts();
    navDelta = 0;
    interrupts();
  }
  if (doDump) dumpCanvas();

  if (sleepNow || (!keepAwake && millis() - lastActivityMs > AWAKE_MS)) goToSleep();
  delay(20);
}
