"""Print what the board sends over USB serial. Ctrl+C to quit.
Usage: ./monitor [--reset] [--seconds=N]"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import serial
serial.protocol_handler_packages.append("ch340url")

p = serial.serial_for_url("ch340://", baudrate=115200, timeout=0.1)
if "--reset" in sys.argv:          # restart the board so you see it from the start
    p.set_dtr_rts_atomic(False, True); time.sleep(0.1); p.set_dtr_rts_atomic(False, False)
secs = next((float(a.split("=")[1]) for a in sys.argv if a.startswith("--seconds=")), None)
end = time.time() + secs if secs else None
try:
    while end is None or time.time() < end:
        data = p.read(256)
        if data:
            sys.stdout.write(data.decode(errors="replace")); sys.stdout.flush()
except KeyboardInterrupt:
    pass
finally:
    p.close()
