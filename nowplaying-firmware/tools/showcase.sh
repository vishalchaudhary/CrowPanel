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
# The four views of the first artwork, 2x, in panel bezels, for the README.
from PIL import ImageDraw
def framed(im):
    im = im.resize((640, 480), Image.NEAREST)
    pad = 18
    f = Image.new("RGBA", (640 + 2 * pad, 480 + 2 * pad), (0, 0, 0, 0))
    d = ImageDraw.Draw(f)
    d.rounded_rectangle((0, 0, f.width - 1, f.height - 1), radius=22, fill=(31, 34, 41, 255))
    d.rounded_rectangle((1, 1, f.width - 2, f.height - 2), radius=21, outline=(255, 255, 255, 20))
    f.paste(im, (pad, pad))
    return f
frames = [framed(im) for im in shots[:4]]
gap = 28
fw, fh = frames[0].size
sheet = Image.new("RGBA", (2 * fw + gap, 2 * fh + gap), (0, 0, 0, 0))
for k, f in enumerate(frames):
    sheet.alpha_composite(f, ((k % 2) * (fw + gap), (k // 2) * (fh + gap)))
sheet.save(f"{out}/designs.png", optimize=True)
# The player picker (first artwork), in the same bezel.
framed(Image.open(f"{tmp}/ferry-4.ppm").convert("RGB")).save(f"{out}/picker.png", optimize=True)
PY
rm -rf "$tmp"
echo "Wrote showcase/*.png"
