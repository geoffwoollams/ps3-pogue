#!/bin/bash
# Get the source of the ready-made FFmpeg into build/ffmpeg-source/, for a release to offer (scripts/ffmpeg-source.txt). Fails if a
# checksum is wrong, or if it isn't the source of the FFmpeg in build/ffmpeg-*.zip.
# usage: scripts/ffmpeg-source.sh    after scripts/build.sh
set -euo pipefail
cd "$(dirname "$0")/.."
list=scripts/ffmpeg-source.txt out=build/ffmpeg-source
right() { case ${#1} in 128) echo "$1  $2" | sha512sum -c --status ;; 64) echo "$1  $2" | sha256sum -c --status ;; *) false ;; esac > /dev/null 2>&1; }
scripts/get-source.sh $list $out
# RPCS3's changes to vcpkg, which choose what is in the library
cp upstream/rpcs3/3rdparty/ffmpeg/ffmpeg.patch $out/vcpkg/
recipe=$(mktemp)
trap 'rm -f "$recipe"' EXIT
patch -s -p1 -F0 -o "$recipe" $out/vcpkg/ports/ffmpeg/portfile.cmake < $out/vcpkg/ffmpeg.patch

# the library says what it was built from
for zip in build/ffmpeg-*.zip; do
    unzip -p $zip share/ffmpeg/vcpkg.spdx.json | grep -c "$(grep -oE '^[0-9a-f]{128}' $list)" > /dev/null || { echo "$zip is from another FFmpeg than $list" >&2; exit 1; }
    while read -r name sum; do
        file=$out/vcpkg/ports/ffmpeg/$name
        [ "$name" != portfile.cmake ] || file=$recipe # with RPCS3's changes made
        [[ $name =~ ^(.*\.patch|.*\.in|portfile\.cmake|vcpkg.*\.(cmake|json)|usage)$ ]] || continue
        [ -f "$file" ] && right "$sum" "$file" || { echo "$zip was built with another $name" >&2; exit 1; }
    done < <(unzip -p $zip share/ffmpeg/vcpkg_abi_info.txt)
done
cat > $out/README <<'R'
The source of the FFmpeg in ps3-pogue, which RPCS3 built (https://github.com/RPCS3/ffmpeg-core). It is under the GNU Lesser General Public License,
version 2.1 or later: COPYING.LGPLv2.1 in the archive.

ffmpeg-n8.1.1.tar.gz     FFmpeg 8.1.1, as FFmpeg published it
vcpkg/ports/ffmpeg       the changes made to it (*.patch), and how it is configured and built (portfile.cmake)
vcpkg/ffmpeg.patch       RPCS3's changes to that, which choose what is in the library
vcpkg/triplets           the settings for x86-64 and ARM64

To build it: check out vcpkg (https://github.com/microsoft/vcpkg) at the tag 2026.06.01, lay the folder vcpkg over it, and run

    git apply ffmpeg.patch
    ./bootstrap-vcpkg.sh
    ./vcpkg install 'ffmpeg[avcodec,avfilter,avdevice,avformat,swresample,swscale]:x64-linux-release'

or arm64-linux-release. To use one of your own in ps3-pogue, put packages/ffmpeg_x64-linux-release, zipped, in place of build/ffmpeg-x86_64.zip, with
its checksum in scripts/ffmpeg.txt, and run scripts/build.sh.
R
