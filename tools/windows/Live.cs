// Windows launcher for HMH OS. Only explicitly submitted links are sent to
// the guest. No shared host folder, clipboard service or network listener.
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.IO.Pipes;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

internal sealed class Live : Form {
    const string DiskName = "HMH-Data.qcow2";
    const string IsoName = "HMH-OS-" + Release.Version + "-x86_64.iso";
    readonly string folder = Path.Combine(Environment.GetFolderPath(
        Environment.SpecialFolder.LocalApplicationData), "HMH-OS");
    readonly bool zh = System.Globalization.CultureInfo.CurrentUICulture.Name.StartsWith("zh");
    readonly Color ink = Color.FromArgb(24, 46, 72);
    readonly Color muted = Color.FromArgb(62, 88, 112);
    readonly Color accent = Color.FromArgb(13, 105, 128);
    readonly TextBox address = new TextBox(), path = new TextBox();
    readonly Button action = new Button(), open = new Button();
    readonly Label status = new Label(), space = new Label(), backup = new Label();
    readonly ToolTip hints = new ToolTip();
    readonly System.Windows.Forms.Timer refresh = new System.Windows.Forms.Timer();
    NamedPipeClientStream pipe;
    bool launching, running;
    string T(string en, string cn) { return zh ? cn : en; }

    Live(EventWaitHandle wake) {
        SuspendLayout();
        AutoScaleDimensions = new SizeF(96, 96);
        AutoScaleMode = AutoScaleMode.Dpi;
        Text = "HMH OS " + Release.Version + "   /   " + T("Virtual machine", "虚拟机");
        Font = new Font("Segoe UI", 10);
        BackColor = Color.FromArgb(240, 246, 251);
        ForeColor = ink;
        ClientSize = new Size(594, 286);
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
        StartPosition = FormStartPosition.CenterScreen;

        var title = new Label {
            Text = T("Send a link to Downloads", "发送链接到「下载」"),
            Font = new Font(Font, FontStyle.Bold),
            Bounds = new Rectangle(20, 14, 550, 25)
        };
        address.Bounds = new Rectangle(20, 49, 418, 28);
        address.MaxLength = 8192;
        address.AccessibleName = T("Download URL", "下载链接");
        ConfigureButton(action, new Rectangle(450, 43, 124, 36), accent, Color.White);
        action.Enabled = false;
        action.Text = T("Send link", "发送链接");
        action.Click += delegate {
            if (running) SendLink();
            else if (!launching) Launch();
        };
        AcceptButton = action;
        status.Bounds = new Rectangle(20, 88, 554, 46);
        status.AutoEllipsis = true;
        status.UseMnemonic = false;

        var storage = new Panel { BackColor = Color.White, Bounds = new Rectangle(16, 137, 562, 134) };
        var heading = new Label {
            Text = T("Persistent data disk", "持久化数据盘"),
            Font = title.Font, Bounds = new Rectangle(14, 12, 386, 24)
        };
        ConfigureButton(open, new Rectangle(413, 9, 135, 32),
                        Color.FromArgb(224, 241, 246), accent);
        open.Text = T("Open folder", "打开文件夹");
        open.Click += delegate {
            try {
                Process.Start(new ProcessStartInfo(folder) { UseShellExecute = true });
            } catch (Exception ex) { Report(ex.Message, true); }
        };
        path.Bounds = new Rectangle(14, 44, 534, 26);
        path.BorderStyle = BorderStyle.None;
        path.ReadOnly = true;
        path.BackColor = Color.White;
        path.ForeColor = ink;
        path.AccessibleName = T("Disk path", "数据盘路径");
        path.Text = Path.Combine(folder, DiskName);
        hints.SetToolTip(path, path.Text);
        space.Bounds = new Rectangle(14, 71, 534, 25);
        space.AutoEllipsis = true;
        backup.Bounds = new Rectangle(14, 99, 534, 25);
        backup.ForeColor = muted;
        storage.Controls.AddRange(new Control[]{heading, open, path, space, backup});
        Controls.AddRange(new Control[]{title, address, action, status, storage});
        refresh.Interval = 15000;
        refresh.Tick += delegate { UpdateStorage(); };
        Shown += delegate {
            refresh.Start();
            Launch();
        };
        // Leave the owner of the disk lease alive even when its window is
        // closed. Double-clicking the launcher restores this same link sender.
        FormClosing += delegate(object sender, FormClosingEventArgs e) {
            if (running && e.CloseReason == CloseReason.UserClosing) {
                e.Cancel = true;
                Hide();
            }
        };
        RegisteredWaitHandle wakeListener = null;
        Load += delegate {
            wakeListener = ThreadPool.RegisterWaitForSingleObject(wake, delegate {
                try {
                    BeginInvoke((Action)delegate {
                        Show();
                        WindowState = FormWindowState.Normal;
                        Activate();
                        address.Focus();
                    });
                } catch (InvalidOperationException) { /* window already gone */ }
            }, null, Timeout.Infinite, false);
        };
        FormClosed += delegate {
            if (wakeListener != null) wakeListener.Unregister(null);
            refresh.Dispose();
            hints.Dispose();
        };
        UpdateStorage();
        ResumeLayout(true);
    }
    void ConfigureButton(Button b, Rectangle bounds, Color bg, Color fg) {
        b.Bounds = bounds;
        b.FlatStyle = FlatStyle.Flat;
        b.FlatAppearance.BorderSize = 0;
        b.BackColor = bg;
        b.ForeColor = fg;
        b.UseVisualStyleBackColor = false;
        b.Cursor = Cursors.Hand;
    }
    void Report(string text, bool error = false) {
        status.ForeColor = error ? Color.FromArgb(163, 45, 33) : muted;
        status.Text = text;
        hints.SetToolTip(status, text);
    }
    static string SizeOf(long bytes) {
        return bytes >= 1073741824 ? (bytes / 1073741824.0).ToString("0.0") + " GiB"
                                   : (bytes / 1048576.0).ToString("0.0") + " MiB";
    }
    void UpdateStorage() {
        open.Enabled = Directory.Exists(folder);
        space.ForeColor = muted;
        try {
            var disk = new FileInfo(path.Text);
            string image = disk.Exists ? T("Image file   ", "镜像文件   ") + SizeOf(disk.Length)
                                       : T("Created on first launch", "首次启动时创建");
            long free = new DriveInfo(Path.GetPathRoot(folder)).AvailableFreeSpace;
            space.Text = image + "      /      " + T("Windows free   ", "Windows 可用空间   ") + SizeOf(free);
            if (free < 2L * 1024 * 1024 * 1024) {
                space.ForeColor = Color.FromArgb(156, 68, 12);
                space.Text += T("    Low space", "    空间不足");
            }
        } catch (Exception) {
            space.Text = T("Storage information unavailable.", "暂时无法读取磁盘空间。");
        }
        backup.Text = T("Shut down HMH OS before copying this disk for backup.",
                        "备份前请先关闭 HMH OS，再复制此数据盘文件。");
    }
    // Keep the same private disk when the ISO or launcher is upgraded.
    // Publish the blank image only after the complete stream is on disk.
    internal static string DataDisk(string folder) {
        Directory.CreateDirectory(folder);
        string path = Path.Combine(folder, DiskName);
        if (File.Exists(path)) return path;
        string tmp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try {
            using (var seed = typeof(Live).Assembly.GetManifestResourceStream("HMH.Data.gz"))
            using (var source = new GZipStream(seed, CompressionMode.Decompress))
            using (var target = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None)) {
                source.CopyTo(target);
                target.Flush(true);
            }
            File.Move(tmp, path);
        } finally {
            if (File.Exists(tmp)) File.Delete(tmp);
        }
        return path;
    }
    // A shared session-local event restores a minimized helper. The on-disk
    // lease also excludes launchers in other Windows sessions. This file is
    // distinct from the image so the lock survives while QEMU writes to it.
    internal static FileStream Lease(string folder) {
        Directory.CreateDirectory(folder);
        return new FileStream(Path.Combine(folder, DiskName + ".lock"),
            FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
    }
    internal static string Arguments(string iso, string disk, string pipeName) {
        return "-machine q35,accel=whpx:tcg -m 3072 -smp 3 -display gtk,zoom-to-fit=on " +
            "-device virtio-tablet-pci -vga virtio -nic user,model=virtio-net-pci -boot d " +
            "-drive if=virtio,format=qcow2,file=\"" + disk.Replace(",", ",,") + "\" " +
            "-device virtio-serial-pci -chardev pipe,id=hmh,path=" + pipeName +
            " -device virtserialport,chardev=hmh,name=org.hmh.links -cdrom \"" + iso + "\"";
    }
    async void Launch() {
        launching = true;
        action.Enabled = false;
        action.Text = T("Starting...", "正在启动...");
        Report(T("Checking the ISO...", "正在校验镜像..."));
        try {
            string iso = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, IsoName);
            string qemu = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
                                       "qemu", "qemu-system-x86_64.exe");
            if (!File.Exists(iso)) throw new IOException(T("Place this launcher beside " + IsoName + ".",
                "请将启动器与 " + IsoName + " 放在同一目录。"));
            if (!File.Exists(qemu)) throw new IOException(T("Install 64-bit QEMU in Program Files\\qemu.",
                "请在 Program Files\\qemu 中安装 64 位 QEMU。"));
            using (var input = File.OpenRead(iso))
            using (var sha = SHA256.Create()) {
                string digest = await Task.Run(() => BitConverter.ToString(sha.ComputeHash(input)).Replace("-", ""));
                if (IsDisposed) return;
                if (digest != Release.Sha256) throw new IOException(T(
                    "ISO checksum mismatch. Download " + Release.Version + " again.",
                    "镜像校验失败，请重新下载 " + Release.Version + "。"));
                using (var lease = Lease(folder)) {
                    string disk = DataDisk(folder);
                    // Detect a previous QEMU process even if its launcher
                    // crashed. Never truncate or replace an existing image.
                    using (File.Open(disk, FileMode.Open, FileAccess.ReadWrite, FileShare.None)) { }
                    UpdateStorage();
                    await RunGuest(qemu, iso, disk);
                }
            }
            if (!Visible) { Close(); return; }
            Report(T("HMH OS shut down. You can now copy the data disk or start again.",
                     "HMH OS 已关机。可复制数据盘进行备份，或再次启动。"));
        } catch (Exception ex) {
            if (IsDisposed) return;
            int code = ex.HResult & 65535;
            string text = ex is IOException && (code == 32 || code == 33) ?
                T("The disk is already in use. Switch to QEMU or shut down the other VM first.",
                  "数据盘已被占用。请切换到 QEMU，或先关闭正在使用该数据盘的虚拟机。") :
                ex.Message;
            Report(text, true);
            if (!Visible) Show();
        } finally {
            launching = false;
            if (!IsDisposed) {
                UpdateStorage();
                action.Text = T("Start again", "再次启动");
                action.Enabled = true;
            }
        }
    }
    static async Task<bool> Connect(NamedPipeClientStream channel) {
        try {
            await channel.ConnectAsync(12000).ConfigureAwait(false);
            return true;
        } catch (TimeoutException) { return false; }
          catch (IOException) { return false; }
          catch (InvalidOperationException) { return false; }
          catch (UnauthorizedAccessException) { return false; }
    }
    // Drain stderr while QEMU runs. Keep only the last useful line. An early
    // exit must report the actual cause without waiting for a pipe timeout.
    internal static string WaitForGuest(Process process) {
        string last = "", line;
        while ((line = process.StandardError.ReadLine()) != null) {
            line = line.Trim();
            if (line.Length > 0) last = line;
        }
        process.WaitForExit();
        return last;
    }
    async Task RunGuest(string qemu, string iso, string disk) {
        string name = "hmh-" + Guid.NewGuid().ToString("N");
        var info = new ProcessStartInfo(qemu, Arguments(iso, disk, name)) {
            WorkingDirectory = Path.GetDirectoryName(qemu), UseShellExecute = false,
            CreateNoWindow = true, RedirectStandardError = true
        };
        Report(T("Starting QEMU...", "正在启动 QEMU..."));
        using (var channel = new NamedPipeClientStream(".", name, PipeDirection.InOut, PipeOptions.Asynchronous))
        using (var process = Process.Start(info)) {
            running = true;
            var elapsed = Stopwatch.StartNew();
            try {
                Task<string> exited = Task.Run(() => WaitForGuest(process));
                Task<bool> connected = Connect(channel);
                if (await Task.WhenAny(exited, connected) == connected && !exited.IsCompleted) {
                    action.Text = T("Send link", "发送链接");
                    if (await connected) {
                        pipe = channel;
                        action.Enabled = true;
                        address.Focus();
                        Report(T("Press Enter to send a URL. Confirm it in Downloads inside HMH OS.",
                                 "按回车发送链接，然后在 HMH OS 的「下载」中确认。"));
                    } else {
                        Report(T("QEMU is running. Link channel unavailable. Enter the URL in Downloads.",
                                 "QEMU 正在运行。链接通道暂时不可用，请直接在「下载」中输入网址。"), true);
                    }
                }
                string detail = await exited;
                if (process.ExitCode != 0 || elapsed.ElapsedMilliseconds < 2500) {
                    string exit = T("QEMU stopped (code ", "QEMU 已退出（代码 ") + process.ExitCode + T("). ", "）。");
                    throw new IOException(exit + (detail.Length > 0 ? detail :
                        T("Check the QEMU installation, available memory and disk access.",
                          "请检查 QEMU 安装、可用内存和数据盘访问权限。")));
                }
            } finally {
                running = false;
                pipe = null;
                action.Enabled = false;
            }
        }
    }
    async void SendLink() {
        var channel = pipe;
        if (!action.Enabled || channel == null) return;
        string value = address.Text.Trim();
        Uri u;
        if (!value.Contains("://")) value = "https://" + value;
        if (!Uri.TryCreate(value, UriKind.Absolute, out u) || u.UserInfo.Length != 0 ||
            (u.Scheme != "http" && u.Scheme != "https") || u.AbsoluteUri.Length > 2047) {
            Report(T("Use an HTTP or HTTPS URL of at most 2047 characters.",
                     "请输入不超过 2047 个字符的 HTTP 或 HTTPS 链接。"), true);
            return;
        }
        action.Enabled = false;
        try {
            byte[] line = Encoding.ASCII.GetBytes(u.AbsoluteUri + "\n");
            await channel.WriteAsync(line, 0, line.Length);
            if (channel != pipe) return;
            Report(T("Sent. Open Downloads. If the field already contains a link, press Ctrl+V there.",
                     "已发送。请打开「下载」，若输入框已有内容，按 Ctrl+V 替换。"));
            address.SelectAll();
            action.Enabled = true;
        } catch (IOException) {
            if (channel == pipe) Report(T("Link disconnected. Enter the URL in Downloads.",
                                          "链接通道已断开。请直接在「下载」中输入网址。"), true);
        } catch (InvalidOperationException) { /* VM already stopped */ }
    }
    [STAThread]
    static void Main() {
        Application.EnableVisualStyles();
        bool first;
        string name = @"Local\HMH-OS-Disk-" + WindowsIdentity.GetCurrent().User.Value;
        using (var wake = new EventWaitHandle(false, EventResetMode.AutoReset, name, out first)) {
            if (!first) { wake.Set(); return; }
            Application.Run(new Live(wake));
        }
    }
}
