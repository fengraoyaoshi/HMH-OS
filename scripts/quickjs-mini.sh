#!/bin/sh
# Reproducible QuickJS interpreter library for js/main.c. No qjs executable,
# module loader or convenience bindings are exported to browser pages.
set -eu
: "${WORK:=/tmp/hmh-qjs}"
: "${JS_PREFIX:=/opt/quickjs}"
: "${JOBS:=4}"
version=2026-06-04
digest=b376e839b322978313d929fd20663b11ba58b75df5a46c126dd19ea2fa70ad2a
archive=quickjs-$version.tar.xz
mkdir -p "$WORK" "$JS_PREFIX"
if [ ! -s "$WORK/$archive" ]; then
    if [ -n "${HOSTSRC:-}" ]; then
        curl -fsSL --retry 2 -o "$WORK/$archive" "$HOSTSRC/src/$archive" ||
            curl --proto '=https' -fsSL --retry 2 -o "$WORK/$archive" "https://bellard.org/quickjs/$archive"
    else
        curl --proto '=https' -fsSL --retry 2 -o "$WORK/$archive" "https://bellard.org/quickjs/$archive"
    fi
fi
printf '%s  %s\n' "$digest" "$WORK/$archive" | sha256sum -c -
build=$(mktemp -d "$WORK/js.XXXXXX")
trap 'rm -rf "$build"' EXIT
tar xf "$WORK/$archive" -C "$build"
src="$build/quickjs-$version"
make -C "$src" -j"$JOBS" libquickjs.a
for f in libquickjs.a quickjs.h quickjs-libc.h LICENSE VERSION; do
    install -m644 "$src/$f" "$JS_PREFIX/$f"
done
