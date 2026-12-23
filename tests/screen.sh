#!/bin/bash
# tests/screen.sh FILE: a picture of the hidden desktop (tests/hidden-desktop.sh x11), from inside it
timeout 15 import -window root "$1"
