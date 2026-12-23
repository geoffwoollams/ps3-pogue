#!/bin/bash
# Get the files of a list into a folder: lines of SHA-512 or SHA-256, file, address. Only what isn't there yet is downloaded, and what isn't in
# the list is removed. Fails if a checksum is wrong. For scripts/ffmpeg-source.sh and scripts/libraries-source.sh.
# usage: scripts/get-source.sh LIST FOLDER
set -euo pipefail
list=$1 out=$2
right() { case ${#1} in 128) echo "$1  $2" | sha512sum -c --status ;; 64) echo "$1  $2" | sha256sum -c --status ;; *) false ;; esac > /dev/null 2>&1; }
mkdir -p "$out"
while read -r sum file url; do
    right "$sum" "$out/$file" && continue
    mkdir -p "$(dirname "$out/$file")"
    curl -fsSL --retry 5 -o "$out/$file.new" "$url"
    right "$sum" "$out/$file.new" || { rm -f "$out/$file.new"; echo "wrong checksum: $file from $url" >&2; exit 1; }
    mv "$out/$file.new" "$out/$file"
done < <(grep -v '^#' "$list")
find "$out" -type f -printf '%P\n' | grep -vxFf <(grep -v '^#' "$list" | cut -d' ' -f2) | while read -r file; do rm -f "$out/$file"; done || true
