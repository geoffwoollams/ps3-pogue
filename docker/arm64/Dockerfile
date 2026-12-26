# What docker/Dockerfile has (its image is ps3-pogue-build), and the libraries of an ARM64 Ubuntu 22.04 beside its own:
# clang there builds for either. LLVM's can't be installed beside its own, so it is only unpacked, in /opt/arm64.
FROM ps3-pogue-build
RUN sed -i 's/^deb http/deb [arch=amd64] http/' /etc/apt/sources.list \
 && for s in jammy jammy-updates jammy-security; do \
        echo "deb [arch=arm64] http://ports.ubuntu.com/ubuntu-ports $s main universe"; done > /etc/apt/sources.list.d/arm64.list \
 && dpkg --add-architecture arm64 \
 && apt-get update && apt-get install -y --no-install-recommends \
    libstdc++-14-dev:arm64 libc6-dev:arm64 \
    libx11-dev:arm64 libx11-xcb-dev:arm64 libxcb1-dev:arm64 libxext-dev:arm64 libxrandr-dev:arm64 libxinerama-dev:arm64 \
    libxcursor-dev:arm64 libxi-dev:arm64 libxss-dev:arm64 libxtst-dev:arm64 libxfixes-dev:arm64 libxkbcommon-dev:arm64 \
    libwayland-dev:arm64 libegl-dev:arm64 libgl-dev:arm64 libglx-dev:arm64 libopengl-dev:arm64 libdecor-0-dev:arm64 \
    libasound2-dev:arm64 libpulse-dev:arm64 libpipewire-0.3-dev:arm64 libudev-dev:arm64 libdbus-1-dev:arm64 \
    libvulkan-dev:arm64 libglew-dev:arm64 libglu1-mesa-dev:arm64 zlib1g-dev:arm64 libzstd-dev:arm64 \
    libtinfo-dev:arm64 libxml2-dev:arm64 libffi-dev:arm64 libz3-dev:arm64 \
 && cd /tmp && apt-get download llvm-22-dev:arm64 libllvm22:arm64 && for each in *_arm64.deb; do dpkg -x "$each" /opt/arm64; done && rm ./*_arm64.deb \
 && ln -s /usr/lib/llvm-22/bin /opt/arm64/usr/lib/llvm-22/bin \
 && rm -rf /var/lib/apt/lists/*
COPY toolchain.cmake /opt/arm64/toolchain.cmake
# SDL linked in, as for x86_64
RUN set -e; mkdir /tmp/d; cd /tmp/d \
 && curl -fsSL --retry 5 -o sdl.tar.gz https://github.com/libsdl-org/SDL/releases/download/release-3.4.14/SDL3-3.4.14.tar.gz \
 && sha256sum -c /tmp/sums && tar xf sdl.tar.gz \
 && u=SDL3-3.4.14/src/core/linux/SDL_udev.c && [ "$(grep -A1 'Do an initial scan' $u | grep -c 'SDL_UDEV_Scan();')" = 1 ] \
 && sed -i -e '/^ *SDL_UDEV_Scan();$/d' -e 's|// Do an initial scan of existing devices|// ps3-pogue: no look at all devices here. Nobody listens yet, and those who need one ask for it once they do|' $u \
 && cmake -G Ninja -S SDL3-3.4.14 -B b -DCMAKE_TOOLCHAIN_FILE=/opt/arm64/toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/arm64/usr \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_CAMERA=OFF -DSDL_GPU=OFF -DSDL_RENDER=OFF > log 2>&1 \
 && nice ninja -j6 -C b install >> log 2>&1 || { tail -40 log; exit 1; } \
 && rm -rf /tmp/d
ENV CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=/usr/local/bin/clang-aarch64
RUN printf '#!/bin/sh\nexec clang-22 --target=aarch64-linux-gnu -fuse-ld=lld "$@"\n' > /usr/local/bin/clang-aarch64 \
 && chmod +x /usr/local/bin/clang-aarch64 \
 && rustup target add aarch64-unknown-linux-gnu && chmod -R a+rX /opt
# LLVM's CMake files check that parts exist which are in packages that nothing here uses: empty files do
RUN cd /opt/arm64/usr/lib/llvm-22 && touch bin/llvm-cas lib/LLVMPolly.so lib/LLVMgold.so lib/libLTO.so.22.1 lib/libPolly.a lib/libPollyISL.a
