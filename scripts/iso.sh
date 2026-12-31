#!/bin/sh
set -eu
: "${KERNEL:?Set KERNEL to a bootable x86-64 Linux bzImage}"
tree=$(mktemp -d)
trap 'rm -rf "$tree"' EXIT
mkdir -p "$tree/boot/grub"
install -m644 "$KERNEL" "$tree/boot/bzImage"
install -m644 build/rootfs.cpio.gz "$tree/boot/initrd.gz"
install -m644 configs/grub.cfg "$tree/boot/grub/grub.cfg"
install -m644 LICENSE NOTICE THIRD_PARTY.md "$tree/"
mkdir -p "$tree/licenses"
for license in linux busybox grub musl libjpeg-turbo noto-naskh go mozilla apk-tools openssl zlib; do
    cp -R "assets/licenses/$license" "$tree/licenses/"
done
install -m644 gui/OFL.txt "$tree/licenses/OFL-NotoSansSC.txt"
grub-mkrescue --fonts="" --locales="" --themes="" -o build/hmh-os.iso "$tree" -- -volid HMH_OS
