#pragma once
// ============================================================================
//  Your personal settings. Copy this file to my_settings.h (same folder) and
//  fill it in. my_settings.h is ignored by git, so none of it gets committed.
//  Without my_settings.h the display runs in demo mode with made-up numbers.
// ============================================================================

// ---- Wi-Fi (2.4 GHz networks only) ----
#define WIFI_SSID "your-network-name"
#define WIFI_PASSWORD "your-password"

// ---- Your stations (one screen each, up to 3 fit the page dots nicely) ----
// Find the ones near you:   .venv/bin/python -I tools/find_stations.py <lat> <lon>
// and paste the lines it prints here. Format: {"GBFS station_id", "Name on screen"},
#define MY_STATIONS                                            \
  {"replace-with-station-id-1", "First station"},              \
  {"replace-with-station-id-2", "Second station"},             \
  {"replace-with-station-id-3", "Third station"},

// ---- Weather (wttr.in) ----
// A place name ("San+Francisco") or rough coordinates ("37.8,-122.4").
// Coarse is fine (and keeps your exact location out of the request).
#define WEATHER_LOCATION "San+Francisco"
#define WEATHER_TITLE "Weather"  // title on the weather screen

// ---- Time zone (POSIX TZ string) for the "Updated 7:42 PM" clock ----
#define TZ_INFO "PST8PDT,M3.2.0,M11.1.0"  // US Pacific, with daylight saving

// ---- Bike share feed (optional) ----
// Default is Bay Wheels. Other Lyft-run systems use the same layout, e.g.
// https://gbfs.lyft.com/gbfs/2.3/bkn/en/station_status.json (Citi Bike).
// #define STATUS_URL "https://gbfs.lyft.com/gbfs/2.3/bay/en/station_status.json"
