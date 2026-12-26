#!/bin/bash
# Build dist/ps3-pogue/ (x86_64) and dist/ps3-pogue-aarch64/ (ARM64) in a container (docker/), so they run on glibc 2.35 and
# later. The source is all here (upstream.txt), and nothing is compiled with a network. scripts/prepare.sh, which this runs if
# needed, gets FFmpeg.
# usage: scripts/build.sh [--fast] [x86_64] [aarch64]    x86_64, unless one is named
# --fast leaves out link-time optimisation, for trying a change. JOBS=N changes how many files are compiled at once.
set -euo pipefail
cd "$(dirname "$0")/.."
lto=ON kind=cmake
if [ "${1:-}" = --fast ]; then lto=OFF kind=cmake-fast; shift; fi
[ $# -gt 0 ] || set -- x86_64
for arch; do [[ $arch =~ ^(x86_64|aarch64)$ ]] || { echo "no such architecture: $arch" >&2; exit 2; }; done
version=$(git describe --tags --always --dirty 2> /dev/null || echo dev)
container() { # NAME FILE...: made only when its files have changed. docker build alone gives a new id each time, and what is made from it would be downloaded again
    local name=$1 files; shift
    files=$(cat "$@" | sha256sum | cut -d' ' -f1)
    [ "$(docker image inspect -f '{{index .Config.Labels "files"}}' "$name" 2> /dev/null)" = "$files" ] ||
        docker build -q --label "files=$files" -t "$name" "${1%/*}" > /dev/null
}
container ps3-pogue-build docker/Dockerfile
newer=$(find patches upstream.txt upstream/rpcs3 src/standins scripts/ffmpeg.txt -newer build/prepared -print -quit 2> /dev/null || echo all)
for arch; do [ -f build/ffmpeg-$arch.zip ] || newer=$arch; done
[ -z "$newer" ] || scripts/prepare.sh "$@"
mkdir -p build/cargo
printf '[source.crates-io]\nreplace-with = "upstream"\n[source.upstream]\ndirectory = "/src/upstream/crates"\n' > build/cargo/config.toml

inside() { # IMAGE COMMANDS
    nice docker run --rm --init --network none -u "$(id -u):$(id -g)" -v "$PWD:/src" -v "$PWD/upstream:/src/upstream:ro" -w /src \
        -e HOME=/tmp -e CARGO_HOME=/src/build/cargo -e CARGO_NET_OFFLINE=true -e RUSTFLAGS=--remap-path-prefix=/src=ps3-pogue \
        -e C_INCLUDE_PATH=/src/build/rpcs3/3rdparty/zlib/zlib "$1" bash -euo pipefail -c "$2" # (libpng looks up its version of zlib without being told where)
}
map="-ffunction-sections -fdata-sections -ffile-prefix-map=/src/build/rpcs3=rpcs3 -ffile-prefix-map=/src=ps3-pogue" # (so that the linker can leave out what nothing uses)
bin=/usr/bin
for arch; do
    if [ "$arch" = x86_64 ]; then
        image=ps3-pogue-build dir=build/$kind out=dist/ps3-pogue
        options="-DCMAKE_C_COMPILER=clang-22 -DCMAKE_CXX_COMPILER=clang++-22 -DCMAKE_EXE_LINKER_FLAGS=--ld-path=$bin/ld.lld-22
            -DCMAKE_PREFIX_PATH=/opt/vulkan -DLLVM_DIR=/usr/lib/llvm-22/lib/cmake/llvm"
    else
        container ps3-pogue-build-arm64 docker/arm64/Dockerfile docker/arm64/toolchain.cmake docker/Dockerfile
        image=ps3-pogue-build-arm64 dir=build/$kind-aarch64 out=dist/ps3-pogue-aarch64
        inside $image "cargo build --locked --release --lib ${JOBS:+-j $JOBS} --target aarch64-unknown-linux-gnu \
            --manifest-path upstream/pogue-overlay/core/Cargo.toml --target-dir /src/$dir/cargo"
        options="-DCMAKE_TOOLCHAIN_FILE=/opt/arm64/toolchain.cmake -DCMAKE_PREFIX_PATH='/opt/vulkan;/opt/arm64/usr' -DLLVM_DIR=/opt/arm64/usr/lib/llvm-22/lib/cmake/llvm
            -DPOGUE_OVERLAY_LIBRARY=/src/$dir/cargo/aarch64-unknown-linux-gnu/release/libpogue_overlay.a"
    fi
    mkdir -p $dir/3rdparty/ffmpeg
    cp -u build/ffmpeg-$arch.zip $dir/3rdparty/ffmpeg.zip
    [ -f $dir/build.ninja ] || inside $image "cmake -G Ninja -S build/rpcs3 -B $dir -DCMAKE_BUILD_TYPE=Release ${options//$'\n'/ } \
        -DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=$bin/clang-scan-deps-22 -DCMAKE_AR=$bin/llvm-ar-22 -DCMAKE_RANLIB=$bin/llvm-ranlib-22 \
        -DCMAKE_C_FLAGS='$map' -DCMAKE_CXX_FLAGS='$map' \
        -DUSE_LTO=$lto -DUSE_NATIVE_INSTRUCTIONS=OFF -DUSE_PRECOMPILED_HEADERS=ON -DBUILD_LLVM=OFF -DSTATIC_LINK_LLVM=ON \
        -DUSE_DISCORD_RPC=OFF -DUSE_OPENXR=OFF -DUSE_LIBEVDEV=OFF -DUSE_FAUDIO=OFF -DUSE_GAMEMODE=OFF \
        -DUSE_SDL=ON -DUSE_SYSTEM_SDL=ON -DUSE_SYSTEM_ZLIB=OFF -DUSE_SYSTEM_CURL=OFF -DUSE_SYSTEM_OPENAL=OFF -DGLEW_USE_STATIC_LIBS=ON \
        -DPS3_POGUE=/src/src -DPS3_POGUE_OVERLAY=/src/upstream/pogue-overlay -DPS3_POGUE_VERSION='$version' > $dir/configure.log 2>&1 \
        || { grep -A12 'CMake Error' $dir/configure.log; exit 1; }"
    # (what is configured stays: only the version is new each time)
    grep -q "^PS3_POGUE_VERSION:[A-Z]*=$version\$" $dir/CMakeCache.txt ||
        inside $image "cmake -DPS3_POGUE_VERSION='$version' $dir" > $dir/configure.log 2>&1 || { tail -n 20 $dir/configure.log; exit 1; }
    inside $image "ninja -C $dir ${JOBS:+-j$JOBS} ${NINJA:-} ps3-pogue"
    rm -rf $out; mkdir -p $out
    inside $image "llvm-strip-22 -o $out/ps3-pogue $dir/bin/ps3-pogue"
    inside $image "python3 -I src/pictures.py $out/Icons/ui"
    cp -r build/rpcs3/bin/fonts $out/
    ls -l $out
done
