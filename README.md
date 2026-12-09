# Bike-dock display

Live bike-share availability (Bay Wheels by default) + weather on an Elecrow
CrowPanel ESP32-S3 2.13" e-paper (v1.2). Sleeps until you turn the dial.

## Setup (macOS)

```sh
./setup.sh                                                # tools, into this folder
.venv/bin/python -I tools/find_stations.py <lat> <lon>    # stations near you
open -e bikedock/my_settings.h                               # Wi-Fi, stations, weather
./upload bikedock                                         # flash over USB
```

**`bikedock/my_settings.h` is required for live data.** It's git-ignored; `setup.sh`
creates it from `my_settings.example.h`. Without it you get demo numbers.

## Controls

Dial: change screen / wake · MENU: screen 1 · EXIT: off/on

## Notes

- `./monitor --reset` shows the board's log.
- No USB driver needed: `tools/ch340url/` talks to the CH340 chip directly.
- `EPD*`, `epd_spi.*`, `EPDfont.h` are adapted from
  [Elecrow's examples](https://github.com/Elecrow-RD/CrowPanel-ESP32-2.13-E-paper-HMI-Display-with-122-250)
  (no license stated).
