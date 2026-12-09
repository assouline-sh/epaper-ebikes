"""Run esptool through the user-space CH340 driver. Use port "ch340://".

Example:  .venv/bin/python tools/esptool_ch340.py --chip esp32s3 --port ch340:// chip-id
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import serial  # noqa: E402

serial.protocol_handler_packages.append("ch340url")

import esp_pylib.serial_reset as _sr  # noqa: E402

_orig_set_dtr_rts = _sr.set_dtr_rts


def _set_dtr_rts(port, dtr=False, rts=False):
    # Our CH340 port can't do ioctl(), but it can set both lines in one USB command.
    if hasattr(port, "set_dtr_rts_atomic"):
        port.set_dtr_rts_atomic(dtr, rts)
    else:
        _orig_set_dtr_rts(port, dtr, rts)


_sr.set_dtr_rts = _set_dtr_rts

import esptool  # noqa: E402

if __name__ == "__main__":
    esptool._main()
