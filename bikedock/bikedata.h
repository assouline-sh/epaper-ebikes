#pragma once
#include <Arduino.h>

#include "config.h"

// Live numbers for one station.
struct Live {
  bool valid = false;  // false = station not found in the feed (yet)
  int16_t classic = 0; // regular bikes available
  int16_t ebikes = 0;  // e-bikes available
  int16_t docks = 0;   // empty docks
  bool renting = true;
  bool returning = true;

  bool operator==(const Live &o) const {
    return valid == o.valid && classic == o.classic && ebikes == o.ebikes &&
           docks == o.docks && renting == o.renting && returning == o.returning;
  }
  bool operator!=(const Live &o) const { return !(*this == o); }
};

// Current weather (from wttr.in).
struct Weather {
  bool valid = false;
  int16_t tempF = 0, feelsF = 0, highF = 0, lowF = 0, windMph = 0, humidity = 0;
  char desc[32] = "";   // e.g. "Partly cloudy"
  char windDir[4] = ""; // e.g. "NNW"

  bool operator==(const Weather &o) const {
    return valid == o.valid && tempF == o.tempF && feelsF == o.feelsF && highF == o.highF &&
           lowF == o.lowF && windMph == o.windMph && humidity == o.humidity &&
           strcmp(desc, o.desc) == 0 && strcmp(windDir, o.windDir) == 0;
  }
  bool operator!=(const Weather &o) const { return !(*this == o); }
};

bool wifiConfigured();
bool wifiConnect(uint32_t timeoutMs);
bool wifiConnected();
void wifiOff();

// Downloads station_status.json and fills `out`. Returns true on success.
bool fetchStatus(Live out[NUM_STATIONS]);

// Downloads current weather from wttr.in. Returns true on success.
bool fetchWeather(Weather &out);

// Fake numbers for demo mode (no Wi-Fi configured).
void demoData(Live out[NUM_STATIONS], Weather &wx);
