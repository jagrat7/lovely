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
# - Lovely, the browser and every library in lib/ must have their licenses with them;
# - `lovely --help` must list every flag the app passes.
set -euo pipefail

tarball="$(realpath "$1")"
unset LD_LIBRARY_PATH

top="$(tar -tzf "$tarball" | cut -d/ -f1 | sort -u)"
expected="$(basename "$tarball" .tar.gz)"
if [ "$top" != "$expected" ]; then
    echo "the tarball must hold one top-level directory, $expected (found: $top)" >&2
    exit 1
fi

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

for text in LICENSE licenses/CEF/LICENSE.txt licenses/CEF/CREDITS.html licenses/README.txt; do
    if [ ! -s "$dir/$text" ]; then
        echo "the tarball is missing $text" >&2
        exit 1
    fi
done
while read -r library; do
    package="$(awk -v l="$library" '$1 == l { print $2 }' "$dir/licenses/README.txt")"
    if [ -z "$package" ] || [ ! -s "$dir/licenses/ubuntu/$package.txt" ]; then
        echo "$library has no license in the tarball" >&2
        exit 1
    fi
done < <(find "$dir/lib" -type f -printf '%f\n')

help="$("$dir/lovely" --help 2>&1)" || {
    echo "lovely --help failed:" >&2
    echo "$help" >&2
    exit 1
}

for flag in --screen-root --window --bg --scaling --fps --no-fullscreen-pause \
    --volume --silent --noautomute --no-audio-processing --assets-dir --disable-mouse \
    --disable-parallax --disable-particles --set-property --headless --frame-stream; do
    if ! grep -q -- "$flag\b" <<<"$help"; then
        echo "--help does not list $flag" >&2
        echo "$help" >&2
        exit 1
    fi
done

echo "smoke test passed: every library resolves and has its license, and --help lists every flag the app uses"
