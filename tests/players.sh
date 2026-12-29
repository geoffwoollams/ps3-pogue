#!/bin/bash
# usage: tests/players.sh WORK-FOLDER    copies of the program beside each other, one player each. Part of tests/run.sh, whose files it uses
cd "$(dirname "$0")/.." || exit 1
. tests/alone.sh
ready=$1/ready
export work=$1/copies program=${PS3_POGUE:-$PWD/dist/ps3-pogue/ps3-pogue} game="$1/files/programs/Test Program.elf"
export PYTHONPATH=$PWD/tests PYTHONDONTWRITEBYTECODE=1
passed=0 failed=0
cc -shared -fPIC -O1 -o "$1/pads.so" tests/pads.c || echo "FAILED: tests/pads.c can't be compiled"
for test in players shared part; do
    rm -rf "$work"; mkdir -p "$work"
    for each in one two serials usual behind first second last; do
        mkdir -p "$work/$each/data/rpcs3"
        cp -al "$ready/rpcs3/dev_flash" "$work/$each/data/rpcs3/"; cp -a "$ready/cache" "$work/$each/data/"
    done
    timeout -k 5 700 tests/hidden-desktop.sh x11 python3 tests/$test.py "$program" "$game" "$work" "$1/pads.so" > "$1/$test.out" 2>&1
    grep -v '^[0-9]* [0-9]*$' "$1/$test.out"
    read -r p f <<< "$(grep '^[0-9]* [0-9]*$' "$1/$test.out")"
    passed=$((passed + ${p:-0})) failed=$((failed + ${f:-1}))
done
echo "$passed $failed" > "$1/players.count"
