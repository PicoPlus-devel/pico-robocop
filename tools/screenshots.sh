#!/usr/bin/env bash
# Makes the screenshots of the README (docs/screenshots/*.png) from your own
# ROM set with the host harness:
#
#   hosttest/build.sh
#   tools/screenshots.sh <romroot>      # the folder with ROBOCOP
#
# The title of the attract mode, then the game played with scripted input (a
# coin, start, then mostly right, attacking and jumping). The 256x240 picture,
# cut from the canvas, doubled to 512x480.
#
# From pico-rastan's tools/screenshots.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
ROMROOT=${1:?usage: tools/screenshots.sh <romroot>}
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
mkdir -p docs/screenshots
./hosttest/rc_host "$ROMROOT" robocop 4021 60 "$OUT/run" --coin 2500 --start 2560 --play 2620 > /dev/null 2>&1
shot() { # <frame> <name>
  local f
  f=$(printf '%s/run/frame_%05d' "$OUT" "$1")
  python3 - "$f.ppm" <<'PY'
import sys
p = sys.argv[1]
d = open(p, 'rb').read()
parts = d.split(b'\n', 3)
w, h = map(int, parts[1].split())
px = parts[3][:w * h * 3]
x0 = (w - 256) // 2
rows = b''.join(px[(y * w + x0) * 3:(y * w + x0 + 256) * 3] for y in range(h))
open(p, 'wb').write(b'P6\n256 %d\n255\n' % h + rows)
PY
  python3 hosttest/ppm2png.py --x2 "$f.ppm" > /dev/null
  mv "$f.png" "docs/screenshots/$2.png"
}
shot 1740 robocop-title
shot 2940 robocop-street
shot 3420 robocop-motorbike
shot 4020 robocop-restaurant
ls -l docs/screenshots
