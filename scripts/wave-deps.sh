#!/bin/sh
# Build the pinned libraries for Wave under the checkout. No system install.
# An optional source cache may contain both upstream .tar.xz files.
set -eu
root=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
: "${WAVE_SOURCE_CACHE:=$root/build/sources}"
: "${JOBS:=4}"
export JOBS
mkdir -p "$WAVE_SOURCE_CACHE" "$root/build/deps"
cache=$(CDPATH= cd "$WAVE_SOURCE_CACHE" && pwd)
work=$(mktemp -d "$root/build/wave-deps.XXXXXX")
trap 'rm -rf "$work"' EXIT
version=8.1.4
name=ffmpeg-$version.tar.xz
sum=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
if [ ! -s "$cache/$name" ]; then
    curl --proto '=https' --proto-redir '=https' -fsSL --retry 3 \
        "https://ffmpeg.org/releases/$name" -o "$work/$name"
    printf '%s  %s\n' "$sum" "$work/$name" | sha256sum -c -
    mv "$work/$name" "$cache/$name"
fi
printf '%s  %s\n' "$sum" "$cache/$name" | sha256sum -c -
tar xf "$cache/$name" -C "$work"
(
    cd "$work/ffmpeg-$version"
    PREFIX="$root/build/deps/ffmpeg" sh "$root/scripts/ffmpeg-min.sh"
)
WORK="$cache" JS_PREFIX="$root/build/deps/quickjs" sh "$root/scripts/quickjs-mini.sh"
printf '%s\n' 'Libraries ready. Run make browser-test paint-test in the project directory.'
