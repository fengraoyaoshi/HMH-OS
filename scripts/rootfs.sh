#!/bin/sh
# Bootable desktop with optional persistent storage. Never import an existing root filesystem.
set -eu
: "${BUSYBOX:?Specify an x86-64 static BusyBox with init and shell}"
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
chmod 0755 "$root"
mkdir -p "$root/bin" "$root/dev" "$root/etc" "$root/proc" "$root/sys" \
    "$root/tmp" "$root/run" "$root/usr/share/hmh" "$root/data"
chmod 1777 "$root/tmp"
install -m755 "$BUSYBOX" "$root/bin/busybox"
ln -s busybox "$root/bin/sh"
install -m755 build/hmh-gui "$root/bin/"
strip "$root/bin/hmh-gui"
install -m755 "$FETCH" "$root/bin/hmh-fetch"
install -m755 system/network system/lease system/storage system/linux-session build/hmh-xinput "$root/bin/"
install -m755 "$APK_STATIC" "$root/bin/apk.static"
mkdir -p "$root/etc/apk/keys"
install -m644 assets/alpine-keys/*.rsa.pub "$root/etc/apk/keys/"
mkdir -p "$root/etc/ssl/certs"
install -m644 "$CA_BUNDLE" "$root/etc/ssl/certs/ca-certificates.crt"
install -m755 system/init "$root/init"
install -m644 system/inittab "$root/etc/inittab"
install -m644 gui/cjk16.bin gui/OFL.txt LICENSE NOTICE "$root/usr/share/hmh/"
mkdir -p "$root/usr/share/hmh/fonts"
install -m644 assets/fonts/han.bin "$root/usr/share/hmh/fonts/"
install -m644 assets/licenses/noto-naskh/OFL.txt "$root/usr/share/hmh/fonts/OFL-Arabic.txt"
install -m644 system/readme.txt "$root/usr/share/hmh/readme.txt"
install -m644 system/manual.txt "$root/usr/share/hmh/manual.txt"
(cd "$root" && find . | sort | cpio -o -H newc) > build/rootfs.cpio
gzip -nf build/rootfs.cpio
