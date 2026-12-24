/* Exercise the Linux parsers in a private directory. Never start a shell. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
static int calls;
static int fake_system(const char *cmd)
{
    assert(strstr(cmd, "scan") && strstr(cmd, "@done"));
    calls++;
    return 0;
}
#define system fake_system
#define HMH_RADIO_DIR "."
#define HMH_NET_DIR "./net"
#ifdef TEST_BT
#include "../gui/bt.c"
#define start bt_scan_start
#define poll bt_scan_poll
#define state bt_state
typedef BtDev Result;
#define EXAMPLE "AA:BB:CC:DD:EE:FF Living room\n"
#else
#include "../gui/wifi.c"
#define start wifi_scan_start
#define poll wifi_scan_poll
#define state wifi_state
typedef WifiNet Result;
#define EXAMPLE "BSS 12:34:56:78:9a:bc(on wlan0)\n\tSSID: Coffee shop\n\tsignal: -52.00 dBm\n\tDS Parameter set: channel 6\n\tRSN:\n"
#endif

static void record(const char *name, const char *s)
{
    FILE *f = fopen(name, "w");
    assert(f && fputs(s, f) >= 0 && fclose(f) == 0);
}

int main(void)
{
    char dir[] = "./build/radio-XXXXXX";
    struct rlimit lim;
    assert(getrlimit(RLIMIT_NOFILE, &lim) == 0);
    if (lim.rlim_cur > 32) lim.rlim_cur = 32;
    assert(setrlimit(RLIMIT_NOFILE, &lim) == 0);
    assert(mkdtemp(dir) && chdir(dir) == 0);
    Result rows[4];
    record(STATE_FILE, "connected 192.0.2.1\n");
    for (int i = 0; i < 16384; i++) assert(state() == 3);
#ifndef TEST_BT
    assert(!strcmp(wifi_ip(), "192.0.2.1"));
    assert(!wifi_available() && mkdir("net", 0700) == 0);
    record("net/wl;invalid", "");
    assert(!wifi_available());
    record("net/wlan0", "");
    assert(!strcmp(wifi_iface(), "wlan0"));
#endif
    record(STATE_FILE, "connecting name\n");
    for (int i = 0; i < 4096; i++) assert(state() == 2);
    record(STATE_FILE, "failed name\n");
    for (int i = 0; i < 4096; i++) assert(state() == 4);
#ifndef TEST_BT
    assert(!wifi_ip()[0]);
#endif
    assert(unlink(STATE_FILE) == 0);
    start();
    start();
    assert(calls == 1);
    record(scan_path, EXAMPLE "@done-soon\n");
    for (int i = 0; i < 64; i++) assert(poll(rows, 4) == 0);
    record(scan_path, EXAMPLE "@done\n");
    assert(poll(rows, 4) == 1 && !g_scan_running && access(scan_path, F_OK) != 0);
#ifdef TEST_BT
    assert(!strcmp(rows[0].name, "Living room"));
#else
    assert(!strcmp(rows[0].ssid, "Coffee shop") && rows[0].signal == -52);
    assert(rows[0].channel == 6 && rows[0].secure == 1);
#endif
    start();
    assert(calls == 2);
    record(scan_path, "@done\n");
    assert(poll(rows, 4) == -1 && !g_scan_running);
#ifndef TEST_BT
    start();
    FILE *late = fopen(scan_path, "w");
    assert(late);
    wifi_scan_cancel();
    start();
    assert(fputs(EXAMPLE "@done\n", late) >= 0 && fclose(late) == 0);
    assert(poll(rows, 4) == 0);
    wifi_scan_cancel();
    assert(unlink("net/wlan0") == 0 && !wifi_available());
    assert(unlink("net/wl;invalid") == 0 && rmdir("net") == 0);
#endif
    assert(chdir("../..") == 0 && rmdir(dir) == 0);
#ifdef TEST_BT
    puts("PASS: Bluetooth state, repeated scans and empty list under a 32-fd limit");
#else
    puts("PASS: Wi-Fi discovery, state, cancellation and retry under a 32-fd limit");
#endif
    return 0;
}
