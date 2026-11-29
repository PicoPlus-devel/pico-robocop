#!/usr/bin/env bash
# Takes the pictures tools/mkartwork.py lays out from your own ROM set (the
# set is not part of this project, so neither are pictures of the game):
#
#   tools/capture_footage.sh <romroot> <outdir>
#
# <romroot> holds the folder ROBOCOP as on the SD card. The host harness
# plays the attract mode, then the game with the input of tools/screenshots.sh;
# each picture is a 320x240 PPM, the canvas, with the 256x240 picture in its
# middle. The frames were chosen with robocop (World, revision 4); another
# version may show something else at the same frame. To change a part of the
# artwork, copy another frame over its name.
#
# From pico-rastan's tools/capture_footage.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

[ $# -eq 2 ] || { sed -n 2,13p "$0"; exit 1; }
roms=$1
out=$2
work="$out/frames"
mkdir -p "$work"

[ -x hosttest/rc_host ] || hosttest/build.sh
./hosttest/rc_host "$roms" robocop 4021 60 "$work" --coin 2500 --start 2560 --play 2620 > /dev/null 2>&1

grab() { cp "$work/$1" "$out/$2.ppm"; echo "$1 -> $out/$2.ppm"; }
grab frame_01740.ppm title   # theme 0 badge: the RoboCop logo
grab frame_01380.ppm figure  # theme 0 badge: RoboCop's silhouette in the introduction
grab frame_03420.ppm left    # theme 1: the punk on the motorbike
grab frame_02940.ppm middle  # theme 1: RoboCop on the street
grab frame_04020.ppm right   # theme 1: the restaurant
