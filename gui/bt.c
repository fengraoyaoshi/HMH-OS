/* ============================================================
 *  HMH OS - bt.c : Bluetooth helpers for the GUI
 *
 *  The heavy lifting is done by /bin/bt (bluez bluetoothctl + bluealsa).
 *  Scans and connects are started in a background shell and polled, so the
 *  GUI never blocks.  With -DHMH_HOST a fake device list is returned so the
 *  Settings page can be rendered in the host preview harness.
 * ============================================================ */
#include "bt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef HMH_RADIO_DIR
#define HMH_RADIO_DIR "/tmp"
#endif
#define STATE_FILE HMH_RADIO_DIR "/bt-state"
#ifndef HMH_HOST
#define SCAN_TEMPLATE HMH_RADIO_DIR "/bt-scan-XXXXXX"
static char scan_path[] = SCAN_TEMPLATE;
#endif

static int  g_scan_running, g_scan_ready, g_scan_count;
static BtDev g_devs[BT_MAX_DEV];
static char g_state[96] = "off";
static char g_speaker[20] = "";

static char *shell_quote(const char *s)
{
    size_t n = strlen(s);
    char *out = malloc(n * 4 + 3);
    char *p = out;
    if (!out) return NULL;
    *p++ = '\'';
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\'') { memcpy(p, "'\\''", 4); p += 4; }
        else *p++ = s[i];
    }
    *p++ = '\'';
    *p = 0;
    return out;
}

static void run_bg(const char *cmd)
{
#ifdef HMH_HOST
    (void)cmd;
#else
    char buf[512];
    snprintf(buf, sizeof buf, "(%s) >/dev/null 2>&1 &", cmd);
    system(buf);
#endif
}

int bt_available(void)
{
#ifndef HMH_HOST
    return access("/sys/class/bluetooth/hci0", F_OK) == 0;
#else
    return 1;
#endif
}

const char *bt_adapter_name(void)
{
#ifndef HMH_HOST
    static char name[64];
    FILE *f = fopen("/sys/class/bluetooth/hci0/name", "r");
    if (f) {
        if (fgets(name, sizeof name, f)) {
            char *nl = strpbrk(name, "\r\n");
            if (nl) *nl = 0;
        }
        fclose(f);
        if (name[0]) return name;
    }
    return "hci0";
#else
    return "Intel BE202";
#endif
}

/* return 1 when the saved speaker is remembered */
const char *bt_speaker(void)
{
#ifndef HMH_HOST
    if (g_speaker[0]) return g_speaker;
    FILE *f = fopen("/data/hmh/bt.conf", "r");
    if (f) {
        char line[64];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "addr=", 5)) {
                char *nl = strpbrk(line + 5, "\r\n");
                if (nl) *nl = 0;
                snprintf(g_speaker, sizeof g_speaker, "%s", line + 5);
                break;
            }
        }
        fclose(f);
    }
#endif
    return g_speaker;
}

int bt_state(void)
{
#ifndef HMH_HOST
    FILE *f = fopen(STATE_FILE, "r");
    if (f) {
        char buf[96] = "";
        int valid = fgets(buf, sizeof buf, f) != NULL;
        fclose(f);
        if (valid) {
            char *nl = strpbrk(buf, "\r\n");
            if (nl) *nl = 0;
            snprintf(g_state, sizeof g_state, "%s", buf);
            if (!strncmp(buf, "connected", 9)) return 3;
            if (!strncmp(buf, "connecting", 10)) return 2;
            if (!strncmp(buf, "pairing", 7)) return 2;
            if (!strncmp(buf, "failed", 6)) return 4;
        }
    }
    if (g_scan_running) return 2;
    if (access("/sys/class/bluetooth/hci0", F_OK) != 0) return 0;
    return 1;
#else
    if (g_scan_running) return 2;
    if (!strncmp(g_state, "connected", 9)) return 3;
    if (!strncmp(g_state, "connecting", 10)) return 2;
    if (!strncmp(g_state, "failed", 6)) return 4;
    return 1;
#endif
}

const char *bt_state_text(void) { return g_state; }

void bt_power(int on)
{
    if (on) run_bg("/bin/bt on");
    else    run_bg("/bin/bt off");
}

void bt_scan_start(void)
{
    if (g_scan_running) return;
    g_scan_running = 1;
    g_scan_ready = 0;
    g_scan_count = 0;

#ifndef HMH_HOST
    memcpy(scan_path, SCAN_TEMPLATE, sizeof scan_path);
    int fd = mkstemp(scan_path);
    if (fd < 0) { g_scan_running = 0; g_scan_ready = 1; return; }
    close(fd);
    char cmd[384];
    snprintf(cmd, sizeof cmd,
             "ifconfig lo up; /bin/bt on; { bluetoothctl --timeout 12 scan on 2>/dev/null "
             "| sed -n 's/.*Device \\([0-9A-F:]*\\) \\(.*\\)/\\1 \\2/p' | sort -u; "
             "echo @done; } > %s", scan_path);
    run_bg(cmd);
#endif
}

#ifndef HMH_HOST
static void parse_scan(void)
{
    FILE *f = fopen(scan_path, "r");
    if (!f) return;
    char line[128];
    g_scan_count = 0;
    while (fgets(line, sizeof line, f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = 0;
        if (!strcmp(line, "@done")) { g_scan_running = 0; g_scan_ready = 1; break; }
        if (g_scan_count >= BT_MAX_DEV) continue;
        char addr[18] = "", name[48] = "";
        if (sscanf(line, "%17s %47[^\n]", addr, name) < 1) continue;
        if (!strchr(addr, ':')) continue;
        BtDev *d = &g_devs[g_scan_count++];
        memset(d, 0, sizeof *d);
        snprintf(d->addr, sizeof d->addr, "%s", addr);
        snprintf(d->name, sizeof d->name, "%s", name);
    }
    fclose(f);
    if (g_scan_ready) unlink(scan_path);
}
#endif

int bt_scan_poll(BtDev *out, int max)
{
#ifdef HMH_HOST
    if (g_scan_running) {
        static const char *demo_addr[] = {
            "AC:12:2F:9B:11:07", "00:1B:66:3C:9A:20", "F4:4E:FD:01:AA:31"
        };
        static const char *demo_name[] = { "HMH SoundBar 500", "JBL Flip 6", "Mi Bluetooth Speaker" };
        g_scan_count = 3;
        for (int i = 0; i < 3; i++) {
            memset(&g_devs[i], 0, sizeof g_devs[i]);
            snprintf(g_devs[i].addr, sizeof g_devs[i].addr, "%s", demo_addr[i]);
            snprintf(g_devs[i].name, sizeof g_devs[i].name, "%s", demo_name[i]);
            g_devs[i].paired = (i == 0);
            g_devs[i].connected = (i == 0);
        }
        g_scan_running = 0;
        g_scan_ready = 1;
    }
#else
    if (g_scan_running) parse_scan();
#endif
    if (!g_scan_ready) return 0;
    int n = g_scan_count < max ? g_scan_count : max;
    for (int i = 0; i < n; i++) out[i] = g_devs[i];
    return n > 0 ? n : -1;      /* -1 = finished, nothing found */
}

int bt_scan_count(void) { return g_scan_count; }

void bt_pair(const char *addr)
{
    if (!addr || !addr[0]) return;
    char *q = shell_quote(addr);
    if (!q) return;
    char cmd[256];
    snprintf(cmd, sizeof cmd, "/bin/bt pair %s", q);
    run_bg(cmd);
    free(q);
}

void bt_connect(const char *addr)
{
    if (!addr || !addr[0]) return;
    char *q = shell_quote(addr);
    if (!q) return;
    char cmd[256];
    snprintf(cmd, sizeof cmd, "/bin/bt connect %s", q);
    run_bg(cmd);
    free(q);
}

void bt_disconnect(const char *addr)
{
    if (!addr || !addr[0]) return;
    char *q = shell_quote(addr);
    if (!q) return;
    char cmd[256];
    snprintf(cmd, sizeof cmd, "/bin/bt disconnect %s", q);
    run_bg(cmd);
    free(q);
}

int bt_audio_ready(void)
{
#ifdef HMH_HOST
    return 1;
#else
    return access("/bin/bluealsa", F_OK) == 0 || access("/usr/bin/bluealsa", F_OK) == 0;
#endif
}
