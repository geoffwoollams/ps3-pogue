#!/bin/bash
# Whether the mouse pointer goes from over the game and comes back, looked up on the desktop, on an invisible X11 one.
# usage: tests/pointer.sh WORK-FOLDER    part of tests/run.sh, whose files and firmware it uses
cd "$(dirname "$0")/.." || exit 1
. tests/alone.sh
export work=$1/pointer; rm -rf "$work"; mkdir -p "$work/data/rpcs3"
cp -al "$1/ready/rpcs3/dev_flash" "$work/data/rpcs3/" || exit 1
cp -a "$1/ready/cache" "$work/data/" 2> /dev/null
printf '0 pads 1\n0 follow %s\n' "$work/more" > "$work/script"; : > "$work/more"
export HOME=$work PS3_POGUE_DATA=$work/data PS3_POGUE_SCRIPT=$work/script SDL_AUDIO_DRIVER=dummy
export program=${PS3_POGUE:-$PWD/dist/ps3-pogue/ps3-pogue} PYTHONPATH=$PWD/tests PYTHONDONTWRITEBYTECODE=1 game="$1/files/programs/Test Program.elf"
timeout -k 5 300 tests/hidden-desktop.sh x11 python3 tests/pointer.py > "$1/pointer.out" 2>&1
grep -v '^[0-9]* [0-9]*$' "$1/pointer.out"
read -r p f <<< "$(grep '^[0-9]* [0-9]*$' "$1/pointer.out")"
echo "${p:-0} ${f:-1}" > "$1/pointer.count"
