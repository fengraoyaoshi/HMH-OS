#!/bin/sh
set -eu
: "${BUSYBOX:?Specify the path of an x86-64 static BusyBox with init and shell}"
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
mkdir -p "$root/bin" "$root/dev" "$root/etc" "$root/proc" "$root/sys" "$root/tmp" "$root/usr/share/hmh"
install -m755 "$BUSYBOX" "$root/bin/busybox"
ln -s busybox "$root/bin/sh"
install -m755 build/hmh-gui "$root/bin/"
install -m755 system/init "$root/init"
cp system/inittab "$root/etc/"
cp gui/cjk16.bin gui/OFL.txt "$root/usr/share/hmh/"
(cd "$root" && find . | cpio -o -H newc) > build/rootfs.cpio
gzip -f build/rootfs.cpio
