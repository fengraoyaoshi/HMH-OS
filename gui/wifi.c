/* ============================================================
 *  HMH OS - wifi.c : Wi-Fi helpers for the GUI
 *
 *  The heavy lifting lives in /bin/wifi (wpa_supplicant + iw).  Everything
 *  here is non-blocking: scans and connects are started in a background
 *  shell and their result file is polled from the GUI's tick handler.
 *
 *  With -DHMH_HOST the module returns a fake network list so the Settings
 *  page can be rendered in the host preview harness.
 * ============================================================ */
#include "wifi.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SCAN_FILE   "/tmp/wifi-scan.txt"
#define STATE_FILE  "/tmp/wifi-state"

static char g_iface[16] = "";
static int  g_iface_done;

static int  g_scan_running;
static int  g_scan_ready;
static int  g_scan_count;
static WifiNet g_nets[WIFI_MAX_NET];

static char g_state[128] = "idle";
static char g_ip[32] = "";

/* ---------------------------------------------------------------- */
/* helpers                                                          */
/* ---------------------------------------------------------------- */
static char *shell_quote(const char *s)
{
    /* wrap in single quotes; ' becomes '\'' */
    size_t n = strlen(s);
    char *out = malloc(n * 4 + 3);
    char *p = out;
    if (!out) return NULL;
    *p++ = '\'';
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\'') {
            memcpy(p, "'\\''", 4);
            p += 4;
        } else {
            *p++ = s[i];
        }
    }
    *p++ = '\'';
    *p = 0;
    return out;
}

static int file_has(const char *path)
{
    return access(path, R_OK) == 0;
}

/* ---------------------------------------------------------------- */
/* interface discovery + state                                      */
/* ---------------------------------------------------------------- */
#ifndef HMH_HOST
static void find_iface(void)
{
    if (g_iface_done) return;
    g_iface_done = 1;

    FILE *p = popen("ls /sys/class/net 2>/dev/null", "r");
    if (!p) return;
    char line[64];
    while (fgets(line, sizeof line, p)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = 0;
        if (!strncmp(line, "wlan", 4) || !strncmp(line, "wl", 2)) {
            snprintf(g_iface, sizeof g_iface, "%s", line);
            break;
        }
    }
    pclose(p);
}
#else
static void find_iface(void)
{
    if (g_iface_done) return;
    g_iface_done = 1;
    snprintf(g_iface, sizeof g_iface, "%s", "wlan0");
}
#endif

int wifi_available(void)
{
    find_iface();
    return g_iface[0] != 0;
}

const char *wifi_iface(void)
{
    find_iface();
    return g_iface;
}

const char *wifi_ip(void) { return g_ip; }

const char *wifi_state_text(void) { return g_state; }

/* 0 idle, 1 scanning, 2 connecting, 3 connected, 4 failed */
int wifi_state(void)
{
#ifndef HMH_HOST
    FILE *f = fopen(STATE_FILE, "r");
    if (f) {
        char buf[128] = "";
        if (fgets(buf, sizeof buf, f)) {
            char *nl = strpbrk(buf, "\r\n");
            if (nl) *nl = 0;
            snprintf(g_state, sizeof g_state, "%s", buf);
            if (!strncmp(buf, "connected ", 10)) {
                snprintf(g_ip, sizeof g_ip, "%s", buf + 10);
                if (!strcmp(g_ip, "no-ip")) g_ip[0] = 0;
                return 3;
            }
            if (!strncmp(buf, "connecting", 10)) return 2;
            if (!strncmp(buf, "failed", 6)) return 4;
        }
        fclose(f);
    }
    if (g_scan_running) return 1;
    return 0;
#else
    if (g_scan_running) return 1;
    if (!strncmp(g_state, "connected", 9)) return 3;
    if (!strncmp(g_state, "connecting", 10)) return 2;
    if (!strncmp(g_state, "failed", 6)) return 4;
    return 0;
#endif
}

/* ---------------------------------------------------------------- */
/* scanning                                                         */
/* ---------------------------------------------------------------- */
void wifi_scan_start(void)
{
    if (g_scan_running) return;

    if (!wifi_available()) {
        g_scan_ready = 1;
        g_scan_count = 0;
        return;
    }

    g_scan_ready = 0;
    g_scan_count = 0;
    g_scan_running = 1;

#ifndef HMH_HOST
    {
        char cmd[256];
        snprintf(cmd, sizeof cmd,
                 "(ifconfig %s up 2>/dev/null; "
                 "iw reg set $(cat /data/hmh/regdom 2>/dev/null || echo CN) >/dev/null 2>&1; "
                 "iw dev %s scan > %s 2>/dev/null; "
                 "echo @done >> %s) &", g_iface, g_iface, SCAN_FILE, SCAN_FILE);
        if (system(cmd) < 0) { g_scan_running = 0; g_scan_ready = 1; }
    }
#endif
}

static void parse_scan(void)
{
    FILE *f = fopen(SCAN_FILE, "r");
    if (!f) return;

    char line[256];
    int cur = -1;
    while (fgets(line, sizeof line, f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = 0;

        if (!strncmp(line, "@done", 5)) { g_scan_ready = 1; continue; }

        if (!strncmp(line, "BSS ", 4)) {
            cur = -1;
            if (g_scan_count < WIFI_MAX_NET) {
                cur = g_scan_count;
                memset(&g_nets[cur], 0, sizeof g_nets[cur]);
                g_nets[cur].signal = -100;
                g_scan_count++;
            }
            continue;
        }
        if (cur < 0) continue;

        if (!strncmp(line, "\tSSID:", 6)) {
            const char *s = line + 6;
            while (*s == ' ') s++;
            snprintf(g_nets[cur].ssid, sizeof g_nets[cur].ssid, "%s", s);
        } else if (!strncmp(line, "\tsignal:", 8)) {
            g_nets[cur].signal = atoi(line + 8);
        } else if (!strncmp(line, "\tDS Parameter set:", 18)) {
            const char *c = strstr(line, "channel");
            if (c) g_nets[cur].channel = atoi(c + 7);
        } else if (!strncmp(line, "\tRSN:", 5) || !strncmp(line, "\tWPA:", 5)) {
            g_nets[cur].secure = 1;
        }
    }
    fclose(f);

    /* drop entries without a name (hidden networks) */
    int out = 0;
    for (int i = 0; i < g_scan_count; i++) {
        if (!g_nets[i].ssid[0]) continue;
        if (out != i) g_nets[out] = g_nets[i];
        out++;
    }
    g_scan_count = out;
}

int wifi_scan_poll(WifiNet *out, int max)
{
#ifdef HMH_HOST
    if (g_scan_running) {
        static const char *demo[] = {
            "HMH-Office", "Home-5G", "ChinaNet-7fQ3", "TP-LINK_2.4G", "Starbucks WiFi"
        };
        static const int sig[] = { -42, -55, -63, -71, -80 };
        static const int chn[] = { 36, 44, 6, 11, 1 };
        static const int sec[] = { 1, 1, 1, 0, 0 };
        g_scan_count = 5;
        for (int i = 0; i < 5; i++) {
            snprintf(g_nets[i].ssid, sizeof g_nets[i].ssid, "%s", demo[i]);
            g_nets[i].signal = sig[i];
            g_nets[i].channel = chn[i];
            g_nets[i].secure = sec[i];
        }
        g_scan_running = 0;
        g_scan_ready = 1;
    }
#else
    if (g_scan_running && file_has(SCAN_FILE)) parse_scan();
#endif

    if (!g_scan_ready) return 0;

    int n = g_scan_count < max ? g_scan_count : max;
    for (int i = 0; i < n; i++) out[i] = g_nets[i];
    return n > 0 ? n : 0;
}

int wifi_scan_count(void) { return g_scan_count; }

/* ---------------------------------------------------------------- */
/* connect / disconnect                                             */
/* ---------------------------------------------------------------- */
void wifi_connect(const char *ssid, const char *psk)
{
    if (!ssid || !ssid[0]) return;

#ifdef HMH_HOST
    snprintf(g_state, sizeof g_state, "connecting %s", ssid);
#else
    char *qs = shell_quote(ssid);
    char *qp = shell_quote(psk ? psk : "");
    if (!qs || !qp) { free(qs); free(qp); return; }

    char cmd[512];
    snprintf(cmd, sizeof cmd,
             "(/bin/wifi connect %s %s > /tmp/wifi-connect.log 2>&1) &", qs, qp);
    system(cmd);

    free(qs);
    free(qp);
#endif
}

void wifi_disconnect(void)
{
#ifdef HMH_HOST
    snprintf(g_state, sizeof g_state, "%s", "idle");
    g_ip[0] = 0;
#else
    system("(/bin/wifi down > /dev/null 2>&1) &");
    snprintf(g_state, sizeof g_state, "%s", "idle");
    g_ip[0] = 0;
#endif
}
