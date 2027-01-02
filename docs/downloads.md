# Downloads

Open **Downloads** from the Dock, type a direct file URL and press Enter. A hostname and path default to HTTPS. Click a web link in a Markdown document in Reader to fill the editor. Sites that require a browser login, cookies or JavaScript may return a web page instead of a package.

## Send long links from Windows

1. Install 64-bit QEMU with GTK in `Program Files\qemu`. Download the x86-64 ISO and the optional Windows launcher from the [same release](https://github.com/fengraoyaoshi/HMH-OS/releases/tag/v0.3.6). Keep their original filenames in one folder.
2. Double-click the launcher. It verifies the ISO digest and starts a VM with 3 GiB of RAM and a persistent virtual disk. The launcher is unsigned. Its [source](../tools/windows/Live.cs) and [build script](../tools/windows/Build.ps1) are included.
3. Paste a URL into the Windows text box and click **Send link**. Open Downloads in HMH OS. If the field already contains text, press Ctrl+V inside Downloads to replace it with the last link sent.
4. Review the address and click **Download**. Choose **Open folder** to view files inside the guest.

The launcher sends only the link you submit. It uses a named pipe to a QEMU VirtIO serial port named `org.hmh.links`. Each message is one line of up to 2,047 printable ASCII bytes. The launcher encodes non-ASCII URL characters. It does not monitor the Windows clipboard, expose a network port or expose a Windows filesystem. Keyboard input and Reader work without the launcher.

## Manage the queue

| Action | How |
| --- | --- |
| Start a transfer | Enter or **Download** |
| Replace an address | Ctrl+L, then type |
| Edit an earlier link | Click the row title or select the row and press F2 |
| Select a task | Up or Down. Tab returns to the editor |
| Pause, resume, retry, install or open folder | Click the primary row action or press Enter on the selected row |
| Cancel or remove a partial file | Click **Cancel** or **Remove** |
| Delete a saved file | Click **Delete**, then **Confirm** |
| View files | Ctrl+O or **Open folder** |

Up to 16 entries share one worker. Only one file transfers at a time. Closing or minimizing the window leaves the queue running. A failed request does not block later jobs. Files with the same name get numeric suffixes. Filenames use a restricted ASCII subset. Links may contain private tokens. Avoid sharing screenshots that show them.

**Check the storage indicator.** With an [HMH data volume](apps.md), completed downloads survive a reboot. Transfers are limited to 512 MiB per file and the free space on the volume. In a live session, the temporary download directory is capped at one third of available memory at boot or 512 MiB, whichever is smaller. The queue and unfinished transfers are cleared at restart in both modes. Click **Install** on a completed Alpine Linux APK to hand it to Apps. Other downloads stay in Files.

## Troubleshooting

- **No wired IP** indicates that DHCP has not supplied an address. Check the cable or enable a network adapter with NAT in the VM. The indicator shows lease status. An address alone does not guarantee Internet access. The ISO includes no Wi-Fi firmware or wireless connection manager.
- **Cannot resolve host** means a name lookup failed. Check spelling and the DNS server supplied by DHCP.
- **HTTP 403 or 404** may require a fresh direct link. Click the row to edit the address.
- **Certificate error** means HTTPS authentication failed. Check the guest clock and the server certificate. Redirects from HTTPS to HTTP are blocked.
- **Verify a package** by appending `#sha256=` and the publisher's 64 hexadecimal digits to the direct link. A mismatch discards the partial file. Without that fragment there is no publisher checksum comparison.

## Implementation

[The UI and queue](../gui/app_downloads.c) run in the C desktop. The event loop drains a nonblocking pipe and reaps the worker even when the window is closed. The child drops supplementary groups, switches to UID and GID 65534 and starts [hmh-fetch](../cmd/hmh-fetch/main.go). The URL travels over standard input without shell interpretation.

The worker uses Go's HTTP client, bundled CA roots and a 20-second body inactivity timer. Temporary network failures can trigger two retries after 2 and 4 seconds. Paused files can resume when the server supplies a known size, a strong ETag and a valid partial response. The worker checks the final URL, ETag and Content-Range before appending. A full response restarts at byte zero. A completed download enters the folder through a non-overwriting hard link on the same non-executable filesystem. The file browser hides partial data.

Run `make fetch-test` for loopback HTTP, TLS, checksums, redirects, size limits and range tests. Run `make desktop-test` for queue and input tests in the desktop harness.

## 中文概要

在 Dock 打开「下载」，输入文件直链后按回车。使用可选 Windows 启动器时，可在主机粘贴并发送链接，回到虚拟机确认。输入框里已有内容时，按 Ctrl+V 替换成上次发送的链接。按 Ctrl+O 打开下载目录。临时网络故障最多自动重试两次，能否断点续传取决于服务器。使用数据盘时已完成的下载会保留，临时模式重启清空。Alpine 软件包下载完成后可点「安装」。
