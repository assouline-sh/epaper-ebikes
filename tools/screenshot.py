"""Grab what the board is drawing and save it as PNG images (debug aid).
Usage: ./.venv/bin/python -I tools/screenshot.py OUTDIR [commands]
commands: string of n/p/r sent one by one, a screenshot after each (default "nnnn")."""
import os, sys, time, zlib, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import serial
serial.protocol_handler_packages.append("ch340url")

def png(path, w, h, rows, scale=3):
    raw = b""
    for r in rows:
        bits = [(r[x // 8] >> (7 - x % 8)) & 1 for x in range(w)]
        line = bytes(0 if b else 255 for b in bits for _ in range(scale))
        raw += (b"\x00" + line) * scale
    def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w*scale, h*scale, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

def grab(p):
    p.reset_input_buffer(); p.write(b"d"); buf = b""; end = time.time() + 10
    while time.time() < end and b"CANVAS-END" not in buf: buf += p.read(4096)
    text = buf.decode(errors="replace"); head, body = text.split("CANVAS-BEGIN", 1)
    lines = body.splitlines(); w, h = map(int, lines[0].split())
    hexlen = (w + 7) // 8 * 2   # skip any log lines mixed into the picture rows
    rows = [l.strip() for l in lines[1:] if len(l.strip()) == hexlen and all(c in "0123456789abcdef" for c in l.strip())]
    if len(rows) < h:
        raise RuntimeError(f"only got {len(rows)} of {h} picture rows; try again")
    return w, h, [bytes.fromhex(r) for r in rows[:h]]

out = sys.argv[1]; cmds = sys.argv[2] if len(sys.argv) > 2 else "nnnn"
os.makedirs(out, exist_ok=True)
p = serial.serial_for_url("ch340://", baudrate=115200, timeout=0.2)
time.sleep(0.5)
for i, c in enumerate(cmds):
    p.write(c.encode()); time.sleep(3)   # wait for the panel refresh
    w, h, rows = grab(p); path = os.path.join(out, f"{i + 1}-{c}.png")
    png(path, w, h, rows); print(path)
p.close()
