#!/usr/bin/env bash
# Build the release tarball inside an ubuntu:24.04 container.
#
#   bash packaging/release/build.sh            # in the container, from the repo root
#   bash packaging/release/docker-build.sh     # from the host, runs this in docker
#
# Produces, in $OUT_DIR (default dist/):
#   lovely-<VERSION>-linux-x86_64.tar.gz
#   lovely-<VERSION>-linux-x86_64.tar.gz.sha256
#   and a copy of both under the old name, linux-wallpaperengine-<VERSION>-...
#
# The tarball holds one directory, lovely-<VERSION>-linux-x86_64/,
# with everything `cmake --install --component lwe` puts in place, a lib/ folder
# of bundled libraries (see bundle.py), and every ELF stripped.
#
# Environment:
#   BUILD_DIR      cmake build directory (default build)
#   OUT_DIR        where the tarball and checksum go (default dist)
#   SKIP_DEPS=1    don't apt-get the build dependencies
#   JOBS           parallel compile jobs (default nproc)
#   HOST_UID/HOST_GID  chown the build and output directories to this owner when done
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
cd "$repo"

BUILD_DIR="${BUILD_DIR:-build}"
OUT_DIR="${OUT_DIR:-dist}"
JOBS="${JOBS:-$(nproc)}"

VERSION="$(head -n1 VERSION | tr -d '[:space:]')"
if [[ ! $VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "VERSION must hold one line such as 1.2.0 (found '$VERSION')" >&2
    exit 1
fi
NAME="lovely-${VERSION}-linux-x86_64"

if [ -n "${HOST_UID:-}" ]; then
    trap 'chown -R "$HOST_UID:${HOST_GID:-$HOST_UID}" "$BUILD_DIR" "$OUT_DIR" 2>/dev/null || true' EXIT
fi

if [ "${SKIP_DEPS:-0}" != 1 ]; then
    echo "== dependencies =="
    bash "$here/dependencies.sh"
fi

echo "== configure =="
# the default compiler, GCC 13, is too old for C++26
export CC="${CC:-gcc-14}" CXX="${CXX:-g++-14}"
mkdir -p "$BUILD_DIR"
cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -Wno-dev | tee "$BUILD_DIR/configure.log"

# a build that silently lost either of these still compiles, then can't drive a
# Wayland output or render --headless, so stop here instead
if ! grep -q "^WAYLAND_SUPPORT_FOUND:INTERNAL=1" "$BUILD_DIR/CMakeCache.txt"; then
    echo "configure did not find Wayland support" >&2
    exit 1
fi
if ! grep -q "EGL found, enabling --headless" "$BUILD_DIR/configure.log"; then
    echo "configure did not find EGL, so --headless would be missing" >&2
    exit 1
fi

echo "== compile =="
cmake --build "$BUILD_DIR" -j"$JOBS"

echo "== install =="
stage="$BUILD_DIR/release-stage"
rm -rf "$stage"
mkdir -p "$stage"
cmake --install "$BUILD_DIR" --prefix "$stage/$NAME" --component lwe
for exe in lovely lwe-web-helper lwe-web-service lwe_bc7enc liblovely.so lwe-video.so lwe-sound.so lwe-picture.so; do
    if [ ! -f "$stage/$NAME/$exe" ]; then
        echo "the install is missing $exe" >&2
        exit 1
    fi
done

echo "== bundle =="
python3 -I "$here/bundle.py" "$stage/$NAME"

# Old names for WallpaperX's Update button, and the archive copy below: remove after 1.5.1
ln -s lovely "$stage/$NAME/linux-wallpaperengine"

echo "== package =="
mkdir -p "$OUT_DIR"
tarball="$OUT_DIR/$NAME.tar.gz"
tar -C "$stage" --owner=0 --group=0 --numeric-owner --sort=name -czf "$tarball" "$NAME"
(cd "$OUT_DIR" && sha256sum "$NAME.tar.gz" > "$NAME.tar.gz.sha256")
old="linux-wallpaperengine-${VERSION}-linux-x86_64.tar.gz"
cp "$tarball" "$OUT_DIR/$old"
(cd "$OUT_DIR" && sha256sum "$old" > "$old.sha256")

echo "== smoke test =="
bash "$here/smoke.sh" "$tarball"

echo
echo "built $tarball ($(du -h "$tarball" | cut -f1), unpacked $(du -sh "$stage/$NAME" | cut -f1))"
cat "$OUT_DIR/$NAME.tar.gz.sha256"
