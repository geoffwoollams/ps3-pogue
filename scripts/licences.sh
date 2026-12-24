#!/bin/bash
# Print the licences of everything linked into ps3-pogue or built into it: a release's THIRD-PARTY.
# usage: scripts/licences.sh TAG [build/cmake-fast]    after scripts/build.sh
# Fails if a licence's text is missing, or if a library was built in that isn't in "known". Adding a library: a line that shows
# its licence below, and its folder in "known".
set -euo pipefail
cd "$(dirname "$0")/.."
third=build/rpcs3/3rdparty dir=${2:-build/cmake}
show() {
    local text; text=$(cat)
    [ -n "$text" ] || { echo "nothing to show for $1" >&2; exit 1; }
    printf '\n======== %s\n\n%s\n' "$1" "$text"
}
comment() { awk '/\/\*/ {on = 1} on {print} /\*\// {if (on) exit}' "$1"; } # a file's first comment
lines() { awk '!/^ *(\/\/|#|;)/ {exit} {print}' "$1"; }                     # a file's first // lines
image() { docker run --rm ps3-pogue-build cat "$1"; }

# what went into the build
used=$(docker run --rm -v "$PWD:/src:ro" -w "/src/$dir" ps3-pogue-build ninja -t deps |
    grep -oP '(rpcs3|\.\.)/3rdparty/\K[^/ ]+(?=/)|_deps/[a-z]+' | sort -u)
[ -n "$used" ]
known=' asmjit bcdec cubeb ffmpeg fusion GL glslang GPUOpen hidapi libpng libusb miniupnp pine pugixml rtmidi SoundTouch stblib unordered_dense yaml-cpp zlib zstd '
for d in $used; do [[ $known == *" $d "* ]] || { echo "no licence listed for $d" >&2; exit 1; }; done

echo "ps3-pogue is Copyright (C) 2026 Geoff Woollams. This is what is in it besides its own code, and the licences that comes under. ps3-pogue is under the GNU General Public
License, version 2 (LICENSE), as is RPCS3, which it is built around. The source, as it is built here, is
ps3-pogue-source.tar.xz in the same release, and https://github.com/geoffwoollams/ps3-pogue at $1. FFmpeg's is in that archive too, in
build/ffmpeg-source, with how it was built. The source of SDL, LLVM, GLEW, the Vulkan headers, and the C++ and Rust libraries is
ps3-pogue-libraries-source.tar in the same release."
printf '\n======== RPCS3\n\nCopyright 2011-2026 the RPCS3 team. https://github.com/RPCS3/rpcs3, under the GNU General Public License, version 2 (LICENSE).\n'
show "asmjit: LICENSE.md" < $third/asmjit/asmjit/LICENSE.md
lines $third/bcdec/bcdec.hpp | show "bcdec: bcdec.hpp"
show "cubeb: LICENSE" < $third/cubeb/cubeb/LICENSE
show "FFmpeg, under the GNU Lesser General Public License, version 2.1 or later: copyright" < $third/ffmpeg/copyright
show "Fusion: LICENSE.md" < $third/fusion/fusion/LICENSE.md
comment $third/GL/glext.h | show "OpenGL headers: glext.h"
sed '/^APACHE LICENSE, VERSION 2.0/,$d' $third/glslang/glslang/LICENSE.txt | show "glslang (without its files under the Apache License): LICENSE.txt"
show "Vulkan Memory Allocator: LICENSE.txt" < $third/GPUOpen/VulkanMemoryAllocator/LICENSE.txt
show "hidapi, under this one of its licences: LICENSE-bsd.txt" < $third/hidapi/hidapi/LICENSE-bsd.txt
show "libpng: LICENSE" < $third/libpng/libpng/LICENSE
show "libusb: COPYING" < $third/libusb/libusb/COPYING
show "miniupnp: LICENSE" < $third/miniupnp/miniupnp/LICENSE
{ comment $third/pine/pine_server.h; lines $third/pine/pine_server.h; } | show "PINE: pine_server.h"
show "pugixml: LICENSE.md" < $third/pugixml/LICENSE.md
show "RtMidi: LICENSE" < $third/rtmidi/rtmidi/LICENSE
show "SoundTouch: COPYING.TXT" < $third/SoundTouch/soundtouch/COPYING.TXT
show "stb: LICENSE" < $third/stblib/stb/LICENSE
lines $third/unordered_dense/include/unordered_dense.h | show "unordered_dense: unordered_dense.h"
show "yaml-cpp: LICENSE" < $third/yaml-cpp/yaml-cpp/LICENSE
show "zlib: LICENSE" < $third/zlib/zlib/LICENSE
show "Zstandard: LICENSE" < $third/zstd/zstd/LICENSE
grep -q "SDL3-3\.4\.14" docker/Dockerfile || { echo "scripts/sdl.txt is of another SDL" >&2; exit 1; }
cat scripts/sdl.txt
image /usr/share/licences/Vulkan-Headers/LICENSE.md | show "Vulkan headers, under the MIT License: LICENSE.md"
image /usr/share/doc/libglew-dev/copyright | show "GLEW: copyright"
image /usr/share/doc/llvm-22-dev/copyright | show "LLVM: copyright"
image /usr/share/common-licenses/Apache-2.0 | show "the Apache License 2.0, which LLVM is under with the exceptions above"
show "pogue-overlay: THIRD-PARTY.md" < upstream/pogue-overlay/THIRD-PARTY.md
show "pogue-overlay (GPL 2 only in this copy): NOTICE" < upstream/pogue-overlay/NOTICE
image /usr/share/doc/libstdc++-14-dev/copyright | show "libstdc++: copyright"
show "DejaVu fonts (fonts/)" < scripts/dejavu.txt
