# Build environment for ps3-pogue: clang and LLVM 22 on Ubuntu 22.04, so the program runs on glibc 2.35 and later (2022 on).
# LLVM is needed twice: to compile RPCS3, and inside it, where it turns the console's programs into the computer's own.
FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl gnupg software-properties-common \
 && add-apt-repository -y ppa:ubuntu-toolchain-r/test \
 && curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/trusted.gpg.d/llvm.asc \
 && echo "deb http://apt.llvm.org/jammy/ llvm-toolchain-jammy-22 main" > /etc/apt/sources.list.d/llvm.list \
 && apt-get update && apt-get install -y --no-install-recommends \
    clang-22 lld-22 llvm-22-dev g++-14 ninja-build git python3 python3-pip pkg-config make patch xz-utils nasm unzip \
    libx11-dev libx11-xcb-dev libxcb1-dev libxext-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
    libxss-dev libxtst-dev libxfixes-dev libxkbcommon-dev libwayland-dev wayland-protocols libegl-dev libgl-dev \
    libdecor-0-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev \
    libvulkan-dev libglew-dev libglu1-mesa-dev zlib1g-dev libzstd-dev \
 && pip3 install --no-cache-dir cmake==3.31.6 && rm -rf /var/lib/apt/lists/*
ENV CC=clang-22 CXX=clang++-22 AR=llvm-ar-22 RANLIB=llvm-ranlib-22

# SDL linked in, and Vulkan's headers, which are too old in Ubuntu 22.04
RUN cat > /tmp/sums <<'S'
30d4aa2b3037718142b32dffd4e72f917ebb6cc5227150e7bb9c45efb2153aeb  sdl.tar.gz
S
RUN set -e; mkdir /tmp/d; cd /tmp/d \
 && curl -fsSL --retry 5 -o sdl.tar.gz https://github.com/libsdl-org/SDL/releases/download/release-3.4.14/SDL3-3.4.14.tar.gz \
 && sha256sum -c /tmp/sums && tar xf sdl.tar.gz \
 && u=SDL3-3.4.14/src/core/linux/SDL_udev.c && [ "$(grep -A1 'Do an initial scan' $u | grep -c 'SDL_UDEV_Scan();')" = 1 ] \
 && sed -i -e '/^ *SDL_UDEV_Scan();$/d' -e 's|// Do an initial scan of existing devices|// ps3-pogue: no look at all devices here. Nobody listens yet, and those who need one ask for it once they do|' $u \
 && cmake -G Ninja -S SDL3-3.4.14 -B b -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
      -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_CAMERA=OFF -DSDL_GPU=OFF -DSDL_RENDER=OFF > log 2>&1 \
 && nice ninja -C b install >> log 2>&1 || { tail -40 log; exit 1; } \
 && install -D -m 644 SDL3-3.4.14/LICENSE.txt /usr/share/licences/SDL3/LICENSE.txt \
 && git clone -q --depth 1 -b vulkan-sdk-1.4.341.0 https://github.com/KhronosGroup/Vulkan-Headers.git vh \
 && cmake -S vh -B vb -DCMAKE_INSTALL_PREFIX=/opt/vulkan > /dev/null && cmake --install vb > /dev/null \
 && install -D -m 644 vh/LICENSE.md /usr/share/licences/Vulkan-Headers/LICENSE.md && rm -rf /tmp/d

# Rust, for pogue-overlay
ARG RUST=1.97.1
ENV RUSTUP_HOME=/opt/rustup CARGO_HOME=/opt/cargo PATH=/opt/cargo/bin:$PATH
ENV CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_LINKER=clang-22
RUN curl -fsSL https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain $RUST && chmod -R a+rX /opt

# RPCS3 links OpenGL by its vendor-neutral names; CMake looks for C++ modules with clang-tools
RUN apt-get update && apt-get install -y --no-install-recommends libopengl-dev libglx-dev libegl-dev clang-tools-22 && rm -rf /var/lib/apt/lists/* \
    && pip3 install --no-cache-dir ninja==1.13.0 && ln -sf /usr/local/bin/ninja /usr/bin/ninja
