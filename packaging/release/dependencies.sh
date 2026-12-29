#!/usr/bin/env bash
# Installs what building the engine needs on Ubuntu 24.04, for build.sh and the test workflow.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
apt-get update -qq
# build tools, then the libraries the engine links, then the ones libcef.so
# loads, so the bundler can resolve every NEEDED entry while walking the graph
apt-get install -y -qq --no-install-recommends \
    build-essential g++-14 curl git pkg-config ca-certificates python3 patchelf file binutils ispc \
    libgl-dev libegl-dev libglu1-mesa-dev libglew-dev libglfw3-dev \
    libx11-dev libxext-dev libxrandr-dev libxi-dev libxmu-dev libsm-dev libice-dev libxxf86vm-dev \
    libwayland-dev wayland-protocols libdbus-1-dev zlib1g-dev liblz4-dev libfreetype-dev libharfbuzz-dev \
    libsdl2-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev \
    libmpv-dev libpulse-dev librsvg2-2 \
    libnss3 libatk1.0-0t64 libatk-bridge2.0-0t64 libcups2t64 libxcomposite1 libxdamage1 \
    libxkbcommon0 libgbm1 libasound2t64 libpango-1.0-0 libcairo2 libdrm2 libxshmfence1

# Ubuntu's CMake 3.28 doesn't know GCC's C++26 flag
version=4.5.2
sha256=0a00a79ae6bf9f829d9b88a9b1a770db7a5d6fc188cc18cdec698916ec9c257a
archive="$(mktemp)"
curl -fsSL -o "$archive" "https://github.com/Kitware/CMake/releases/download/v$version/cmake-$version-linux-x86_64.tar.gz"
echo "$sha256  $archive" | sha256sum --check --quiet
tar -xzf "$archive" -C /usr/local --strip-components=1
rm "$archive"
