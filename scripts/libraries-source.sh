#!/bin/bash
# Get the source of what the containers link into ps3-pogue (SDL, LLVM, GLEW, the C++ and Rust libraries) into build/libraries-source/, for a
# release to offer (scripts/libraries-source.txt). Fails if a checksum is wrong, or if a container has another version than the list.
# usage: scripts/libraries-source.sh [--check]    after scripts/build.sh. --check only compares the versions
set -euo pipefail
cd "$(dirname "$0")/.."
list=scripts/libraries-source.txt out=build/libraries-source bad=0
other() { echo "$1: not the version in $list" >&2; bad=1; }
for image in ps3-pogue-build:amd64 ps3-pogue-build-arm64:arm64; do
    # LLVM for ARM64 is only unpacked there (docker/arm64/Dockerfile), so its changelog says which it is
    has=$(docker run --rm --network none "${image%:*}" bash -c "dpkg-query -W -f '\${Package}:\${Architecture} \${Version}\n'
        [ ! -d /opt/arm64 ] || echo \"llvm-22-dev:arm64 \$(gzip -dcq /opt/arm64/usr/share/doc/llvm-22-dev/changelog.Debian.gz | sed -n '1s/.*(\(.*\)).*/\1/p')\"")
    while read -r _ _ name version; do
        grep -qxF "$name:${image#*:} $version" <<< "$has" || other "$name in ${image%:*}"
    done < <(grep '^# package ' $list)
done
read -r sum _ url < <(grep ' SDL3-' $list)
grep -qF "$sum" docker/Dockerfile || other "SDL's checksum" # the ARM64 container uses the same one
for file in docker/Dockerfile docker/arm64/Dockerfile; do grep -qF " $url " $file || other "SDL in $file"; done
grep -q "^ARG RUST=$(sed -n 's/.* rust\/rust-src-\(.*\)\.tar\.xz .*/\1/p' $list)\$" docker/Dockerfile || other Rust
grep -q "vulkan-sdk-$(sed -n 's/.* Vulkan-Headers-\(.*\)\.tar\.gz .*/\1/p' $list) " docker/Dockerfile || other "Vulkan's headers"
[ $bad = 0 ] || exit 1
[ "${1:-}" != --check ] || exit 0
scripts/get-source.sh $list $out
cat > $out/README <<'R'
The source of the libraries in ps3-pogue that aren't in ps3-pogue-source.tar.xz, as they were when it was built. Each has its licence in its own archive.

SDL3-*                  SDL, as published. docker/Dockerfile in ps3-pogue's source has how it is built
Vulkan-Headers-*        Vulkan's headers, as published
llvm/                   LLVM, as apt.llvm.org built it for Ubuntu 22.04
glew/                   GLEW, as Ubuntu 22.04 built it
gcc/                    GCC, for its C++ library and libgcc, as the archive ubuntu-toolchain-r/test built it for Ubuntu 22.04
rust/                   Rust's standard library, as published, and the crates it is made with

In llvm/, glew/ and gcc/, *.orig.tar.* is what the project published, and *.debian.tar.xz the changes made to it and the rules it was built with.
R
