#!/bin/sh
# Package a trusted, locally built Alpine x86_64 worker and its loaded DSOs.
# Usage: WAVE_PREFIX=/opt/wave sh scripts/install-wave.sh ROOT HELPER ASSETS LICENSE [JS_HELPER]
set -eu
root=$1
helper=$2
assets=$3
license=$4
: "${WAVE_PREFIX:=/opt/wave}"
[ -n "$root" ] && [ "$root" != / ] && [ -x "$helper" ] && [ -d "$assets" ] && [ -s "$license" ] ||
    { echo "install-wave: missing destination, helper, media or license" >&2; exit 1; }
mkdir -p "$root/bin" "$root/lib" "$root/usr/lib" "$root/usr/share/hmh/wave" \
    "$root/usr/share/hmh/fonts" "$root/usr/share/licenses/ffmpeg" "$root/etc/ssl/certs"
install -m755 "$helper" "$root/bin/hmh-stream"
install -m644 "$assets/../fonts/wave-han.bin" "$root/usr/share/hmh/fonts/"
install -m644 "$(dirname "$0")/../gui/OFL.txt" "$root/usr/share/hmh/fonts/OFL.txt"
if [ -n "${5:-}" ]; then
    install -m755 "$5" "$root/bin/hmh-js"
    install -m644 "$assets/studio.html" "$assets/studio.js" "$assets/stereo.vtt" "$assets/ripple.srt" "$root/usr/share/hmh/wave/"
fi
scripts=$(CDPATH= cd "$(dirname "$0")" && pwd)
cc -Os -s -Wall -o "$root/bin/hmh-audio-init" "$scripts/../system/audio-init.c" -lasound
install -m755 "$scripts/../system/wave-audio" "$root/bin/wave-audio"
install -m644 "$assets"/scope.html "$assets"/scope.js "$root/usr/share/hmh/wave/"
install -m644 "$assets"/field.html "$assets"/harbor.svg "$root/usr/share/hmh/wave/"
install -m644 "$assets"/cover.jpg "$assets"/channels.opus "$assets"/ripple.mp4 "$root/usr/share/hmh/wave/"
install -m644 "$license" "$root/usr/share/licenses/ffmpeg/COPYING.LGPLv2.1"
install -m644 /etc/ssl/certs/ca-certificates.crt "$root/etc/ssl/certs/ca-certificates.crt"
[ -f /lib/ld-musl-x86_64.so.1 ] || { echo "Use Alpine x86_64 to assemble the system image" >&2; exit 1; }
install -m755 /lib/ld-musl-x86_64.so.1 "$root/lib/ld-musl-x86_64.so.1"
ln -sfn ld-musl-x86_64.so.1 "$root/lib/libc.musl-x86_64.so.1"
deps=$(LD_LIBRARY_PATH="$WAVE_PREFIX/lib" ldd "$helper")
printf '%s\n' "$deps" | awk '$2=="=>" && $3 ~ /^\// && $1 !~ /^libc\.musl/ {print $1, $3}' |
    while read -r name src; do
        case "$name" in */*|'') exit 1 ;; esac
        [ -f "$root/usr/lib/$name" ] || install -m755 "$src" "$root/usr/lib/$name"
    done
cp -a /usr/share/alsa "$root/usr/share/"
if [ -d "$assets/../licenses" ]; then cp -a "$assets"/../licenses/. "$root/usr/share/licenses/"; fi
