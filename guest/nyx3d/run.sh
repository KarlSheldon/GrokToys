#!/bin/sh
# Build and run the tests on Linux: run.sh DIRECTORY-FOR-FILES
set -e
cd "$(dirname "$0")"
P=../paint
gcc -std=c99 -g -O1 -fsanitize=address,undefined -Wall -Wextra -o "$1/test3" test3.c model64.c vec.c scene.c build.c motion.c mat.c trace.c render.c disk.c form3.c real3.c \
  $P/host.c $P/core.c $P/shape.c $P/brush.c $P/anim.c $P/iff.c $P/pics.c $P/encode.c $P/reel.c $P/sound.c $P/midi.c -lm
mkdir -p "$1/f"
ASAN_OPTIONS=detect_leaks=0 exec "$1/test3" "$1/f"
