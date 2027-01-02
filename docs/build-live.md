# Rebuild the 0.3.6 live ISO

Download the [release assets](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.6). The file named `HMH-OS-0.3.6-sources.tar.gz` includes the OS checkout at the release tag, the Linux and BusyBox archives, GRUB packaging sources, the JPEG library, musl and the apk-tools, OpenSSL and zlib source inputs used for the package installer. GitHub's automatic source links include only the OS checkout. Verify the downloads in an empty directory.

```sh
sha256sum --check --ignore-missing SHA256SUMS
tar xzf HMH-OS-0.3.6-sources.tar.gz
cd HMH-OS-0.3.6-sources
root=$PWD
```

## Toolchain

The download worker uses the Go standard library. We cross-compiled the release worker with Go 1.27.5 for Linux amd64. The desktop and image build used Alpine Linux 3.22 x86-64, GCC 14.2, GNU make, musl, libjpeg-turbo 3.1.0-r0, GRUB 2.12-r7 and xorriso 1.5.6. Install the build tools in a disposable guest. The dependencies below are build inputs. For a desktop-only host test, use the shorter list in the [README](../README.md).

```sh
apk add go ca-certificates-bundle build-base linux-headers python3 bash bc perl bison flex patch \
    openssl-dev elfutils-dev ncurses-dev gzip xz zstd diffutils file \
    apk-tools-static libx11-dev libxtst-dev libjpeg-turbo-dev libjpeg-turbo-static grub grub-bios grub-efi xorriso mtools dosfstools
```

Alpine's BusyBox supplies cpio. Both `/usr/lib/grub/i386-pc` and `/usr/lib/grub/x86_64-efi` must exist for the hybrid image. The included GRUB and JPEG package recipes identify the Alpine inputs and carry upstream archives and local patches. To rebuild those packages instead of installing them, use the corresponding Alpine package build environment and run `abuild -r` in each recipe directory with the supplied archives in the distfiles cache.

## Kernel and utilities

```sh
tar xf linux-6.12.119.tar.xz
(
    cd linux-6.12.119
    cp "$root/HMH-OS/configs/linux-6.12.119.config" .config
    patch -p1 < "$root/HMH-OS/configs/virtio-damage-6.12.119.patch"
    make olddefconfig
    make -j4 bzImage
)
tar xf busybox-1.36.1.tar.bz2
(
    cd busybox-1.36.1
    cp "$root/HMH-OS/configs/busybox-1.36.1.config" .config
    yes "" | make oldconfig
    make -j4
)
```

## Desktop and boot image

```sh
cd "$root/HMH-OS"
make fetch-test
make -j4 check desktop-test compose-test
make -j4 iso CA_BUNDLE="$root/ca-certificates.crt" BUSYBOX="$root/busybox-1.36.1/busybox" \
    KERNEL="$root/linux-6.12.119/arch/x86/boot/bzImage"
python3 scripts/check-live.py build/rootfs.cpio.gz
xorriso -indev build/hmh-os.iso -report_el_torito plain
```

The public packaging path builds a fresh initramfs. It contains a BusyBox environment, one static graphical program, a separate Go download worker, wired DHCP scripts, CA certificates, font data, manual, init files and notices. [The payload check](../scripts/check-live.py) rejects unexpected files and known markers of the browser build. Neither project checkout is fetched by the build. The live root is volatile. The [storage probe](../system/storage) looks for a dedicated marked ext4 volume unless the command line has `hmh.live=1`. See [data disk setup](apps.md#choose-your-data-volume). Build the input bridge with musl so it can run inside the Alpine root. Pass `APK_STATIC=/path/to/apk.static` for a nonstandard build path. Bootloader timestamps, filesystem IDs and compiler versions may change the final hash. Use the published digests to check downloads.

Go 1.22 or newer can build the worker from `cmd/hmh-fetch`. The release bundle contains the exact CA file from the Alpine package. For a checkout-only build, omit `CA_BUNDLE` to use the local Linux trust bundle. To cross-compile on another host, run `CGO_ENABLED=0 GOOS=linux GOARCH=amd64 go build -trimpath -ldflags="-s -w" -o /path/to/hmh-fetch .` in the module and pass `FETCH=/path/to/hmh-fetch` to make.

To rebuild the optional launcher on 64-bit Windows, place the ISO under its release filename in a directory and run `./tools/windows/Build.ps1 -Directory <directory>` in PowerShell from the checkout. The script uses the .NET Framework C# compiler and embeds the ISO digest and [blank QCOW2 template](../assets/storage/HMH-Data.qcow2.gz).

## Recreate a blank data disk

In a **new, empty working directory**, run the following with e2fsprogs and qemu-img installed. All commands target regular files. The volume UUID, time and resulting hash can differ.

```sh
set -eu
mkdir -p seed/User/hmh seed/User/Downloads seed/User/Documents
printf 'HMH OS data v1\n' > seed/HMH-DATA-V1
truncate -s 4G volume.img
mkfs.ext4 -q -F -L HMH_DATA -m 1 -i 32768 \
  -E lazy_itable_init=1,lazy_journal_init=1 -d seed volume.img
qemu-img convert -f raw -O qcow2 volume.img HMH-Data.qcow2
qemu-img check HMH-Data.qcow2
qemu-img compare -f raw -F qcow2 volume.img HMH-Data.qcow2
gzip -n -c HMH-Data.qcow2 > HMH-Data.qcow2.gz
gzip -n -c volume.img > HMH-OS-0.3.6-blank-ext4.img.gz
```

The launcher expects the compressed QCOW2 in `assets/storage/HMH-Data.qcow2.gz`. No guest home directory with installed apps belongs in a release.

## Release tests

On 0.3.6 we opened the H menu on a 2560 × 1440 VirtIO desktop and a 1024 × 768 UEFI compatibility display under QEMU with WHPX. We tested dismissal, the bottom-edge reveal, exiting fullscreen and the menu position after minimizing Clock. The guest serial consoles confirmed restart and power off. The compositor replay matched for all 1,016 samples.

Under QEMU with WHPX, 0.3.5 restored a 1920 × 1080 render surface on a 2560 × 1440 output, Chinese UI, light theme, violet accent, 150% mouse speed, large cursor and reverse scrolling from a test disk. We opened readme.txt from the desktop and ran id, pwd and uname in Command. Ctrl+C interrupted sleep and the next command ran in the same window. These checks used virtual hardware.

For 0.3.4 we attached the same VirtIO disk to successive QEMU guests under WHPX. We created an ODT in Writer under 0.3.3, added Calc under 0.3.4, saved a spreadsheet with a SUM formula and cleared 466.7 MiB of package archives. Without a network adapter, we searched the cached catalog and reopened both documents. The spreadsheet still displayed 467. Separate tests covered cancelling and retrying a Writer install, handing a signed xcalc download to Apps, switching between Mousepad and AbiWord, and ending a session before removal. These tests used virtual hardware.

The 0.3.3 checks used QEMU with WHPX. A fresh data disk extracted by the Windows launcher was attached over VirtIO. A real installation of Writer downloaded 310 packages including dependencies. We saved an ODT and opened a saved file from Files with networking disabled. A completed xcalc APK was installed through Downloads, launched from an emulated USB disk offline and removed on a later boot. Ordinary text renamed to .apk was rejected. The Live only entry ignored a marked disk. The USB image also booted with x86-64 UEFI and a second, raw USB data device. These are VM tests. We did not overwrite physical drives.

The earlier 0.3.2 ISO was booted with QEMU under WHPX, 512 MiB RAM, QEMU user networking and no persistent guest data disk. BIOS and UEFI booted from both CD and an emulated USB stick. The default QEMU VirtIO (DRM) and standard VGA (fbdev) configurations both reached 2560 × 1440 with a 1:1 desktop. The tests switched to a 1920 × 1080 render size and back to native QHD. A 3840 × 2160 VirtIO output retained 2× Auto scaling. The compatibility entry produced 1024 × 768 on standard VGA. The tests also exercised Clock, minimize and restore, fullscreen, bottom-edge Dock reveal and Settings over a running clock. Download tests exercised VirtIO and E1000, a GitHub HTTPS release asset, HTTP 404, pause and resume against a local range server, queueing, duplicate filenames and confirmed deletion. These are virtual hardware results.

## 中文概要

下载同一版本的 ISO、源码包和 SHA256SUMS。完整源码包提供 HMH OS、Linux、BusyBox、CA 证书以及 GRUB 等构建输入。下载进程使用 Go 编译。上面的命令以 Alpine x86-64 环境为例。系统从只读镜像启动，使用带标记的专用 ext4 数据盘持久化应用和文件。选择 Live only 可忽略数据盘。在虚拟机中验证了安装 Writer、离线打开文档、从下载目录安装软件、模拟 USB 数据盘和卸载。未进行实体硬件验证。
