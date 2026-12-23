#!/bin/bash
# Uses the window as a person does, on an invisible X11 desktop: the bar's buttons, the menu by mouse and keys, its closing.
# usage: tests/window.sh [LAUNCH OPTION...]    after tests/run.sh, whose files and firmware it uses
# Xvfb has no window manager, so filling the screen, moving the window and pulling at its edges aren't tested here.
cd "$(dirname "$0")/.." || exit 1
. tests/alone.sh
export work=$PWD/build/tests/window; rm -rf "$work"; mkdir -p "$work/data/rpcs3"
cp -al build/tests/ready/rpcs3/dev_flash "$work/data/rpcs3/" || exit 1
cp -a build/tests/ready/cache "$work/data/" 2> /dev/null
export HOME=$work PS3_POGUE_DATA=$work/data SDL_AUDIO_DRIVER=dummy
export program=$PWD/dist/ps3-pogue/ps3-pogue tests=$PWD/tests PYTHONPATH=$PWD/tests PYTHONDONTWRITEBYTECODE=1 game="$PWD/build/tests/files/programs/Test Program.elf"
timeout 300 tests/hidden-desktop.sh x11 python3 tests/window.py "$@"
