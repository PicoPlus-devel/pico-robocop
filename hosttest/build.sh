#!/usr/bin/env bash
# Build the host harnesses:
#   hosttest/rc_host    - the RoboCop core (CPUs, sound board, video, ROM loader)
#
# The core in robocop/ has no Pico dependencies; this compiles it for Linux
# with ASan. Drop -fsanitize=address (and use -O2) for timing measurements:
#   OPT="-O2" hosttest/build.sh
# With SDL2 installed (libsdl2-dev), rc_host also gets live mode (--live,
# hosttest/host_sdl.c): a window, sound and the keyboard.
set -euo pipefail
cd "$(dirname "$0")/.."

SDL=()
if pkg-config --exists sdl2 2>/dev/null; then
  SDL=(-DHOST_SDL=1 $(pkg-config --cflags sdl2))
  SDL_LIBS=$(pkg-config --libs sdl2)
  echo "SDL2 $(pkg-config --modversion sdl2) found: rc_host with live mode (--live)"
else
  SDL_LIBS=
  echo "SDL2 not found: rc_host without live mode (install libsdl2-dev for --live)"
fi

OPT=${OPT:--O1 -g -fsanitize=address -fno-omit-frame-pointer}
COMMON=(
  $OPT -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare
  -D_DEFAULT_SOURCE -DRC_M68K_PROFILE=1 ${DEFS:-}
  -DUSE_EMU8950_OPL=1 -DEMU8950_NO_RATECONV=1 -DEMU8950_NO_TLL=1 -DEMU8950_NO_WAVE_TABLE_MAP=1
  -DEMU8950_NO_FLOAT=1 -DEMU8950_NO_TIMER=1 -DEMU8950_NO_TEST_FLAG=1 -DEMU8950_SIMPLER_NOISE=1
  -DEMU8950_SHORT_NOISE_UPDATE_CHECK=1 -DEMU8950_LINEAR_SKIP=1 -DEMU8950_LINEAR_END_OF_NOTE_OPTIMIZATION=1
  -DEMU8950_NO_PERCUSSION_MODE=1 -DEMU8950_LINEAR=1 -DEMU8950_SLOT_RENDER=1 -fms-extensions
  -I robocop -I robocop/emu8950 -I robocop/musashi -I third_party/miniz -I pico_shared
  -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS
  -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_ZLIB_COMPATIBLE_NAMES
)
CFLAGS=("${COMMON[@]}" -std=c11)
# Musashi's generated code is not warning-free
MUSASHI_FLAGS=(-Wno-unused-variable -Wno-unused-function -Wno-unused-but-set-variable -Wno-implicit-fallthrough)

C_SRC=(
  robocop/rc.c
  robocop/rc_sub.c
  robocop/h6280.c
  robocop/rc_sets.c
  robocop/rc_load.c
  robocop/rc_video.c
  robocop/rc_sound.c
  robocop/rc_input.c
  robocop/romload.c
  robocop/rc_flash.c
  pico_shared/flashstore_core.c
  robocop/r65c02.c
  robocop/ym2203.c
  robocop/ym_ssg.c
  robocop/oki6295.c
  robocop/emu8950/emu8950.c
  third_party/miniz/miniz.c
)
MUSASHI=(
  robocop/musashi/m68kcpu.c
  robocop/musashi/m68kops.c
)

mkdir -p hosttest/obj
OBJS=()
for f in "${C_SRC[@]}"; do
  o="hosttest/obj/$(basename "$f" .c).o"
  gcc "${CFLAGS[@]}" -c "$f" -o "$o"
  OBJS+=("$o")
done
for f in "${MUSASHI[@]}"; do
  o="hosttest/obj/$(basename "$f" .c).o"
  gcc "${CFLAGS[@]}" "${MUSASHI_FLAGS[@]}" -c "$f" -o "$o"
  OBJS+=("$o")
done
# emu8950's slot renderer (C++; the board uses its assembler form)
g++ "${COMMON[@]}" -std=c++17 -c robocop/emu8950/slot_render.cpp -o hosttest/obj/slot_render.o
OBJS+=(hosttest/obj/slot_render.o)
gcc "${CFLAGS[@]}" "${SDL[@]}" -c hosttest/rc_host.c -o hosttest/obj/rc_host.o
HOSTOBJ=(hosttest/obj/rc_host.o)
if [ ${#SDL[@]} -gt 0 ]; then
  gcc "${CFLAGS[@]}" "${SDL[@]}" -c hosttest/host_sdl.c -o hosttest/obj/host_sdl.o
  HOSTOBJ+=(hosttest/obj/host_sdl.o)
fi
g++ "${COMMON[@]}" "${HOSTOBJ[@]}" "${OBJS[@]}" $SDL_LIBS -lm -o hosttest/rc_host
echo "built hosttest/rc_host"
