#!/bin/sh
# Minimal public preview. MEDIA=1 adds Wave, JS and ALSA on Alpine x86_64.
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
install -m755 system/init "$root/init"
install -m644 system/inittab "$root/etc/inittab"
install -m644 gui/cjk16.bin gui/OFL.txt LICENSE NOTICE "$root/usr/share/hmh/"
if [ "${MEDIA:-0}" = 1 ]; then
    sh scripts/install-wave.sh "$root" build/hmh-stream assets/wave \
        assets/licenses/ffmpeg/COPYING.LGPLv2.1 build/hmh-js
    install -m755 system/dhcp "$root/bin/wave-dhcp"
fi
(cd "$root" && find . | cpio -o -H newc) > build/rootfs.cpio
gzip -f build/rootfs.cpio
