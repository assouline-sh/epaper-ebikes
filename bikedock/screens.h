#pragma once
#include "bikedata.h"

// Pass this as `status` to show the ASCII bike in the footer instead of text.
#define BIKE_STATUS "\x01bike"
// Pixels the bike moves per animation frame.
#define BIKE_STEP 32

// Draw into memory. `status` is the bottom-left line (e.g. "Updated 7:42 PM").
void drawStationScreen(int index, const Live &live, const char *status);
void drawWeatherScreen(int index, const Weather &wx, const char *status);

// "Off" picture: one large ASCII bike in the middle.
void drawOffScreen();

// Sends the drawn picture to the panel. fast = quick, no flash (~0.3 s) but
// leaves faint ghosting; full = ~1 s with a flash, perfectly clean.
void showOnPanel(bool fast = false);

// Before deep sleep: one full refresh if fast refreshes left ghosting, then
// put the panel to sleep.
void panelCleanupAndSleep();

// While fetching: the bike rides across the footer using fast refreshes.
// Call after drawing a screen with BIKE_STATUS; stop before drawing again.
void startBikeAnimation();
void stopBikeAnimation();

// Debug: send the current picture over serial (see tools/screenshot.py).
void dumpCanvas();
