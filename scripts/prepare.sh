#!/bin/bash
# Lay a copy of upstream/rpcs3 into build/rpcs3, with patches/ over it, and get FFmpeg's library. Changes made there that
# scripts/save-patches.sh hasn't saved are lost. scripts/build.sh runs this if something is newer than the copy.
# FFmpeg is the one part that isn't here as source: RPCS3's own ready-made one is downloaded, once (scripts/ffmpeg.txt).
# usage: scripts/prepare.sh [x86_64] [aarch64]    x86_64, unless one is named
set -euo pipefail
cd "$(dirname "$0")/.."
[ $# -gt 0 ] || set -- x86_64
mkdir -p build
new=$(mktemp -d "$PWD/build/rpcs3.XXXXXX")
trap 'rm -rf "${new:?}"' EXIT
read -r _ _ commit < <(grep '^rpcs3 ' upstream.txt)
cp -r upstream/rpcs3/. "$new/"; chmod 755 "$new"
for patch in patches/*.patch; do patch -s -p1 -F0 --no-backup-if-mismatch -d "$new" < "$patch"; done
# in place of two files of glslang's that are under the Apache License
cp src/standins/hex_float.h "$new/3rdparty/glslang/glslang/SPIRV/hex_float.h"
echo "// what was here is in hex_float.h" > "$new/3rdparty/glslang/glslang/SPIRV/bitutils.h"
# RPCS3 asks git for this, and here git would speak of ps3-pogue
printf '#define RPCS3_GIT_VERSION "1-%s"\n#define RPCS3_GIT_BRANCH "HEAD"\n#define RPCS3_GIT_FULL_BRANCH "local_build"\n#define RPCS3_GIT_VERSION_NO_UPDATE 1\n' \
    "${commit:0:8}" > "$new/rpcs3/git-version.h"
# only files that changed, so that what is built from the others stays
rsync -rlpc --delete "$new/" build/rpcs3/

for arch; do
    read -r _ sum url < <(grep "^$arch " scripts/ffmpeg.txt) || { echo "scripts/ffmpeg.txt has no $arch" >&2; exit 2; }
    file=build/ffmpeg-$arch.zip
    echo "$sum  $file" | sha256sum -c --status 2> /dev/null && continue
    curl -fsSL --retry 5 -o $file.new "$url"
    echo "$sum  $file.new" | sha256sum -c --quiet
    mv $file.new $file
done
touch build/prepared
