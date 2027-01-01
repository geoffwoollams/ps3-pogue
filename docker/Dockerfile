# Build environment for ps3-pogue: clang and LLVM 22 on Ubuntu 22.04, so the program runs on glibc 2.35 and later (2022 on).
# LLVM is needed twice: to compile RPCS3, and inside it, where it turns the console's programs into the computer's own.
FROM ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f
ENV DEBIAN_FRONTEND=noninteractive

# Everything that is downloaded is fixed. Ubuntu's packages, and GCC 14's from the toolchain PPA, are those of one day, signed
# with Ubuntu's key and with the PPA's, which is here. Every other file has its checksum here.
ARG DAY=20261222T150000Z
RUN cat > /etc/apt/keyrings/toolchain.asc <<'K'
-----BEGIN PGP PUBLIC KEY BLOCK-----

mQINBGYzeoEBEADEVzm0fPTo1KfunTjKV5ZP0Mb86Z6izCXSYbeYt/iAaIfK7a8x
c13I/uAOxzjcuZHD4sQh7/22I74ignCSexoJD3PnytpZtAxNjyj3jkJpIrdFOVd4
Cmua5tnEI1Av+B21YLlYYftK2wR+Z6hpsz3NyQ8URR1SCX04BOV9AGxcWb7izkV9
RHu6xR4x8kAjuTObhhqw/ZR73+U9mig785qmrtapQkF/IanYj2OofqUJwosDo8YA
shi01735JP9s5do4nnsb6w6xcYQ0HlGn3AxR1k4WA2CK/90QybOmVbLz7IOF3Ou3
cPfoDzSxAiQemge2msJWPaQLSy/HPUivPB2uNPxkcNIHUVwbjgIig0yaN0EOsveg
o1m6QvS8sm1MEA2ySl+9+q8wdqTnXbSgA3hq/5OoG4rvHD9GUAd6oRxbz/wdOU3J
7BlAhEMAHgeQ9DyIzRP9lGeU3QnWNA+WFiiDrLljf+6xewe5iyqLxPqvCkFUDPCF
emp2oIqeWf6l04IMtM4SJz2AnU1EvytprEEvntMvHMXlBBinw1Q5r3ES/QlPfWr4
o5CUpu2P3GpZtflDe7jvccyJUMDtlqOVv7wBZPMZykjTAPQ16clGdtIqWdQSk3/b
UA96RSdpM4gMGXFBGLBoAd7CptafRvPjpRnbMxs2jIxicnASfwJALEFgbQARAQAB
tD9MYXVuY2hwYWQgUFBBIGZvciBQUEEgZm9yIFVidW50dSBUb29sY2hhaW4gVXBs
b2FkcyAocmVzdHJpY3RlZCmJAk4EEwEKADgWIQTI7JUuKg4fvcUJD2osJ3oKNSFU
5QUCZjN6gQIbAwULCQgHAgYVCgkICwIEFgIDAQIeAQIXgAAKCRAsJ3oKNSFU5TkT
EACpFJ+q0xqfAmRF1886cgtVw+ruJTqfsxdj7ms1os3/I5VXLhPMbUg56mtK9Okj
0Nf9rY5bnDagJobjtS2JgzMbYWXocPJuwK6ZvmMD5tFSsTov19R3SyIT2x3JAy7S
/LNWqVeZS41RtM8uSu56PhghE7aAP9PigFTI3CUargpx1DQh6xiHKRR57ZMrLcd4
l6tj8yb4Hl+OeFRQMcoim696lPMSqzVtJ0epP7yNsz2LFaRmkRP/hf+S4JlSs8uC
wzAl9eJR2h1v1WoBr0pAW2gjjd8VyKWhaKjneicJPqo5GDvhDl+lbrpqSwSHENlH
DVyC+XvAjvTf4JhTQE/M1L/sGrqqa65n+WF4ZqauiDvn1bUw0vnL0oaiK/hyH1YG
XW7khJ7JDlw/6LFNZ6Ih0UuVRTzVBBBz3Sipw5hgM9ztKEYLMI5zlwWGlhEjMnxD
X5WauIUWjPv3dKQp1qTthN7Fgv3/2J6j+2/tMAfWeWB1tL8H4lVPUCfcpQpkTP/E
HTnB3oaRiYy6GDuGKsNkhEUvlV2AnVAxO17IN5QQ2lMQ261zaPj9y9v1oCQlzGfm
UKRJWFGbsooapdm7DTrqrfO+zyRXWPe6GRnYlmeXTRWi8CEIXpCkhhf8rma8KNnW
S96jsTSU97Lo0hnIbL+4o3qf2BiYcfIwfoIXzUaj5ajGEA==
=CmYA
-----END PGP PUBLIC KEY BLOCK-----
K
RUN cat > /tmp/sums <<'S'
0153d60799f66344f4b1d13e0de28edaf25aed384453b3ac2e5dd15e06ba70e7  clang-22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
ac892fc10747d72b26f02cb3c256100db5f07d7fafab3a50742ea4e3d7f841ce  clang-tools-22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
d3a8cd0089d4756f045aea2f320c35dd372ca88c774e3e90c9645b6a404110f7  libclang-common-22-dev_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
819cccae27885e70ecb23c4a42065ce50bba8c62740b6728f637698de76faa3d  libclang-cpp22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
00c093f3028f821df6272d74b66bdcd4a8db474d1b4d22769a0ba166d5864e79  libclang1-22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
4bd592cab11e90e5b8625b5e3a1ceb5936e843c63bf7394f6f6506aa41302164  libllvm22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
7d04467abbfa07c704fa245adc31203fe960b6480f9996690997f7774e116d94  lld-22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
867511067985ba99704fb55a6517111f51f75a2006d80f927271d6fce434ecbf  llvm-22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
d3aa93146a17065a12428a0db4f94eaf77475e25030784235396dc67b841cd01  llvm-22-dev_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
458f1f12623e9b529e56cc1937909a5bf6ba01eb035a7cfc3f38004d8e86e165  llvm-22-linker-tools_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
705c26bf6518f209558dd8eada84a87c90adc827c1f906c1eecbcdf1e472c7da  llvm-22-runtime_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
5cb83fa958970200d7952004f9471e4e314056cf8a11f188bb03f8a48d14dd56  llvm-22-tools_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_amd64.deb
da22322e05193d13260229d93c6f1c313031478e7fca846690a1771537c78cc4  libllvm22_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_arm64.deb
87064cebf1800d7253deab20de78d22762974dea63a0f8f3f4a7442c4e7ca1a2  llvm-22-dev_22.1.8~++20260613092327+e80beda6e255-1~exp1~20260613092437.81_arm64.deb
60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427  SDL3-3.4.22.tar.gz
d73bc5036b6556b741f6985ff600ca720308c5f2850e4a43ceb498bd3de069e7  vulkan-sdk-1.4.341.0.tar.gz
dd881cd289f588cae10e098b675fe77e2dc66cba7246a2ef2381f33a0f363c13  rustup-init
09cbf0ad7b7e084e3bf1131c6bd970ad34c29c9fcdc8db1f7836463b7322e69a  /opt/rustup/toolchains/1.97.1-x86_64-unknown-linux-gnu/lib/rustlib/multirust-channel-manifest.toml
S
RUN cat > /tmp/pip <<'P'
cmake==3.31.6 --hash=sha256:1c8b05df0602365da91ee6a3336fe57525b137706c4ab5675498f662ae1dbcec
ninja==1.13.0 --hash=sha256:fb46acf6b93b8dd0322adc3a4945452a4e774b75b91293bafcc7b7f8e6517dfa
P
# get URL: the file, in this folder, if it has the checksum that is given above for its name
RUN cat > /usr/local/bin/get <<'G' && chmod +x /usr/local/bin/get
#!/bin/sh -e
sum=$(awk -v name="${1##*/}" '$2 == name { print $1 }' /tmp/sums)
[ -n "$sum" ] || { echo "no checksum for ${1##*/}" >&2; exit 1; }
curl -fsSL --retry 5 -o "${1##*/}" "$1"
echo "$sum  ${1##*/}" | sha256sum -c --quiet -
G

# LLVM's own packages keep one version only, so they are files with checksums; what they need is Ubuntu's.
# (Ubuntu's image has no certificates: the packages that bring them are checked by their signature alone)
RUN for s in jammy jammy-updates jammy-security; do echo "deb https://snapshot.ubuntu.com/ubuntu/$DAY $s main universe"; done > /etc/apt/sources.list \
 && first="-o Acquire::https::Verify-Peer=false -o Acquire::https::Verify-Host=false" \
 && apt-get $first update && apt-get $first install -y --no-install-recommends ca-certificates curl \
 && echo "deb [signed-by=/etc/apt/keyrings/toolchain.asc] https://snapshot.ppa.launchpadcontent.net/ubuntu-toolchain-r/test/ubuntu/$DAY jammy main" \
      > /etc/apt/sources.list.d/toolchain.list \
 && mkdir /tmp/llvm && cd /tmp/llvm \
 && for each in $(awk '/_amd64\.deb$/ { print $2 }' /tmp/sums); do get "https://apt.llvm.org/jammy/pool/main/l/llvm-toolchain-22/$each"; done \
 && apt-get update && apt-get install -y --no-install-recommends ./*.deb \
    g++-14 git python3 python3-pip pkg-config make patch xz-utils nasm unzip \
    libx11-dev libx11-xcb-dev libxcb1-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
    libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev libgl-dev \
    libdecor-0-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev \
    libvulkan-dev libglew-dev libglu1-mesa-dev zlib1g-dev libzstd-dev libopengl-dev libglx-dev \
 && pip3 install --no-cache-dir --require-hashes --only-binary :all: -r /tmp/pip && ln -s /usr/local/bin/ninja /usr/bin/ninja \
 && cd / && rm -rf /tmp/llvm /var/lib/apt/lists/*
ENV CC=clang-22 CXX=clang++-22 AR=llvm-ar-22 RANLIB=llvm-ranlib-22

# SDL linked in, and Vulkan's headers, which are too old in Ubuntu 22.04
RUN set -e; mkdir /tmp/d; cd /tmp/d \
 && get https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz && tar xf SDL3-3.4.22.tar.gz \
 && w=SDL3-3.4.22/src/video/wayland/SDL_waylandevents.c && [ "$(grep -c '^    if (seat->data_device->selection_offer) {$' $w)" = 1 ] \
 && sed -i 's|^    if (seat->data_device->selection_offer) {$|    if (seat->data_device \&\& seat->data_device->selection_offer) { // ps3-pogue: not every desktop has a clipboard|' $w \
 && cmake -G Ninja -S SDL3-3.4.22 -B b -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
      -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_CAMERA=OFF -DSDL_GPU=OFF -DSDL_RENDER=OFF > log 2>&1 \
 && nice ninja -C b install >> log 2>&1 || { tail -40 log; exit 1; } \
 && install -D -m 644 SDL3-3.4.22/LICENSE.txt /usr/share/licences/SDL3/LICENSE.txt \
 && get https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/vulkan-sdk-1.4.341.0.tar.gz \
 && tar xf vulkan-sdk-1.4.341.0.tar.gz && mv Vulkan-Headers-vulkan-sdk-1.4.341.0 vh \
 && cmake -S vh -B vb -DCMAKE_INSTALL_PREFIX=/opt/vulkan > /dev/null && cmake --install vb > /dev/null \
 && install -D -m 644 vh/LICENSE.md /usr/share/licences/Vulkan-Headers/LICENSE.md && rm -rf /tmp/d

# Rust, for pogue-overlay
ARG RUST=1.97.1
ENV RUSTUP_HOME=/opt/rustup CARGO_HOME=/opt/cargo PATH=/opt/cargo/bin:$PATH
ENV CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_LINKER=clang-22
# (rustup checks what it installs against the list of that version, which it keeps: that list has its checksum above too)
RUN cd /tmp && get https://static.rust-lang.org/rustup/archive/1.29.4/x86_64-unknown-linux-gnu/rustup-init && chmod +x rustup-init \
 && ./rustup-init -y --profile minimal --default-toolchain $RUST && rm rustup-init \
 && grep /opt/rustup/ /tmp/sums | sha256sum -c --quiet - && chmod -R a+rX /opt
