// Optional GUI for QEMU on Windows. Build with Build.ps1, next to the ISO.
// Only a link typed or pasted into the edit box and explicitly sent by the
// user goes to the guest. No host drives, clipboard service or TCP listener.
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.IO.Pipes;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Threading.Tasks;
using System.Windows.Forms;

internal sealed class Live : Form {
    readonly TextBox address = new TextBox();
    readonly Button send = new Button();
    readonly Label status = new Label();
    readonly string pipeName = "hmh-" + Guid.NewGuid().ToString("N");
    readonly bool zh = System.Globalization.CultureInfo.CurrentUICulture.Name.StartsWith("zh");
    NamedPipeClientStream pipe;
    Process guest;
    string T(string en, string cn) { return zh ? cn : en; }

    Live() {
        Text = "HMH OS 0.3.3   /   " + T("Send a link", "发送下载链接");
        Font = new Font("Segoe UI", 10);
        BackColor = Color.FromArgb(239, 246, 250);
        ClientSize = new Size(594, 166);
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
        StartPosition = FormStartPosition.CenterScreen;
        var title = new Label {
            Text = T("Paste a file URL here, then open Downloads inside HMH OS.",
                     "请在这里粘贴文件链接，然后打开虚拟机里的「下载」。"),
            Bounds = new Rectangle(20, 18, 550, 30)
        };
        address.Bounds = new Rectangle(20, 57, 430, 32);
        address.MaxLength = 8192;
        send.Bounds = new Rectangle(464, 52, 108, 36);
        send.Text = T("Send link", "发送链接");
        send.Enabled = false;
        send.Click += SendLink;
        AcceptButton = send;
        status.Bounds = new Rectangle(20, 102, 554, 60);
        status.Text = T("Checking the ISO...", "正在校验镜像...");
        Controls.AddRange(new Control[]{title, address, send, status});
        Shown += Launch;
        FormClosed += delegate {
            if (pipe != null) pipe.Dispose();
            if (guest != null) guest.Dispose();
        };
    }
    // Keep the same private disk when the ISO or launcher is upgraded.
    // Publish the blank image only after the complete stream is on disk.
    internal static string DataDisk(string folder) {
        Directory.CreateDirectory(folder);
        string path = Path.Combine(folder, "HMH-Data.qcow2");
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
    async void Launch(object sender, EventArgs e) {
        try {
            string iso = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "HMH-OS-0.3.3-x86_64.iso");
            string qemu = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
                                       "qemu", "qemu-system-x86_64.exe");
            if (!File.Exists(iso)) throw new IOException(T("Place this launcher beside HMH-OS-0.3.3-x86_64.iso.",
                "请将启动器与 HMH-OS-0.3.3-x86_64.iso 放在同一目录。"));
            if (!File.Exists(qemu)) throw new IOException(T("Install 64-bit QEMU in Program Files\\qemu.",
                "请在 Program Files\\qemu 中安装 64 位 QEMU。"));
            using (var input = File.OpenRead(iso))
            using (var sha = SHA256.Create()) {
                string digest = await Task.Run(() => BitConverter.ToString(sha.ComputeHash(input)).Replace("-", ""));
                if (IsDisposed) return;
                if (digest != Release.Sha256) throw new IOException(T("ISO checksum mismatch. Download 0.3.3 again.",
                    "镜像校验失败，请重新下载 0.3.3。"));
                string disk = DataDisk(Path.Combine(Environment.GetFolderPath(
                    Environment.SpecialFolder.LocalApplicationData), "HMH-OS"));
                string args = "-machine q35,accel=whpx:tcg -m 3072 -smp 3 -display gtk,zoom-to-fit=on " +
                    "-device virtio-tablet-pci -vga virtio -nic user,model=virtio-net-pci -boot d " +
                    "-drive if=virtio,format=qcow2,file=\"" + disk.Replace(",", ",,") + "\" " +
                    "-device virtio-serial-pci -chardev pipe,id=hmh,path=" + pipeName +
                    " -device virtserialport,chardev=hmh,name=org.hmh.links -cdrom \"" + iso + "\"";
                guest = Process.Start(new ProcessStartInfo(qemu, args) {
                    WorkingDirectory = Path.GetDirectoryName(qemu), UseShellExecute = false, CreateNoWindow = true
                });
                pipe = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous);
                await pipe.ConnectAsync(12000);
            }
            if (IsDisposed) return;
            guest.EnableRaisingEvents = true;
            guest.Exited += delegate { if (IsHandleCreated) BeginInvoke((Action)Close); };
            if (guest.HasExited) { Close(); return; }
            send.Enabled = true;
            status.Text = T("Apps and documents are saved on this PC. Press Enter to send a URL.",
                "应用和文档自动保存在本机。按回车发送链接，在系统内确认下载。");
            address.Focus();
        } catch (Exception ex) {
            if (!IsDisposed) status.Text = ex.Message;
        }
    }
    async void SendLink(object sender, EventArgs e) {
        if (!send.Enabled || pipe == null) return;
        string value = address.Text.Trim();
        Uri u;
        if (!value.Contains("://")) value = "https://" + value;
        if (!Uri.TryCreate(value, UriKind.Absolute, out u) || u.UserInfo.Length != 0 ||
            (u.Scheme != "http" && u.Scheme != "https") || u.AbsoluteUri.Length > 2047) {
            status.Text = T("Use an HTTP or HTTPS URL of at most 2047 characters.", "请输入不超过 2047 个字符的 HTTP 或 HTTPS 链接。");
            return;
        }
        send.Enabled = false;
        try {
            byte[] line = Encoding.ASCII.GetBytes(u.AbsoluteUri + "\n");
            await pipe.WriteAsync(line, 0, line.Length);
            status.Text = T("Sent. Open Downloads. If the field already contains a link, press Ctrl+V there.",
                "已发送。请打开「下载」，若输入框已有内容，按 Ctrl+V 替换。");
            address.SelectAll();
        } catch (IOException) {
            status.Text = T("VM disconnected.", "虚拟机已断开连接。");
        } catch (ObjectDisposedException) { return; }
        if (!IsDisposed) send.Enabled = true;
    }
    [STAThread]
    static void Main() {
        Application.EnableVisualStyles();
        Application.Run(new Live());
    }
}
