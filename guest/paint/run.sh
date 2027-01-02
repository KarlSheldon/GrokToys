#!/bin/sh
# Build and run the tests: run.sh DIRECTORY-FOR-FILES
set -e
cd "$(dirname "$0")"
gcc -std=c99 -g -O1 -fsanitize=address,undefined -Wall -Wextra -o "$1/test" test.c host.c core.c shape.c brush.c anim.c iff.c pics.c encode.c reel.c sound.c midi.c
export ASAN_OPTIONS=detect_leaks=0
mkdir -p "$1/f"
"$1/test" "$1/f" files > "$1/files.txt" 2>&1 &
f=$!
ok=0
mkdir -p "$1/p"
"$1/test" "$1/p" pictures > "$1/pictures.txt" 2>&1 &
p=$!
"$1/test" "$1" maths planar displays undo shapes fills modes brushes moves reels anims sounds memory || ok=1
wait $f || ok=1
wait $p || ok=1
cat "$1/files.txt" "$1/pictures.txt"
exit $ok
