#!/bin/sh
# One-time setup: installs everything into this folder (nothing system-wide).
#   arduino-cli -> bin/   ESP32 tools + libraries -> .arduino/ (~4 GB)
#   Python helpers (USB access, esptool) -> .venv/
set -e
D="$(cd "$(dirname "$0")" && pwd)"
cd "$D"

if [ ! -x bin/arduino-cli ]; then
  echo "== Installing arduino-cli into bin/"
  mkdir -p bin
  curl -fsSL https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh | BINDIR="$D/bin" sh
fi

echo "== Installing ESP32 board support and libraries"
./ac core update-index
./ac core install esp32:esp32@3.3.13
./ac lib install "Adafruit GFX Library@2.0.0" "ArduinoJson@7.4.3"
rm -rf .arduino/staging  # download cache

echo "== Creating Python environment for the USB helper"
[ -d .venv ] || python3 -m venv .venv
.venv/bin/pip install -q --upgrade pip
.venv/bin/pip install -q pyusb libusb-package pyserial esptool

if [ ! -f bikedock/my_settings.h ]; then
  cp bikedock/my_settings.example.h bikedock/my_settings.h
  echo "== Created bikedock/my_settings.h: fill in your Wi-Fi and stations"
fi
echo "Done. Next: edit bikedock/my_settings.h, plug in the board, run ./upload bikedock"
