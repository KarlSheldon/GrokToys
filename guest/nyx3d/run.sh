#!/bin/sh
# Build and run the tests on Linux: run.sh DIRECTORY-FOR-FILES
set -e
cd "$(dirname "$0")"
P=../paint
A="model64.c vec.c scene.c build.c motion.c mat.c patt.c library.c trace.c render.c disk.c form3.c real3.c rpl.c
  $P/host.c $P/core.c $P/shape.c $P/brush.c $P/anim.c $P/iff.c $P/pics.c $P/encode.c $P/reel.c $P/sound.c $P/midi.c"
U="main3.c icons3.c view.c req3.c out3.c rplui.c $P/uitest.c $P/ui.c $P/format.c $P/reqsound.c $P/rexx.c" # the whole program
mkdir -p "$1/o" "$1/f" "$1/c" "$1/r"
export F="-std=c99 -g -O1 -fsanitize=address,undefined -Wall -Wextra" O="$1/o"
echo $A $U test3.c testrpl.c | tr ' ' '\n' | xargs -P 4 -I{} sh -c 'gcc $F -c {} -o "$O/$(basename {} .c).o"'
objects() { for f in "$@"; do echo "$O/$(basename "$f" .c).o"; done; }
gcc $F -o "$1/test3" $(objects $A test3.c) -lm
gcc $F -o "$1/testrpl" $(objects $A testrpl.c) -lm
gcc $F -o "$1/nyx3d" $(objects $A $U) -lm
export ASAN_OPTIONS=detect_leaks=0
ok=0
"$1/test3" "$1/f" > "$1/test3.txt" 2>&1 &
t=$!
"$1/testrpl" "$1/r" examples/Stairs.rpl || ok=1
"$1/testrpl" "$1/r" 2000 1 || ok=1
cp examples/Stairs.rpl "$1/c/"
list=$PWD/commands.txt
(cd "$1/c" && ../nyx3d - "@$list") || ok=1 # the commands of ARexx
wait $t || ok=1
cat "$1/test3.txt"
exit $ok
