#pragma once
#include <stdint.h>

// Personal values (Wi-Fi, stations, weather location, time zone) live in
// my_settings.h, which git ignores. Copy my_settings.example.h to get started.
#if __has_include("my_settings.h")
#include "my_settings.h"
#else
#warning "bikedock/my_settings.h not found: building in DEMO mode. Copy my_settings.example.h to my_settings.h and fill it in (or run ./setup.sh)."
#include "my_settings.example.h"
#endif

// ---- Stations shown on screens 1..N ----
struct StationCfg {
  const char *id;    // GBFS station_id
  const char *name;  // shown in the header
};
static const StationCfg STATIONS[] = {MY_STATIONS};
static const int NUM_STATIONS = sizeof(STATIONS) / sizeof(STATIONS[0]);
static const int NUM_SCREENS = NUM_STATIONS + 1;  // + weather screen

// ---- Data feeds ----
#ifndef STATUS_URL
#define STATUS_URL "https://gbfs.lyft.com/gbfs/2.3/bay/en/station_status.json"  // Bay Wheels
#endif
#define WEATHER_URL "https://wttr.in/" WEATHER_LOCATION "?format=j2"

// ---- Sleep ----
// The board deep-sleeps (screen keeps its picture) and wakes when you turn or
// press the dial, or press MENU/EXIT. It goes back to sleep after this long
// without a button press.
static const uint32_t AWAKE_MS = 30UL * 1000;

// ---- Clock ----
#ifndef TZ_INFO
#define TZ_INFO "PST8PDT,M3.2.0,M11.1.0"
#endif

// ---- Board pins (Elecrow CrowPanel 2.13" v1.2) ----
static const int PIN_SCREEN_POWER = 7;
static const int PIN_POWER_LED = 19;
static const int PIN_OFF = 1;        // EXIT button  -> turn off / on
static const int PIN_TO_FIRST = 2;   // MENU button  -> back to screen 1
static const int PIN_DIAL_UP = 6;    // rotary switch up   -> previous screen
static const int PIN_DIAL_DOWN = 4;  // rotary switch down -> next screen
static const int PIN_DIAL_PRESS = 5; // rotary switch press -> refresh now

// The v1.2 panel is wired mirrored left-to-right relative to Elecrow's pixel
// mapping. Set to 0 if everything (text included) shows up backwards.
#define MIRROR_X 1
