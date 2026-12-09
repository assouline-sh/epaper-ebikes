"""List the bike-share stations nearest a location, ready to paste into
bikedock/my_settings.h.

Usage:  .venv/bin/python -I tools/find_stations.py LAT LON [COUNT] [--feed URL]
Example: .venv/bin/python -I tools/find_stations.py 37.7793 -122.4193

Get LAT/LON by right-clicking a spot in Google/Apple Maps. Nothing is sent
anywhere: the full station list is downloaded and searched on your computer.
Default feed is Bay Wheels; pass --feed with another GBFS
station_information.json URL for other systems.
"""
import json
import math
import sys
import urllib.request

FEED = "https://gbfs.lyft.com/gbfs/2.3/bay/en/station_information.json"


def main():
    args = sys.argv[1:]
    feed = FEED
    if "--feed" in args:
        i = args.index("--feed")
        feed = args[i + 1]
        del args[i:i + 2]
    if len(args) < 2:
        sys.exit(__doc__)
    lat, lon = float(args[0]), float(args[1])
    count = int(args[2]) if len(args) > 2 else 8

    req = urllib.request.Request(feed, headers={"User-Agent": "bike-dock-display"})
    stations = json.load(urllib.request.urlopen(req, timeout=30))["data"]["stations"]

    def dist(s):  # metres, good enough at city scale
        dx = (s["lon"] - lon) * 111320 * math.cos(math.radians(lat))
        dy = (s["lat"] - lat) * 110540
        return math.hypot(dx, dy)

    near = sorted(stations, key=dist)[:count]
    print(f"{'dist':>6}  {'docks':>5}  name")
    for s in near:
        print(f"{dist(s):5.0f}m  {s.get('capacity', '?'):>5}  {s['name']}")
    print("\nPaste the ones you want (up to 3 recommended) into bikedock/my_settings.h:\n")
    print("#define MY_STATIONS \\")
    for s in near[:3]:
        name = s["name"].replace('"', "'")
        print(f'  {{"{s["station_id"]}", "{name}"}}, \\')
    print()


if __name__ == "__main__":
    main()
