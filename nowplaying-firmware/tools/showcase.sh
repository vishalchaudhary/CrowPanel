#!/usr/bin/env bash
# Renders the screenshots in showcase/ with the firmware's own drawing code
# (tools/preview.cpp) and original demo artwork (tools/demo_art.py).
# Needs g++ and Python 3 with Pillow.   Run from nowplaying-firmware/:  tools/showcase.sh
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
g++ -O2 -std=c++17 -Isrc tools/preview.cpp -o "$tmp/preview"
python3 tools/demo_art.py "$tmp"
"$tmp/preview" "$tmp/ferry.rgb" 400 600 "Harbour Lights: The Night Ferry" "" Plex 1723 6475 "$tmp/ferry"
"$tmp/preview" "$tmp/aurora.rgb" 600 338 "Northern Line" "Season 1 Episode 4" "Apple TV" 1500 3300 "$tmp/aurora"
"$tmp/preview" - 0 0 "How I built a tiny poster display" "" YouTube 300 840 "$tmp/youtube"
python3 - "$tmp" showcase <<'PY'
import sys
from PIL import Image
tmp, out = sys.argv[1], sys.argv[2]
names = ["theatrical", "marquee", "editorial", "controls"]
shots = []
for art in ["ferry", "aurora", "youtube"]:
    for i, n in enumerate(names):
        im = Image.open(f"{tmp}/{art}-{i}.ppm").convert("RGB")
        im.save(f"{out}/{art}-{n}.png", optimize=True)
        shots.append(im)
# A 2x contact sheet of the first artwork for the README.
gap = 16
sheet = Image.new("RGB", (2 * 640 + 3 * gap, 2 * 480 + 3 * gap), (32, 33, 39))
for k in range(4):
    sheet.paste(shots[k].resize((640, 480), Image.NEAREST), (gap + (k % 2) * (640 + gap), gap + (k // 2) * (480 + gap)))
sheet.save(f"{out}/sheet.png", optimize=True)
# The player picker, from the first artwork's run.
Image.open(f"{tmp}/ferry-4.ppm").convert("RGB").save(f"{out}/picker.png", optimize=True)
PY
rm -rf "$tmp"
echo "Wrote showcase/*.png"
