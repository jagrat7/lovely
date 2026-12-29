#!/usr/bin/env bash
# Check a release tarball the way the app uses it.
#
#   bash packaging/release/smoke.sh dist/lovely-<VERSION>-linux-x86_64.tar.gz
#
# Extracts it with --strip-components=1 into a temporary folder, then, from another
# working directory and with no LD_LIBRARY_PATH:
# - ldd on every ELF file must resolve every library;
# - FFmpeg must use the system's libva where there is one, or no graphics card decodes a video;
# - the engine's RUNPATH must still be $ORIGIN:$ORIGIN/lib:$ORIGIN/lib64;
# - `lovely --help` must list every flag the app passes.
# The old names, for WallpaperX's Update button (remove after 1.5.1): the copy of the
# tarball beside it must match its own .sha256, and the old program name must run.
set -euo pipefail

tarball="$(realpath "$1")"
unset LD_LIBRARY_PATH

top="$(tar -tzf "$tarball" | cut -d/ -f1 | sort -u)"
expected="$(basename "$tarball" .tar.gz)"
if [ "$top" != "$expected" ]; then
    echo "the tarball must hold one top-level directory, $expected (found: $top)" >&2
    exit 1
fi

old="linux-wallpaperengine-${expected#lovely-}.tar.gz"
if [ "$(sha256sum <"$tarball")" != "$(sha256sum <"$(dirname "$tarball")/$old")" ]; then
    echo "$old must be a copy of $(basename "$tarball")" >&2
    exit 1
fi
(cd "$(dirname "$tarball")" && sha256sum -c "$old.sha256")

dir="$(mktemp -d)"
trap 'rm -rf "$dir"' EXIT
tar -xzf "$tarball" -C "$dir" --strip-components=1
cd /

fail=0
while IFS= read -r -d '' f; do
    if [ "$(head -c4 "$f" | od -An -c | tr -d ' ')" = '177ELF' ]; then
        if ldd "$f" 2>&1 | grep -q "not found"; then
            echo "unresolved libraries in ${f#"$dir"/}:" >&2
            ldd "$f" | grep "not found" >&2
            fail=1
        fi
    fi
done < <(find "$dir" -type f -print0)
[ "$fail" = 0 ] || exit 1

va="$(ldd "$dir"/lib/libavutil.so.* | sed -n 's/.*libva\.so\.2 => \(\S*\).*/\1/p')"
if ldconfig -p | grep -q 'libva\.so\.2 .*x86-64' && [[ $va == "$dir"/* ]]; then
    echo "FFmpeg uses the bundled libva although the system has one" >&2
    exit 1
fi

for exe in lovely liblovely.so; do
    rp="$(readelf -d -W "$dir/$exe" | sed -n 's/.*(RUNPATH).*\[\(.*\)\]/\1/p')"
    if [ "$rp" != '$ORIGIN:$ORIGIN/lib:$ORIGIN/lib64' ]; then
        echo "$exe has RUNPATH '$rp', expected \$ORIGIN:\$ORIGIN/lib:\$ORIGIN/lib64" >&2
        exit 1
    fi
done

help="$("$dir/lovely" --help 2>&1)" || {
    echo "lovely --help failed:" >&2
    echo "$help" >&2
    exit 1
}
if [ "$(readlink "$dir/linux-wallpaperengine")" != lovely ] || ! "$dir/linux-wallpaperengine" --help >/dev/null 2>&1; then
    echo "linux-wallpaperengine must be a link to lovely that runs" >&2
    exit 1
fi

for flag in --screen-root --window --bg --scaling --fps --no-fullscreen-pause \
    --volume --silent --noautomute --no-audio-processing --assets-dir --disable-mouse \
    --disable-parallax --disable-particles --set-property --headless --frame-stream; do
    if ! grep -q -- "$flag\b" <<<"$help"; then
        echo "--help does not list $flag" >&2
        echo "$help" >&2
        exit 1
    fi
done

echo "smoke test passed: every library resolves and --help lists every flag the app uses"
