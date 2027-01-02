# Linux apps and persistent storage

## Try Writer in five steps

1. Download the **ISO and Windows launcher** from [v0.3.6](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.6). Leave the filenames unchanged and put both in one folder. Install 64-bit QEMU with GTK in `Program Files\qemu`. Start the launcher. The first boot creates an empty disk automatically.
2. Open **Apps** in the Dock. Look for **Saved on disk**. If you see **Live session**, check the storage section below before saving anything important.
3. Choose **Install** next to **LibreOffice Writer**. Wait for **Open**. Installation uses the guest's wired connection, including QEMU NAT. The first Writer installation used about 1.5 GiB including the Linux runtime, CJK fonts, Chinese language pack and package cache in our test. Allow 2 GiB free.
4. Click **Open** and give the X server and Writer a few seconds to start. Press **F11** for a larger view. Type a sentence, press **Ctrl+S** and save `hello.odt` in Documents. Close the document before rebooting.
5. Select **H → Reboot** at the left end of the Dock. Open **Files** and double-click `hello.odt`. Writer can reopen the document without networking. A saved document survives a restart. An unsaved editing session does not.

![Opening an ODT file from Files after restarting without a network adapter](writer.png)

## Install a package you downloaded

**Downloads** accepts a direct URL. After a signed Alpine Linux package finishes downloading, click **Install** on its row. Alternatively, select a completed `.apk` in `/data/Downloads` in Files and review it in Apps. Ordinary files stay in the download directory. Sending a URL from Windows never starts an install.

## Find and manage packages

Press **F2** or **Ctrl+L** in Apps. Type a package name like `xeyes` or an English keyword such as `word processor` and press **Enter**. The worker reads signed Alpine indexes from the data disk, fetching missing indexes on first use. Your query stays in the guest. Choose **Install** on a result or use **Ctrl+Enter** in the search box to install an exact package name.

![A search for LibreOffice with the network adapter disconnected](catalog.png)

- **Ctrl+1**, **Ctrl+2** and **Ctrl+3** switch between Discover, Installed and Results. The library tracks up to 48 explicitly installed packages separately from their dependencies.
- Check the available space beside the storage indicator. During a download, choose **Cancel** or press **Esc** to stop. The final package transaction must run to completion. Use **Retry** or **F5** to try again after a failure.
- To reclaim space, choose **Clear cache** and confirm. This removes downloaded installer archives and partial packages from the internal cache. It keeps the indexes, installed software, Downloads and Documents. Future installs may need to download archives again.

### Compatibility

- The supported source is **Alpine Linux 3.22, x86_64, main and community**. A downloaded package must match the repository version and signed index. Network access may be required for the indexes, desktop runtime or dependencies.
- An Alpine APK is different from an Android APK. Debian, RPM, AppImage and Windows executables are outside this installer. For an unsupported or outdated file try the Alpine package name in Apps.
- Writer, Calc and Impress have launch shortcuts. Files recognizes ODT, DOC, DOCX, ODS, XLS, XLSX, ODP, PPT and PPTX in Documents and Downloads. Install the matching component first. Downloads is read-only inside Linux apps. Use **Save As** in Documents when editing a download.
- Other launchers can use a simple executable in a matching desktop entry or a same-name binary in `/usr/bin`. Some commands open in xterm. Complex launcher flags, package scripts, system services and GPU requirements can prevent a program from starting. A search result only indicates that Alpine offers the package.

## Work with multiple programs

Linux applications share a single display. **Next window** or **Ctrl+F9** cycles through clients, including minimized windows. **Ctrl+F10** toggles maximization. Press **Ctrl+F12** to return to Apps and choose **Resume** to go back. Closing the HMH window leaves the session running.

**Save all open documents before ending a session.** Choose **End session** and confirm to close all Linux applications together. Now choose **Remove** and confirm for the package you want to uninstall. The session can start again when you open another program. A custom kernel without cgroup v2 support may require a reboot before removal.

![Calc displaying a saved formula after a restart without networking](calc.png)

## Choose your data volume

| Boot method | What persists |
| --- | --- |
| Windows launcher | A growing 4 GiB virtual disk in `%LOCALAPPDATA%\HMH-OS\HMH-Data.qcow2` |
| QEMU with an attached HMH volume | Installed apps, the Linux home directory, documents, completed downloads and files under `/data` |
| USB or physical machine with a prepared ext4 volume | The same data on the dedicated volume |
| ISO alone, missing storage, or **Live only** in GRUB | Temporary RAM session. Package installation is disabled |

The Windows launcher uses 3 GiB RAM. It checks the ISO and creates the disk via a temporary file and rename only when the destination does not exist. Replacing the launcher or ISO leaves that disk intact. Shut down HMH before copying the disk for backup. Never attach the same file to two running VMs. There is no automatic migration of data from a previous RAM-only boot. The disk is not encrypted. The launcher shows the disk path and host free space. Use the folder button to locate the file. The free space shown in Apps is measured inside the guest.

For other QEMU installations, download the blank QCOW2 asset once. Copy it to a new filename without overwriting your existing disk. Reuse the **same working copy** every time.

```sh
cp -n HMH-OS-0.3.6-blank.qcow2 HMH-Data.qcow2
qemu-system-x86_64 -m 3072 -smp 3 -vga virtio -device virtio-tablet-pci \
  -nic user,model=virtio-net-pci -boot d -cdrom HMH-OS-0.3.6-x86_64.iso \
  -drive if=virtio,format=qcow2,file=HMH-Data.qcow2
```

### Dedicated USB or SATA disk

Keep the boot ISO on a separate device. The easiest layout uses one boot stick and a second, empty data stick. Use **only a spare, backed-up target**. Decompress `HMH-OS-0.3.6-blank-ext4.img.gz` and write the resulting **4 GiB raw filesystem** to the dedicated data device with a raw image writer. This overwrites that device. The data image has no partition table or bootloader. Windows may offer to format it. Decline that prompt. Unplug the second device to boot temporarily without it.

An existing, dedicated ext4 partition can also be prepared on Linux. Give that partition the exact label `HMH_DATA` with a disk utility. In its mounted root, create a regular file named `HMH-DATA-V1` with the single line `HMH OS data v1`. Unmount it cleanly. HMH does not repartition or format disks. A normal NTFS, FAT or exFAT data partition cannot host the Linux environment. Use a trusted volume and keep unrelated drives detached. This kernel includes VirtIO block, USB mass storage, SCSI disk and AHCI drivers. It lacks a native NVMe driver.

Choose **Live only** in GRUB to bypass the probe. [The storage script](../system/storage) checks candidates read-only without journal replay, then mounts one matching volume at `/persist`. It falls back to RAM when there is no match or multiple matches in one scan. If a slow device is missed, reconnect before power-on and check the cable, label, marker and filesystem. Check `/run/storage.log` for the result.

### Data layout and execution

- `User` is bound at `/data` with `noexec,nodev,nosuid`. The download worker writes as UID 65534. Incomplete transfers and queue history are cleared on boot. `User/Documents` is writable by the Linux desktop user.
- `apps/installed` stores explicit package names and versions. `cache` holds APK indexes and verified archives. `Linux` contains the Alpine filesystem, APK database and `home/hmh`. The root of HMH OS continues to boot from the read-only ISO and initramfs.
- The [package worker](../cmd/hmh-fetch/apps_linux.go) stages a local package without following symlinks, checks its signature, resolves dependencies against Alpine indexes and fetches up to six archives at a time. The final apk-tools transaction uses local files, with package scripts and commit hooks disabled. The application registry is replaced after successful installation and synced. A power loss during an APK transaction can still require recovery from a backup.
- [The session setup](../system/linux-session) binds Documents and Downloads and prepares private temporary filesystems. The [desktop bridge](../gui/linux_apps.inc) drops groups and runs Xvfb, Openbox, the input helper and applications as UID 1000 in the Alpine chroot. The 1280 × 768 software display scales to fit the HMH window. The desktop reads changed pixels from the XWD framebuffer and sends keyboard and mouse events via a local socket to [XTest](../system/xinput.c). No X11 TCP listener is required.
- The main HMH desktop and installer still run as root. Linux clients share a local X session and the host kernel. Treat the chroot and the marked disk as trusted, and use a disposable VM for testing unfamiliar software. Diagnostics are in `/run/apps.log` and `/run/apps.status`.

## 中文概要

Windows 用户下载同版 ISO 和启动器，放在同一目录，安装 64 位 QEMU 后双击启动器。首次运行会创建 4 GiB 的虚拟数据盘，位置是 `%LOCALAPPDATA%\HMH-OS\HMH-Data.qcow2`。后续启动会复用它。关机后可复制这一文件备份。

打开「应用」，看到「已启用持久化」后，在 LibreOffice Writer 右侧点击「安装」，完成后点击「打开」。首次安装需要联网，含依赖和缓存约占 1.5 GiB。按 Ctrl+S 将文档保存到 Documents，重启后从「文件」打开。按 Ctrl+F12 返回应用列表。卸载前先保存所有文档，再结束会话，这会关闭所有 Linux 程序。支持从「下载」安装 Alpine 3.22 x86_64 的官方签名软件包，不支持安卓 APK、DEB 或 RPM。

按 F2 输入软件包名或英文关键词，回车搜索。第一次需要联网获取索引。下载可取消，按 F5 重试。清理缓存会保留索引、已安装的软件、文档和下载目录。按 Ctrl+F9 切换 Linux 窗口，Ctrl+F10 切换最大化。

![中文应用列表](apps-zh.png)

实体机建议使用独立的启动 U 盘和数据 U 盘。空白数据镜像解压后为 4 GiB，写入会覆盖目标盘，请先备份并核对设备。也可用卷标为 `HMH_DATA` 的专用 ext4 分区，在分区根目录放置 `HMH-DATA-V1`，文件内容为一行 `HMH OS data v1`。系统不会自动格式化。显示「临时模式」时请勿保存重要文件。
