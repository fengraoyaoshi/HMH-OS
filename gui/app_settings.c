/* ============================================================
 *  HMH OS - app_settings.c : the Settings app
 *
 *  Two column layout:
 *    left  - category list (System, Appearance, Display, Network, Wi-Fi,
 *            Storage, Pointer, About, Language)
 *    right - a card with the selected category's content
 *
 *  The Wi-Fi page scans through the wifi.c bridge and polls it from the
 *  tick callback, so it never blocks: the network list, the connection
 *  state and a password editor for WPA/WPA2 networks are all drawn here.
 *
 *  The Language page switches the UI language at runtime: every drawn
 *  string is translated by text() in gui.c, so a single set_lang() plus a
 *  redraw request turns the whole screen (this app included) into the
 *  other language.
 *
 *  All live values are read from the running system on the device.
 *  In the host preview build (-DHMH_HOST) the Linux only sources are
 *  swapped for readable placeholder values so the layout can still be
 *  inspected without a running HMH OS machine.
 * ============================================================ */

#include "gui.h"
#include "wifi.h"
#include "text_metrics.h"
#include <math.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef HMH_HOST
#include <arpa/inet.h>
#include <dirent.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif

/* ---------------------------------------------------------------- */
/* constants and tables                                              */
/* ---------------------------------------------------------------- */
#define CAT_COUNT     9
#define MOUNT_SHOW    3

#define PAD_X         20          /* outer window padding              */
#define HEADER_H      78          /* title / subtitle strip            */
#define SIDE_W        250         /* category column                   */
#define SIDE_GAP      14          /* gap between sidebar and quick box */
#define ROW_H         42          /* preferred category row height     */
#define ROW_H_MIN     26          /* smallest category row height      */
#define ROW_H_TIGHT   22          /* row height when the quick card is gone */
#define ROW_GAP       6
#define ROW_TOP       44          /* first row offset inside sidebar   */
#define SIDE_BOTTOM   12
#define QUICK_MIN_H   170         /* room the quick info card wants    */
#define CONTENT_TOP   104         /* first content line inside card    */
#define LINE_H        34          /* info row pitch                    */
#define LANG_CARD_H   104         /* language choice card height       */

/* Wi-Fi page metrics */
#define WIFI_PASS_MAX 63          /* longest PSK we accept             */
#define WIFI_ROW_H    30          /* network row pitch (normal size)   */

enum { CAT_SYSTEM = 0, CAT_APPEARANCE, CAT_DISPLAY, CAT_NETWORK, CAT_WIFI,
       CAT_STORAGE, CAT_POINTER, CAT_ABOUT, CAT_LANGUAGE };

static const char *CAT_NAMES[CAT_COUNT] = {
    "System", "Appearance", "Display", "Network", "Wi-Fi", "Storage", "Pointer", "About",
    "Language"
};

static const char *CAT_SUBS[CAT_COUNT] = {
    "Device identity, kernel and runtime information.",
    "Overall look: theme mode and accent colour.",
    "Desktop scale and frame limit.",
    "Interfaces, addressing and name resolution.",
    "Wireless adapter, scan results and connection state.",
    "Mounted filesystems, /data capacity and memory.",
    "Adjust mouse speed, cursor size and wheel direction.",
    "Version, credits and maintenance.",
    "Interface language for every window and app."
};

#define ACCENTS desktop_accents
static const int speeds[]={50,75,100,150,200};
static const int quick_pages[]={CAT_DISPLAY,CAT_STORAGE,CAT_NETWORK};

static const char *ACCENT_NAMES[ACCENT_COUNT] = {
    "Cyan", "Blue", "Violet", "Pink", "Amber", "Green"
};

static const char *WEEKDAYS[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

/* redraw rate choices of the display page */
static const int HZ_CHOICES[3] = { 60, 90, 120 };
static const char *HZ_LABELS[3] = { "60 FPS", "90 FPS", "120 FPS" };

/* pending press targets (button press feedback) */
enum { PRESS_NONE = 0, PRESS_INPUT, PRESS_QUICK, PRESS_DARK, PRESS_LIGHT, PRESS_REBOOT, PRESS_SWATCH,
       PRESS_LANG_EN, PRESS_LANG_ZH, PRESS_DISP_PRESET, PRESS_DISP_HZ,
       PRESS_WIFI_SCAN, PRESS_WIFI_DISC, PRESS_WIFI_CONNECT, PRESS_WIFI_SHOW };

/* ---------------------------------------------------------------- */
/* state                                                             */
/* ---------------------------------------------------------------- */
typedef struct Info {
    char host[64];

    char kernel[128];
    char arch[96];
    char build[256];
    int  procs;
    int  uptime;
    char date[48];
    char clock[40];

    char ifname[32];
    int  link_up;
    char mac[32];
    char ip[64];
    char mask[64];
    char gw[64];
    char dns1[64];
    char dns2[64];

    int  nmounts;
    int  nshow;
    char mount_mnt[MOUNT_SHOW][48];
    char mount_type[MOUNT_SHOW][24];

    unsigned long data_total_mb;
    unsigned long data_free_mb;

    unsigned long mem_total_mb;
    unsigned long mem_free_mb;
} Info;

/* link state as the Wi-Fi page wants to show it */
enum { WIFI_LINK_IDLE = 0, WIFI_LINK_CONNECTING, WIFI_LINK_CONNECTED,
       WIFI_LINK_FAILED };

typedef struct Settings {
    int cat;
    unsigned transition;
    float row_from, row_velocity;
    int sliding;
    unsigned picked;
    int pulsing, pulse_id;
    int light;
    int accent_idx;
    int mx, my;             /* last known mouse position, client coords */
    int down;
    int press_id;
    int press_arg;
    int persistent;
    unsigned last_sample,confirm_time;
    int confirm_reboot;
    int reboot_note;        /* reboot was requested; show feedback      */
    Info info;

    /* wi-fi page */
    WifiNet  nets[WIFI_MAX_NET];
    int      nnet;
    int      wifi_sel;           /* selected network row, -1 = none    */
    int      wifi_top;           /* first visible network row          */
    int      wifi_scanned;       /* a scan finished at least once      */
    int      scan_pending;       /* scan started, result not polled yet */
    unsigned scan_started;       /* now_ms when that scan was started  */
    int      link_state;         /* WIFI_LINK_*                        */
    char     link_ssid[34];      /* SSID of the current link / attempt */
    char     link_ip[32];        /* IPv4 address once connected        */
    unsigned link_since;         /* now_ms when the attempt started    */
    int      wifi_off;           /* Disconnect was pressed this session */
    char     last_ssid[34];      /* "last network" line                */
    char     pass[WIFI_PASS_MAX + 1];
    int      pass_len;
    int      pass_focus;
    int      pass_show;
    unsigned now_ms;             /* last tick, drives spinner / caret  */
} Settings;

/* geometry for one frame, shared by draw and hit testing */
typedef struct Ui {
    int w, h;

    int body_y, body_h;

    int side_x, side_y, side_w, side_h;
    int row_x, row_y, row_w;
    int row_h, row_gap;             /* sidebar row metrics (responsive) */

    int quick_y, quick_h;

    int card_x, card_y, card_w, card_h;
    int content_x, content_y, content_w;

    Button pointer[8],quick[3];
    int banner_h;
    Button dark_btn;
    Button light_btn;
    Button reboot_btn;

    int lang_x[2], lang_y, lang_w, lang_h;   /* language choice cards */

    int swatch_x0, swatch_y, swatch_step, swatch_r;

    /* display page: every piece is derived from the client size, because
       changing the render resolution resizes this window at runtime */
    int disp_compact;
    int disp_big_tiles;
    int disp_res_y;                          /* "RESOLUTION" header      */
    int disp_tile_x[DISP_PRESETS];
    int disp_tile_y, disp_tile_w, disp_tile_h;
    int disp_hz_label;                       /* room for the row label   */
    int disp_hz_y, disp_hz_h;                /* refresh rate button row  */
    int disp_hz_x[3], disp_hz_w;
    int disp_status_y;                       /* "DISPLAY STATUS" header  */
    int disp_card_y, disp_card_h;            /* live status card         */

    /* wi-fi page: status card, scan result list, password / connect row */
    int wifi_compact;
    int wifi_status_y, wifi_status_h;
    int wifi_section_y;                      /* "NETWORKS" header        */
    int wifi_list_x, wifi_list_y, wifi_list_w, wifi_list_h;
    int wifi_row_h, wifi_rows_vis;
    int wifi_ctrl_y, wifi_ctrl_h;            /* password / connect strip */
    int wifi_field_x, wifi_field_y, wifi_field_w, wifi_field_h;
    Button wifi_scan_btn, wifi_disc_btn, wifi_show_btn, wifi_conn_btn;
} Ui;

/* forward declaration: layout needs the button helper */
static void set_button(Button *b, int x, int y, int w, int h, const char *label);

/* forward declaration: frame pieces ask whether the selected network needs
   a password (defined with the wi-fi actions below) */
static int wifi_secure_selected(const Settings *s);

/* ---------------------------------------------------------------- */
/* small formatting helpers                                          */
/* ---------------------------------------------------------------- */
static void fmt_uptime(char *buf, size_t n, int seconds)
{
    int d, h, m, s;
    if (seconds < 0) seconds = 0;
    d = seconds / 86400;
    h = (seconds % 86400) / 3600;
    m = (seconds % 3600) / 60;
    s = seconds % 60;
    snprintf(buf, n, "%dd %02d:%02d:%02d", d, h, m, s);
}

static void fmt_size(char *buf, size_t n, unsigned long mb)
{
    if (mb >= 1024)
        snprintf(buf, n, "%lu.%lu GiB", mb / 1024ul, (mb % 1024ul) * 10ul / 1024ul);
    else
        snprintf(buf, n, "%lu MiB", mb);
}

static int used_percent(unsigned long total, unsigned long free_mb)
{
    if (total == 0) return 0;
    if (free_mb > total) free_mb = total;
    return (int)(((total - free_mb) * 100ul) / total);
}

static unsigned int swatch_ink(unsigned int col)
{
    unsigned int r = (col >> 16) & 0xffu;
    unsigned int g = (col >> 8) & 0xffu;
    unsigned int b = col & 0xffu;
    return (r + g + b) > 300u ? C_BLACK : C_WHITE;
}

/* ---------------------------------------------------------------- */
/* data collection                                                   */
/* ---------------------------------------------------------------- */
#ifndef HMH_HOST

static void collect_kernel(Info *n)
{
    struct utsname u;
    FILE *f;

    if (uname(&u) == 0) {
        snprintf(n->kernel, sizeof n->kernel, "%s", u.release);
        snprintf(n->arch, sizeof n->arch, "%s", u.machine);
    } else {
        snprintf(n->kernel, sizeof n->kernel, "%s", "unknown");
        snprintf(n->arch, sizeof n->arch, "%s", "unknown");
    }

    f = fopen("/proc/version", "r");
    if (f) {
        if (fgets(n->build, (int)sizeof n->build, f)) {
            size_t len = strlen(n->build);
            while (len > 0 && (n->build[len - 1] == '\n' || n->build[len - 1] == '\r'))
                n->build[--len] = 0;
        }
        fclose(f);
    }
    if (!n->build[0])
        snprintf(n->build, sizeof n->build, "%s", "unavailable");
}

static int count_processes(void)
{
    DIR *d = opendir("/proc");
    struct dirent *de;
    int n = 0;

    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        const char *p = de->d_name;
        if (p[0] >= '0' && p[0] <= '9') n++;
    }
    closedir(d);
    return n;
}

static void pick_ifname(char *out, size_t n)
{
    /* A disconnected adapter can appear before the one carrying traffic. */
    FILE *routes=fopen("/proc/net/route","r");
    if(routes) {
        char line[512],dev[32];
        unsigned long best=~0UL;
        while(fgets(line,sizeof line,routes)) {
            unsigned long dst,flags,metric;
            if(sscanf(line,"%31s %lx %*s %lx %*s %*s %lu",dev,&dst,&flags,&metric)==4 &&
               !dst && (flags&1) && metric<best) {
                best=metric;
                snprintf(out,n,"%.31s",dev);
            }
        }
        fclose(routes);
        if(best!=~0UL) return;
    }
    DIR *d = opendir("/sys/class/net");
    struct dirent *de;
    int found = 0;

    if (d) {
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            if (strcmp(de->d_name, "lo") == 0) continue;
            snprintf(out, n, "%.31s", de->d_name);
            found = 1;
            break;
        }
        closedir(d);
    }
    if (!found) snprintf(out, n, "%s", "eth0");
}

/* read an IPv4 address / netmask of one interface through an ioctl */
static int if_ipv4(const char *name, int request, char *out, size_t n)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct ifreq ifr;
    int ok = 0;

    if (fd < 0) return 0;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%.15s", name);
    if (ioctl(fd, request, &ifr) == 0) {
        struct sockaddr_in *sin = (struct sockaddr_in *)(void *)&ifr.ifr_addr;
        const char *p = inet_ntoa(sin->sin_addr);
        if (p) {
            snprintf(out, n, "%.63s", p);
            ok = 1;
        }
    }
    close(fd);
    return ok;
}

static void if_mac(const char *name, char *out, size_t n)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct ifreq ifr;

    snprintf(out, n, "%s", "-");
    if (fd < 0) return;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%.15s", name);
    if (ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
        const unsigned char *m = (const unsigned char *)ifr.ifr_hwaddr.sa_data;
        snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x",
                 (unsigned)m[0], (unsigned)m[1], (unsigned)m[2],
                 (unsigned)m[3], (unsigned)m[4], (unsigned)m[5]);
    }
    close(fd);
}

static int if_is_up(const char *name)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    struct ifreq ifr;
    int up = 0;

    if (fd < 0) return 0;
    memset(&ifr, 0, sizeof ifr);
    snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%.15s", name);
    if (ioctl(fd, SIOCGIFFLAGS, &ifr) == 0) {
        int flags = (int)ifr.ifr_flags;
        up = (flags & IFF_UP) && (flags & IFF_RUNNING);
    }
    close(fd);
    return up;
}

static void route_gateway(const char *name,char *out, size_t n)
{
    FILE *f = fopen("/proc/net/route", "r");
    char line[256];

    snprintf(out, n, "%s", "-");
    if (!f) return;
    if (!fgets(line, sizeof line, f)) { fclose(f); return; }   /* header */
    while (fgets(line, sizeof line, f) != NULL) {
        char iface[32];
        unsigned long dest = 1, gw = 0;
        if (sscanf(line, "%31s %lx %lx", iface, &dest, &gw) == 3 && dest == 0 && !strcmp(name,iface)) {
            struct in_addr a;
            a.s_addr = (unsigned int)gw;
            snprintf(out, n, "%.63s", inet_ntoa(a));
            break;
        }
    }
    fclose(f);
}

static void read_dns(char *d1, size_t n1, char *d2, size_t n2)
{
    FILE *f;
    char line[256];
    int found = 0;

    snprintf(d1, n1, "%s", "-");
    snprintf(d2, n2, "%s", "-");
    f = fopen("/etc/resolv.conf", "r");
    if (!f) return;
    while (fgets(line, sizeof line, f) != NULL) {
        char *p = line;
        char addr[64];
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "nameserver", 10) != 0) continue;
        p += 10;
        while (*p == ' ' || *p == '\t') p++;
        if (sscanf(p, "%63s", addr) != 1) continue;
        if (found == 0) snprintf(d1, n1, "%.63s", addr);
        else if (found == 1) snprintf(d2, n2, "%.63s", addr);
        found++;
        if (found >= 2) break;
    }
    fclose(f);
}

static void collect_network(Info *n)
{
    char name[32] = "eth0";

    pick_ifname(name, sizeof name);
    snprintf(n->ifname, sizeof n->ifname, "%.31s", name);
    n->link_up = if_is_up(name);
    if (!if_ipv4(name, SIOCGIFADDR, n->ip, sizeof n->ip))
        snprintf(n->ip, sizeof n->ip, "%s", "-");
    if (!if_ipv4(name, SIOCGIFNETMASK, n->mask, sizeof n->mask))
        snprintf(n->mask, sizeof n->mask, "%s", "-");
    if_mac(name, n->mac, sizeof n->mac);
    route_gateway(name,n->gw, sizeof n->gw);
    read_dns(n->dns1, sizeof n->dns1, n->dns2, sizeof n->dns2);
}

static int is_pseudo_fs(const char *type)
{
    static const char *pseudo[] = {
        "proc", "sysfs", "devtmpfs", "devpts", "tmpfs", "ramfs",
        "cgroup", "cgroup2", "securityfs", "debugfs", "tracefs",
        "pstore", "bpf", "configfs", "fusectl", "mqueue", NULL
    };
    int i;
    for (i = 0; pseudo[i]; i++)
        if (strcmp(type, pseudo[i]) == 0) return 1;
    return 0;
}

static void collect_storage(Info *n)
{
    FILE *f = fopen("/proc/mounts", "r");

    if (f) {
        char line[512];
        int count = 0;
        while (fgets(line, sizeof line, f) != NULL) {
            char dev[64], mnt[64], type[32];
            if (sscanf(line, "%63s %63s %31s", dev, mnt, type) != 3) continue;
            count++;
            if (n->nshow < MOUNT_SHOW && mnt[0] == '/' && !is_pseudo_fs(type)) {
                snprintf(n->mount_mnt[n->nshow], sizeof n->mount_mnt[0], "%.47s", mnt);
                snprintf(n->mount_type[n->nshow], sizeof n->mount_type[0], "%.23s", type);
                n->nshow++;
            }
        }
        fclose(f);
        n->nmounts = count;
    }

    {
        struct statvfs vfs;
        if (statvfs(access("/run/hmh-volume",F_OK)==0?"/data":"/data/Downloads", &vfs) == 0 && vfs.f_blocks > 0 && vfs.f_frsize > 0) {
            unsigned long long total = (unsigned long long)vfs.f_blocks *
                                       (unsigned long long)vfs.f_frsize;
            unsigned long long avail = (unsigned long long)vfs.f_bavail *
                                       (unsigned long long)vfs.f_frsize;
            n->data_total_mb = (unsigned long)(total / 1048576ull);
            n->data_free_mb = (unsigned long)(avail / 1048576ull);
        }
    }

    {
        FILE *m = fopen("/proc/meminfo", "r");
        if (m) {
            char line[256];
            unsigned long total = 0, available = 0;
            while (fgets(line, sizeof line, m) != NULL) {
                unsigned long kb = 0;
                if (sscanf(line, "MemTotal: %lu", &kb) == 1) total = kb;
                else if (sscanf(line, "MemAvailable: %lu", &kb) == 1) available = kb;
            }
            fclose(m);
            if (total > 0) {
                n->mem_total_mb = total / 1024ul;
                n->mem_free_mb = available / 1024ul;
            }
        }
    }
}

#else /* HMH_HOST: readable placeholder values for the preview */

static void collect_host(Info *n)
{
    n->procs = 0;   /* shown as n/a */
    snprintf(n->kernel, sizeof n->kernel, "%s", "6.12.0-hmh (preview)");
    snprintf(n->arch, sizeof n->arch, "%s", "x86_64 (preview)");
    snprintf(n->build, sizeof n->build, "%s",
             "host preview build - /proc/version is not read on the host");

    snprintf(n->ifname, sizeof n->ifname, "%s", "eth0");
    n->link_up = 1;
    snprintf(n->mac, sizeof n->mac, "%s", "52:54:00:12:34:56");
    snprintf(n->ip, sizeof n->ip, "%s", "10.0.2.15");
    snprintf(n->mask, sizeof n->mask, "%s", "255.255.255.0");
    snprintf(n->gw, sizeof n->gw, "%s", "10.0.2.2");
    snprintf(n->dns1, sizeof n->dns1, "%s", "10.0.2.3");
    snprintf(n->dns2, sizeof n->dns2, "%s", "1.1.1.1");

    n->nmounts = 12;
    n->nshow = MOUNT_SHOW;
    snprintf(n->mount_mnt[0], sizeof n->mount_mnt[0], "%s", "/");
    snprintf(n->mount_type[0], sizeof n->mount_type[0], "%s", "ext4");
    snprintf(n->mount_mnt[1], sizeof n->mount_mnt[1], "%s", "/data");
    snprintf(n->mount_type[1], sizeof n->mount_type[1], "%s", "ext4");
    snprintf(n->mount_mnt[2], sizeof n->mount_mnt[2], "%s", "/boot");
    snprintf(n->mount_type[2], sizeof n->mount_type[2], "%s", "vfat");

    n->data_total_mb = 16384;
    n->data_free_mb = 10342;
    n->mem_total_mb = 2048;
    n->mem_free_mb = 1331;
}

#endif

static void collect_runtime(Info *n)
{
    int year = 2026, mon = 1, day = 1, hour = 0, min = 0, sec = 0, wday = 0;

    n->uptime = sys_uptime_seconds();
    if (n->uptime < 0) n->uptime = 0;

    sys_now(&year, &mon, &day, &hour, &min, &sec, &wday);
    if (wday < 0) wday = 0;
    snprintf(n->date, sizeof n->date, "%04d-%02d-%02d %s",
             year, mon, day, WEEKDAYS[wday % 7]);
    snprintf(n->clock, sizeof n->clock, "%02d:%02d:%02d", hour, min, sec);
}

static void collect(App *a)
{
    Settings *s = (Settings *)a->state;
    Info *n = &s->info;
    const char *host = sys_hostname();

    memset(n, 0, sizeof *n);
    if (!host || !*host) host = "hmh-os";
    snprintf(n->host, sizeof n->host, "%.63s", host);

#ifdef HMH_HOST
    collect_host(n);
#else
    if(s->cat==CAT_SYSTEM || s->cat==CAT_ABOUT) collect_kernel(n);
    if(s->cat==CAT_SYSTEM) n->procs=count_processes();
    if(s->cat==CAT_SYSTEM || s->cat==CAT_NETWORK) collect_network(n);
    if(s->cat==CAT_SYSTEM || s->cat==CAT_STORAGE) collect_storage(n);
#endif

    if(s->cat==CAT_SYSTEM) collect_runtime(n);
    s->last_sample=wm_frame_ms();
}

/* ---------------------------------------------------------------- */
/* layout                                                            */
/* ---------------------------------------------------------------- */
static void set_button(Button *b, int x, int y, int w, int h, const char *label)
{
    b->x = x;
    b->y = y;
    b->w = w;
    b->h = h;
    b->label = label;
    b->hot = 0;
    b->pressed = 0;
    b->primary = 0;
    b->enabled = 1;
}

/* Keep Auto and 1:1 even if they coincide on this panel. A requested
 * height at or above the physical mode would just duplicate Native. */
static int available_preset(int i)
{
    return i>=DISP_NATIVE || disp_preset_h(i)<disp_preset_h(DISP_NATIVE);
}
static int next_preset(int delta)
{
    int m=disp_mode();
    do m=(m+delta)%DISP_PRESETS; while(!available_preset(m));
    return m;
}
static void layout(Ui *u, const Settings *s)
{
    int w = wm_client_width();
    int h = wm_client_height();
    int bw;
    memset(u,0,sizeof *u);
    u->w=w; u->h=h;
    int pad=h<410?12:22;
    int side=w<660?154:w<850?184:w<1100?210:248;
    if(w-side<314) side=w>440?w-314:110;
    u->side_w=side; u->side_h=h;
    u->row_x=side<180?7:13;
    u->row_y=h<400?48:h<530?68:92;
    u->row_w=side-2*u->row_x;
    u->row_gap=h<400?3:6;
    u->row_h=(h-u->row_y-pad-(CAT_COUNT-1)*u->row_gap)/CAT_COUNT;
    if(u->row_h>49) u->row_h=49;
    if(u->row_h<18) u->row_h=18;
    u->quick_y=u->row_y+CAT_COUNT*(u->row_h+u->row_gap)+18;
    u->quick_h=h-u->quick_y-pad;
    int inset=w<760?14:w<1000?24:36;
    int width=w-side-2*inset;
    if(width>1056) width=1056;
    u->card_x=u->content_x=side+(w-side-width)/2;
    u->card_y=pad;
    u->body_h=u->card_h=h-pad*2;
    u->body_y=pad;
    u->card_w=u->content_w=width;
    u->content_y=pad+(h<400?42:h<520?64:84);
    int avail=h-u->content_y-pad;
    int gap=w<760?10:18;
    /* The same rectangles drive drawing, hover and release hit tests. */
    int compact=avail<340,ph=compact?32:avail<480?44:56;
    int pg=width<520?6:12;
    int py=u->content_y+(compact?24:38);
    int px=u->content_x,pw=(width-pg*4)/5;
    for(int j=0;j<5;j++) set_button(&u->pointer[j],px+j*(pw+pg),py,pw,ph,"");
    py+=ph+(compact?10:22);
    for(int j=5;j<7;j++) {
        set_button(&u->pointer[j],px,py,width,ph,"");
        py+=ph+(compact?5:10);
    }
    set_button(&u->pointer[7],px+width-96,u->content_y,96,compact?21:30,"Reset");
    u->banner_h=avail<300?52:avail<450?78:avail<580?120:156;
    int tile=(width-2*pg)/3;
    for(int j=0;j<3;j++) set_button(&u->quick[j],px+j*(tile+pg),
        u->content_y+u->banner_h+pg,tile,avail<300?52:avail<460?74:104,"");
    bw=(width-gap)/2;
    u->lang_w=bw; u->lang_h=avail<280?96:148;
    u->lang_x[0]=u->content_x; u->lang_x[1]=u->content_x+bw+gap;
    u->lang_y=u->content_y+22;
    int sample=avail<260?avail-119:avail<380?125:184;
    if(sample<56) sample=56;
    set_button(&u->dark_btn,u->content_x,u->content_y+23,bw,sample,"Dark");
    set_button(&u->light_btn,u->content_x+bw+gap,u->content_y+23,bw,sample,"Light");
    set_button(&u->reboot_btn,u->content_x,h-pad-40,146,38,"Reboot");
    u->swatch_step=width/6;
    if(u->swatch_step>90) u->swatch_step=90;
    u->swatch_x0=u->content_x+u->swatch_step/2;
    u->swatch_r=avail<260?14:20;
    if(u->swatch_r>u->swatch_step/2-8) u->swatch_r=u->swatch_step/2-8;
    u->swatch_y=u->dark_btn.y+sample+(avail<260?61:88);

    /* display page: visible preset tiles, a refresh rate row and the live
       status card, sized from the space the card actually has so the
       page survives a re-render at any panel size */
    {
        int i, label_w, group_w;
        int hdr=avail<260?21:28;
        int tile_gap=width<520?6:10;
        int tile_h=avail<260?64:avail<390?93:128;
        int row_h=avail<260?32:42;
        int gap=avail<260?14:26;
        u->disp_compact=avail<330;
        u->disp_res_y=u->content_y;
        u->disp_tile_y=u->content_y+hdr;
        u->disp_tile_h=tile_h;
        int shown=0;
        for(i=0;i<DISP_PRESETS;i++) shown+=available_preset(i);
        u->disp_tile_w=(u->content_w-(shown-1)*tile_gap)/shown;
        u->disp_big_tiles=!u->disp_compact && u->disp_tile_w>=112 && tile_h>=88;
        int next_x=u->content_x;
        for(i=0;i<DISP_PRESETS;i++) {
            u->disp_tile_x[i]=-1;
            if(!available_preset(i)) continue;
            u->disp_tile_x[i]=next_x;
            next_x+=u->disp_tile_w+tile_gap;
        }

        /* "FRAME LIMIT" on the left, three toggles on the right */
        label_w = text_w("FRAME LIMIT", 1) + 18;
        u->disp_hz_label = u->content_w >= 420;
        bw = (u->content_w - (u->disp_hz_label ? label_w : 0) - 20) / 3;
        if (bw < 56) bw = 56;
        if (bw > 150) bw = 150;
        group_w = 3 * bw + 20;
        u->disp_hz_w = bw;
        u->disp_hz_x[0] = u->content_x + u->content_w - group_w;
        u->disp_hz_x[1] = u->disp_hz_x[0] + bw + 10;
        u->disp_hz_x[2] = u->disp_hz_x[0] + 2 * (bw + 10);

        u->disp_hz_y = u->disp_tile_y + tile_h + gap;
        u->disp_hz_h = row_h;
        u->disp_status_y = u->disp_hz_y + row_h + gap;
        u->disp_card_y = u->disp_status_y + hdr;
        u->disp_card_h = u->card_y + u->card_h - 46 - u->disp_card_y;
    }

    /* wi-fi page: a status card, the network list and a password / connect
       row, all sized from the room the card has at this render size */
    {
        int avail = u->card_y + u->card_h - 46 - u->content_y;
        int compact, status_h, gap, sec_h, ctrl_h, list_bottom, bh, rx;
        int sel = s ? s->wifi_sel : -1;
        int secure = s && sel >= 0 && sel < s->nnet && s->nets[sel].secure;
        int scan_w, disc_w, conn_w, show_w;

        if (avail < 120) avail = 120;
        u->wifi_compact = compact = avail < 300;
        status_h = compact ? 56 : 76;
        gap = compact ? 6 : 10;
        sec_h = compact ? 18 : 24;
        if (secure) ctrl_h = compact ? 42 : 56;
        else if (s && sel >= 0 && sel < s->nnet) ctrl_h = compact ? 32 : 40;
        else ctrl_h = 0;

        u->wifi_status_y = u->content_y;
        u->wifi_status_h = status_h;
        u->wifi_section_y = u->wifi_status_y + status_h + gap;
        u->wifi_list_x = u->content_x;
        u->wifi_list_w = u->content_w;
        u->wifi_list_y = u->wifi_section_y + sec_h;
        list_bottom = u->card_y + u->card_h - 46;
        if (u->wifi_list_y > list_bottom - 40)
            u->wifi_list_y = list_bottom - 40;
        if (u->wifi_list_y < u->content_y + 20)
            u->wifi_list_y = u->content_y + 20;
        u->wifi_list_h = list_bottom - u->wifi_list_y -
                         (ctrl_h ? ctrl_h + gap : 0);
        if (u->wifi_list_h < 26) {
            /* too short for a control row: give the list all the room */
            ctrl_h = 0;
            u->wifi_list_h = list_bottom - u->wifi_list_y;
            if (u->wifi_list_h < 20) u->wifi_list_h = 20;
        }
        u->wifi_row_h = compact ? 26 : WIFI_ROW_H;
        u->wifi_rows_vis = u->wifi_list_h / u->wifi_row_h;
        if (u->wifi_rows_vis < 1) u->wifi_rows_vis = 1;
        u->wifi_ctrl_y = list_bottom - ctrl_h;
        u->wifi_ctrl_h = ctrl_h;

        /* status card buttons: Scan, then Disconnect at the right edge */
        bh = compact ? 28 : 32;
        scan_w = text_w("Scan", 1) + 28;
        disc_w = text_w("Disconnect", 1) + 28;
        if (scan_w < 76) scan_w = 76;
        if (disc_w < 96) disc_w = 96;
        rx = u->content_x + u->content_w;
        set_button(&u->wifi_disc_btn, rx - disc_w,
                   u->wifi_status_y + (status_h - bh) / 2, disc_w, bh,
                   "Disconnect");
        set_button(&u->wifi_scan_btn, rx - disc_w - 10 - scan_w,
                   u->wifi_status_y + (status_h - bh) / 2, scan_w, bh,
                   "Scan");

        /* password field and its two buttons (or just Connect when open) */
        bh = compact ? 28 : 34;
        conn_w = text_w("Connect", 1) + 30;
        show_w = text_w("Show", 1) + 24;
        if (conn_w < 84) conn_w = 84;
        if (show_w < 56) show_w = 56;
        set_button(&u->wifi_conn_btn, u->content_x + u->content_w - conn_w,
                   u->wifi_ctrl_y + (ctrl_h - bh) / 2, conn_w, bh,
                   "Connect");
        set_button(&u->wifi_show_btn, u->wifi_conn_btn.x - 8 - show_w,
                   u->wifi_conn_btn.y, show_w, bh, "Show");
        u->wifi_field_x = u->content_x;
        u->wifi_field_y = u->wifi_conn_btn.y;
        u->wifi_field_w = u->wifi_show_btn.x - 8 - u->content_x;
        if (u->wifi_field_w < 100) u->wifi_field_w = 100;
        u->wifi_field_h = bh;
    }
}

/* ---------------------------------------------------------------- */
/* clip / drawing helpers                                            */
/* ---------------------------------------------------------------- */
typedef struct Clip {
    int x0, y0, x1, y1;
} Clip;

static Clip clip_save(Canvas *c, int x, int y, int w, int h)
{
    Clip s;
    s.x0 = c->cx0;
    s.y0 = c->cy0;
    s.x1 = c->cx1;
    s.y1 = c->cy1;
    canvas_clip(c, x + c->ox, y + c->oy, w, h);
    return s;
}

static void clip_restore(Canvas *c, Clip s)
{
    c->cx0 = s.x0;
    c->cy0 = s.y0;
    c->cx1 = s.x1;
    c->cy1 = s.y1;
}

static void ui_section(Canvas *c, int x, int y, int w, const char *label)
{
    text(c, x, y, label, theme.text_dim, 1);
    hline(c, x, y + 18, w, theme.border);
}

static int row_hit(const Ui *u, int x, int y)
{
    int rel, idx, offset;
    int pitch = u->row_h + u->row_gap;
    if (x < u->row_x || x >= u->row_x + u->row_w) return -1;
    if (y < u->row_y || y >= u->side_y + u->side_h) return -1;
    rel = y - u->row_y;
    idx = rel / pitch;
    if (idx < 0 || idx >= CAT_COUNT) return -1;
    offset = rel - idx * pitch;
    if (offset >= u->row_h) return -1;
    return idx;
}

/* the two language cards: 0 = English, 1 = Chinese, -1 = none */
static int lang_hit(const Ui *u, int x, int y)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (x >= u->lang_x[i] && x < u->lang_x[i] + u->lang_w &&
            y >= u->lang_y && y < u->lang_y + u->lang_h)
            return i;
    }
    return -1;
}

static int swatch_hit(const Ui *u, int x, int y)
{
    int i;
    int reach = u->swatch_r + 6;
    for (i = 0; i < ACCENT_COUNT; i++) {
        int cx = u->swatch_x0 + i * u->swatch_step;
        int dx = x - cx;
        int dy = y - u->swatch_y;
        if (dx * dx + dy * dy <= reach * reach) return i;
    }
    return -1;
}

/* the visible resolution tiles: 0 .. DISP_PRESETS-1, or -1 */
static int disp_tile_hit(const Ui *u, int x, int y)
{
    int i;
    int bottom = u->card_y + u->card_h - 46;
    if (y < u->disp_tile_y || y >= u->disp_tile_y + u->disp_tile_h ||
        y >= bottom)
        return -1;
    for (i = 0; i < DISP_PRESETS; i++) {
        if (u->disp_tile_x[i]>=0 && x >= u->disp_tile_x[i] && x < u->disp_tile_x[i] + u->disp_tile_w)
            return i;
    }
    return -1;
}

/* the three refresh rate buttons: 0 .. 2, or -1 */
static int disp_hz_hit(const Ui *u, int x, int y)
{
    int i;
    int bottom = u->card_y + u->card_h - 46;
    if (y < u->disp_hz_y || y >= u->disp_hz_y + u->disp_hz_h || y >= bottom)
        return -1;
    for (i = 0; i < 3; i++) {
        if (x >= u->disp_hz_x[i] && x < u->disp_hz_x[i] + u->disp_hz_w)
            return i;
    }
    return -1;
}

/* one of the scanned network rows: index into s->nets, or -1 */
static int wifi_row_hit(const Ui *u, const Settings *s, int x, int y)
{
    int idx;
    if (!s || s->nnet <= 0) return -1;
    if (x < u->wifi_list_x || x >= u->wifi_list_x + u->wifi_list_w)
        return -1;
    if (y < u->wifi_list_y || y >= u->wifi_list_y + u->wifi_list_h)
        return -1;
    idx = s->wifi_top + (y - u->wifi_list_y) / u->wifi_row_h;
    if (idx < 0 || idx >= s->nnet) return -1;
    return idx;
}

static int button_index(const Button *items,int count,int x,int y)
{
    for(int i=0;i<count;i++) if(ui_button_hit(items+i,x,y)) return i;
    return -1;
}

static int release_hit(const Ui *u, const Settings *s, int x, int y, int id,
                       int arg)
{
    switch (id) {
    case PRESS_INPUT: return button_index(u->pointer,8,x,y)==arg;
    case PRESS_QUICK: return button_index(u->quick,3,x,y)==arg;
    case PRESS_DARK:   return ui_button_hit(&u->dark_btn, x, y);
    case PRESS_LIGHT:  return ui_button_hit(&u->light_btn, x, y);
    case PRESS_REBOOT: return ui_button_hit(&u->reboot_btn, x, y);
    case PRESS_SWATCH: return swatch_hit(u, x, y) == arg;
    case PRESS_LANG_EN: return lang_hit(u, x, y) == 0;
    case PRESS_LANG_ZH: return lang_hit(u, x, y) == 1;
    case PRESS_DISP_PRESET: return disp_tile_hit(u, x, y) == arg;
    case PRESS_WIFI_SCAN:
        return wifi_available() && !s->scan_pending &&
               ui_button_hit(&u->wifi_scan_btn, x, y);
    case PRESS_WIFI_DISC:
        return s->link_state == WIFI_LINK_CONNECTED &&
               ui_button_hit(&u->wifi_disc_btn, x, y);
    case PRESS_WIFI_CONNECT:
        return ui_button_hit(&u->wifi_conn_btn, x, y);
    case PRESS_WIFI_SHOW:
        return ui_button_hit(&u->wifi_show_btn, x, y);
    case PRESS_DISP_HZ: {
        int hi = disp_hz_hit(u, x, y);
        return hi >= 0 && HZ_CHOICES[hi] == arg;
    }
    default:           return 0;
    }
}

/* ---------------------------------------------------------------- */
/* category drawing                                                  */
/* ---------------------------------------------------------------- */
static int wifi_level(int dbm)
{
    if (dbm >= -50) return 5;
    if (dbm >= -60) return 4;
    if (dbm >= -70) return 3;
    if (dbm >= -80) return 2;
    return 1;
}

static unsigned int wifi_level_color(int level)
{
    if (level >= 4) return theme.success;
    if (level >= 3) return RGB(232, 176, 60);
    return theme.danger;
}

/* five bars growing from the text baseline */
static void wifi_bars(Canvas *c, int x, int bottom, int level,
                      unsigned int col, unsigned int empty)
{
    int i;
    for (i = 0; i < 5; i++) {
        int h = 4 + i * 3;
        rect_round(c, x + i * 7, bottom - h, 4, h, 1, i < level ? col : empty);
    }
}

/* small padlock shown on secured networks */
static void wifi_lock(Canvas *c, int x, int y, unsigned int col)
{
    rect_round(c, x, y + 6, 11, 8, 2, col);
    hline(c, x + 2, y + 1, 7, col);
    vline(c, x + 2, y + 1, 6, col);
    vline(c, x + 8, y + 1, 6, col);
}

/* eight-dot spinner, driven by the tick clock */
static void wifi_spinner(Canvas *c, int cx, int cy, int phase)
{
    static const int sx[8] = { 0, 4, 6, 4, 0, -4, -6, -4 };
    static const int sy[8] = { -6, -4, 0, 4, 6, 4, 0, -4 };
    int i;
    for (i = 0; i < 8; i++) {
        int d = (i - phase + 8) % 8;
        unsigned int col = d == 0 ? theme.accent2 :
                           (d < 3 ? theme.accent : theme.border);
        rect_round(c, cx + sx[i] - 1, cy + sy[i] - 1, 3, 3, 1, col);
    }
}

/* three text lines inside the status card */
static void wifi_lines(const Ui *u, int *l1, int *l2, int *l3)
{
    if (u->wifi_compact) {
        *l1 = u->wifi_status_y + 4;
        *l2 = *l1 + 17;
        *l3 = *l2 + 17;
    } else {
        *l1 = u->wifi_status_y + 12;
        *l2 = *l1 + 22;
        *l3 = *l2 + 22;
    }
}

/* the status card: adapter, live state and the Scan / Disconnect buttons */
static void wifi_status_draw(Canvas *c, const Ui *u, const Settings *s)
{
    int x = u->content_x;
    int y = u->wifi_status_y;
    int w = u->content_w;
    int h = u->wifi_status_h;
    int l1, l2, l3, tx, maxw;
    unsigned int col;
    Clip cp;
    Button b;

    rect_round(c, x, y, w, h, 14, theme.panel2);
    wifi_lines(u, &l1, &l2, &l3);

    tx = x + 30;
    maxw = u->wifi_scan_btn.x - 14 - tx;
    if (maxw < 60) maxw = 60;

    /* indicator: spinning while busy, coloured dot otherwise */
    if (s->scan_pending || s->link_state == WIFI_LINK_CONNECTING) {
        wifi_spinner(c, x + 18, l1 + 8, (int)((s->now_ms / 120u) % 8u));
    } else {
        col = theme.text_dim;
        if (s->link_state == WIFI_LINK_CONNECTED) col = theme.success;
        else if (s->link_state == WIFI_LINK_FAILED) col = theme.danger;
        rect_round(c, x + 14, l1 + 4, 9, 9, 5, col);
    }

    /* line 1: state, with the address once connected */
    cp = clip_save(c, tx, l1, maxw, 18);
    if (s->scan_pending) {
        text_ellipsis(c, tx, l1, maxw, "Scanning for networks...", theme.accent2, 1);
    } else if (s->link_state == WIFI_LINK_CONNECTED) {
        text(c, tx, l1, "Connected", theme.success, 1);
        if (s->link_ip[0])
            text(c, tx + text_w("Connected", 1) + 10, l1, s->link_ip,
                 theme.text, 1);
        else
            text(c, tx + text_w("Connected", 1) + 10, l1, "no IPv4 address",
                 theme.text_dim, 1);
    } else if (s->link_state == WIFI_LINK_CONNECTING) {
        text(c, tx, l1, "Connecting to", theme.accent2, 1);
        if (s->link_ssid[0])
            text(c, tx + text_w("Connecting to", 1) + 8, l1, s->link_ssid,
                 theme.text, 1);
    } else if (s->link_state == WIFI_LINK_FAILED) {
        text(c, tx, l1, "Connection failed", theme.danger, 1);
    } else {
        text(c, tx, l1, "Idle", theme.text_dim, 1);
        if (s->nnet > 0) {
            char num[16];
            int nx = tx + text_w("Idle", 1) + 10;
            snprintf(num, sizeof num, "%d ", s->nnet);
            text(c, nx, l1, num, theme.text_dim, 1);
            text(c, nx + text_w(num, 1), l1, "networks found",
                 theme.text_dim, 1);
        }
    }
    clip_restore(c, cp);

    /* line 2: the interface name */
    cp = clip_save(c, tx, l2, maxw, 18);
    text(c, tx, l2, "Interface", theme.text_dim, 1);
    text(c, tx + text_w("Interface", 1) + 12, l2, wifi_iface(), theme.text, 1);
    clip_restore(c, cp);

    /* line 3: last network, or the failure hint */
    cp = clip_save(c, tx, l3, maxw, 18);
    if (s->link_state == WIFI_LINK_FAILED) {
        text(c, tx, l3, "Check the password and try again.", theme.danger, 1);
    } else {
        text(c, tx, l3, "Last network", theme.text_dim, 1);
        text(c, tx + text_w("Last network", 1) + 12, l3,
             s->last_ssid[0] ? s->last_ssid : "-", theme.text, 1);
    }
    clip_restore(c, cp);

    b = u->wifi_scan_btn;
    b.primary = 1;
    b.enabled = !s->scan_pending;
    b.hot = b.enabled && ui_button_hit(&b, s->mx, s->my);
    b.pressed = b.hot && s->down && s->press_id == PRESS_WIFI_SCAN;
    ui_button(c, &b);

    b = u->wifi_disc_btn;
    b.primary = 0;
    b.enabled = s->link_state == WIFI_LINK_CONNECTED;
    b.hot = b.enabled && ui_button_hit(&b, s->mx, s->my);
    b.pressed = b.hot && s->down && s->press_id == PRESS_WIFI_DISC;
    ui_button(c, &b);
}

/* no adapter: explain what to check instead of showing an empty list */
static void wifi_nohw_draw(Canvas *c, const Ui *u)
{
    int x = u->content_x;
    int y = u->content_y;
    int w = u->content_w;
    int bottom = u->card_y + u->card_h - 46;
    int h = bottom - y;
    int icon_cx = x + 26;
    int icon_cy = y + 34;
    int tx = x + 56;
    int tw = w - 56 - 14;
    int ty, ts = 2;

    if (h < 120) h = 120;
    if (tw < 80) tw = 80;
    rect_round(c, x, y, w, h, 8, theme.panel2);
    frame(c, x, y, w, h, theme.border);

    /* wireless waves with a slash through them */
    hline(c, icon_cx - 16, icon_cy + 14, 32, theme.text_dim);
    hline(c, icon_cx - 11, icon_cy + 8, 22, theme.text_dim);
    hline(c, icon_cx - 6, icon_cy + 2, 12, theme.text_dim);
    rect_round(c, icon_cx - 2, icon_cy + 18, 4, 4, 2, theme.text_dim);
    for (ty = 0; ty < 2; ty++)
        line(c, icon_cx - 18 + ty, icon_cy - 2, icon_cx + 18 + ty,
             icon_cy + 24, theme.danger);

    if (text_w("No wireless adapter", 2) > tw) ts = 1;
    ty = y + 18;
    text(c, tx, ty, "No wireless adapter", theme.text, ts);
    ty += 16 * ts + 14;

    text_ellipsis(c, tx, ty, tw, "This machine has no usable Wi-Fi interface.",
                  theme.text_dim, 1);
    ty += 28;
    text_ellipsis(c, tx, ty, tw, "Check the driver: dmesg | grep iwlwifi",
                  theme.text, 1);
    ty += 22;
    text_ellipsis(c, tx, ty, tw, "Enable Wi-Fi in the BIOS / UEFI setup.",
                  theme.text, 1);
    ty += 22;
    text_ellipsis(c, tx, ty, tw,
                  "Wired networking is still available on the Network page.",
                  theme.text_dim, 1);
}

/* one scanned network: lock, SSID, 1-5 bars, dBm and channel */
static void wifi_net_row(Canvas *c, int x, int y, int w, int h,
                         const WifiNet *net, int selected, int hover,
                         int show_ch)
{
    unsigned int ink = selected ? C_BLACK : theme.text;
    unsigned int ink2 = selected ? RGB(20, 40, 45) : theme.text_dim;
    int lvl = wifi_level(net->signal);
    int rx = x + w - 10;
    int ty = y + (h - 16) / 2;
    int ssid_x = x + 26;
    int bars_x;
    char buf[24];

    if (selected) {
        rect_round(c, x, y, w, h, 6, theme.accent);
    } else {
        if (hover) rect_round(c, x, y, w, h, 6, theme.panel2);
        hline(c, x + 8, y + h + 1, w - 16, theme.border);
    }

    if (net->secure)
        wifi_lock(c, x + 8, y + (h - 14) / 2,
                  selected ? C_BLACK : theme.text);

    if (show_ch && net->channel > 0) {
        snprintf(buf, sizeof buf, "ch %d", net->channel);
        text_right(c, rx, ty, buf, ink2, 1);
        rx -= text_w(buf, 1) + 14;
    }
    snprintf(buf, sizeof buf, "%d dBm", net->signal);
    text_right(c, rx, ty, buf, ink2, 1);
    rx -= text_w(buf, 1) + 12;

    bars_x = rx - 32;
    wifi_bars(c, bars_x, ty + 16, lvl, selected ? C_BLACK : wifi_level_color(lvl),
              selected ? RGB(20, 40, 45) : theme.border);
    rx = bars_x - 12;

    if (rx > ssid_x)
        text_ellipsis(c, ssid_x, ty, rx - ssid_x, net->ssid, ink, 1);
}

/* the scan result list, with a scrollbar when it does not all fit */
static void wifi_list_draw(Canvas *c, const Ui *u, const Settings *s)
{
    int x = u->wifi_list_x;
    int y = u->wifi_list_y;
    int w = u->wifi_list_w;
    int h = u->wifi_list_h;
    int i, vis = u->wifi_rows_vis;
    int show_ch = w >= 420;
    int hot = wifi_row_hit(u, s, s->mx, s->my);
    int row_w = w - (s->nnet > vis ? 12 : 0);
    Clip cp;
    const char *msg;

    if (s->nnet == 0) {
        if (s->scan_pending) msg = "Scanning for networks...";
        else if (s->wifi_scanned) msg = "No networks found - press Scan to try again.";
        else msg = "Press Scan to look for nearby Wi-Fi networks.";
        {
            int my = y + 26;
            if (my + 18 > y + h) my = y + 2;
            if (text_w(msg, 1) <= w - 16)
                text_center(c, x + w / 2, my, msg, theme.text_dim, 1);
            else
                text_ellipsis(c, x + 8, my, w - 16, msg, theme.text_dim, 1);
        }
        return;
    }

    cp = clip_save(c, x, y, w, h);
    for (i = 0; i < vis; i++) {
        int idx = s->wifi_top + i;
        int ry = y + i * u->wifi_row_h;
        if (idx >= s->nnet) break;
        wifi_net_row(c, x, ry, row_w, u->wifi_row_h - 2, &s->nets[idx],
                     idx == s->wifi_sel, idx == hot, show_ch);
    }
    clip_restore(c, cp);

    if (s->nnet > vis)
        ui_scrollbar(c, x + w - 7, y, h, s->nnet, vis, s->wifi_top);
}

/* password editor for secured networks, Connect for open ones */
static void wifi_controls_draw(Canvas *c, const Ui *u, const Settings *s)
{
    int sel = s->wifi_sel;
    const WifiNet *net;
    Button b;
    int i;

    if (u->wifi_ctrl_h <= 0 || sel < 0 || sel >= s->nnet) return;
    net = &s->nets[sel];

    if (!net->secure) {
        int label_w = u->content_w - u->wifi_conn_btn.w - 16;
        if (label_w < 40) label_w = 40;
        text_ellipsis(c, u->content_x, u->wifi_ctrl_y + (u->wifi_ctrl_h - 16) / 2,
                      label_w, "Open network - no password needed.",
                      theme.text_dim, 1);
        b = u->wifi_conn_btn;
        b.primary = 1;
        b.enabled = s->link_state != WIFI_LINK_CONNECTING;
        b.hot = b.enabled && ui_button_hit(&b, s->mx, s->my);
        b.pressed = b.hot && s->down && s->press_id == PRESS_WIFI_CONNECT;
        ui_button(c, &b);
        return;
    }

    /* password field, masked with dots unless Show is active */
    rect_round(c, u->wifi_field_x, u->wifi_field_y, u->wifi_field_w,
               u->wifi_field_h, 6, theme.panel);
    frame(c, u->wifi_field_x, u->wifi_field_y, u->wifi_field_w,
          u->wifi_field_h, s->pass_focus ? theme.accent : theme.border);
    {
        int fx = u->wifi_field_x;
        int fy = u->wifi_field_y;
        int fw = u->wifi_field_w;
        int fh = u->wifi_field_h;
        int ty = fy + (fh - 16) / 2;
        int caret = fx + 10;
        Clip cp;

        if (s->pass_len == 0 && !s->pass_show) {
            text(c, fx + 10, ty, "Password", theme.text_dim, 1);
        } else if (s->pass_show) {
            int tw = text_w(s->pass, 1);
            int off = tw > fw - 20 ? tw - (fw - 20) : 0;
            cp = clip_save(c, fx + 2, fy + 2, fw - 4, fh - 4);
            text(c, fx + 10 - off, ty, s->pass, theme.text, 1);
            clip_restore(c, cp);
            caret = fx + 10 + tw - off;
        } else {
            int dots = (fw - 20) / 11;
            int shown = s->pass_len;
            if (dots < 1) dots = 1;
            if (shown > dots) shown = dots;
            cp = clip_save(c, fx + 2, fy + 2, fw - 4, fh - 4);
            for (i = 0; i < shown; i++)
                rect_round(c, fx + 10 + i * 11, fy + fh / 2 - 2, 5, 5, 2,
                           theme.text);
            clip_restore(c, cp);
            caret = fx + 10 + shown * 11;
        }
        if (s->pass_focus && ((s->now_ms / 500u) & 1u) == 0u)
            rect(c, caret, fy + (fh - 18) / 2, 2, 18, theme.accent);
    }

    b = u->wifi_show_btn;
    b.label = s->pass_show ? "Hide" : "Show";
    b.primary = s->pass_show;
    b.enabled = 1;
    b.hot = ui_button_hit(&b, s->mx, s->my);
    b.pressed = b.hot && s->down && s->press_id == PRESS_WIFI_SHOW;
    ui_button(c, &b);

    b = u->wifi_conn_btn;
    b.primary = 1;
    b.enabled = s->link_state != WIFI_LINK_CONNECTING;
    b.hot = b.enabled && ui_button_hit(&b, s->mx, s->my);
    b.pressed = b.hot && s->down && s->press_id == PRESS_WIFI_CONNECT;
    ui_button(c, &b);
}

static void draw_wifi(Canvas *c, const Ui *u, const Settings *s)
{
    if (!wifi_available()) {
        wifi_nohw_draw(c, u);
        return;
    }
    wifi_status_draw(c, u, s);
    ui_section(c, u->content_x, u->wifi_section_y, u->content_w, "NETWORKS");
    wifi_list_draw(c, u, s);
    wifi_controls_draw(c, u, s);
}

#include "settings_view.inc"

/* ---------------------------------------------------------------- */
/* theme / actions                                                   */
/* ---------------------------------------------------------------- */
static int detect_light(void)
{
    return ((theme.panel >> 16) & 0xffu) > 128;
}

static int detect_accent(void)
{
    int best = 0;
    long best_dist = -1;
    int i;
    unsigned int target = theme.accent;

    for (i = 0; i < ACCENT_COUNT; i++) {
        unsigned int c = ACCENTS[i];
        long dr = (long)((target >> 16) & 0xffu) - (long)((c >> 16) & 0xffu);
        long dg = (long)((target >> 8) & 0xffu) - (long)((c >> 8) & 0xffu);
        long db = (long)(target & 0xffu) - (long)(c & 0xffu);
        long dist = dr * dr + dg * dg + db * db;
        if (best_dist < 0 || dist < best_dist) {
            best_dist = dist;
            best = i;
        }
    }
    return best;
}

static void apply_theme(Settings *s)
{
    DesktopPrefs d=desktop_preferences();
    d.light=s->light;
    d.accent=s->accent_idx;
    desktop_apply(d);
}

static void change_input(Settings *s,int id)
{
    DesktopPrefs d=desktop_preferences();
    if((unsigned)id<5) d.speed=speeds[id];
    else if(id==5) d.scale=3-d.scale;
    else if(id==6) d.reverse=!d.reverse;
    else if(id==7) { d.speed=100; d.scale=1; d.reverse=0; }
    else return;
    s->pulsing=1;
    s->pulse_id=PRESS_INPUT;
    s->picked=wm_frame_ms();
    desktop_apply(d);
}

/* switch the UI language, persist it, then repaint the whole desktop:
   text() translates every drawn string, so one invalidate is enough for
   the sidebar, the title bar, the task bar and every other app. */
static void set_ui_language(App *a, int l)
{
    Settings *s = (Settings *)a->state;

    if (l != LANG_ZH) l = LANG_EN;
    set_lang(l);
    lang_save();
    if (s) s->press_id = PRESS_NONE;
    wm_invalidate();
}

/* ---------------------------------------------------------------- */
/* wi-fi actions                                                     */
/* ---------------------------------------------------------------- */
/* /bin/wifi remembers the last network in /data/hmh/wifi.conf; read its
   SSID once at startup so the "last network" line survives a restart. */
static void wifi_last_load(Settings *s)
{
#ifndef HMH_HOST
    FILE *f = fopen("/data/hmh/wifi.conf", "r");
    char line[256];

    if (!f) return;
    while (fgets(line, sizeof line, f) != NULL) {
        char *p = strstr(line, "ssid=\"");
        char *q;
        if (!p) continue;
        p += 6;
        q = strchr(p, '"');
        if (q && q > p) {
            size_t n = (size_t)(q - p);
            if (n >= sizeof s->last_ssid) n = sizeof s->last_ssid - 1;
            memcpy(s->last_ssid, p, n);
            s->last_ssid[n] = 0;
        }
        break;
    }
    fclose(f);
#else
    (void)s;
#endif
}

static int wifi_secure_selected(const Settings *s)
{
    return s->wifi_sel >= 0 && s->wifi_sel < s->nnet &&
           s->nets[s->wifi_sel].secure;
}

static void wifi_clear_password(Settings *s)
{
    s->pass[0] = 0;
    s->pass_len = 0;
    s->pass_show = 0;
}

/* keep the selected row inside the visible part of the list */
static void wifi_ensure_visible(Settings *s, const Ui *u)
{
    int vis = u->wifi_rows_vis;

    if (vis < 1) vis = 1;
    if (s->wifi_sel >= 0) {
        if (s->wifi_sel < s->wifi_top) s->wifi_top = s->wifi_sel;
        if (s->wifi_sel >= s->wifi_top + vis)
            s->wifi_top = s->wifi_sel - vis + 1;
    }
    if (s->wifi_top > s->nnet - vis) s->wifi_top = s->nnet - vis;
    if (s->wifi_top < 0) s->wifi_top = 0;
}

static void wifi_select(App *a, int idx)
{
    Settings *s = (Settings *)a->state;

    if (idx == s->wifi_sel) {
        if (wifi_secure_selected(s)) s->pass_focus = 1;
        wm_invalidate();
        return;
    }
    s->wifi_sel = idx;
    wifi_clear_password(s);
    s->pass_focus = idx >= 0 && wifi_secure_selected(s);
    wm_invalidate();
}

static void wifi_move(App *a, int delta)
{
    Settings *s = (Settings *)a->state;
    Ui u;
    int idx;

    if (s->nnet <= 0) return;
    if (s->wifi_sel < 0) idx = delta > 0 ? 0 : s->nnet - 1;
    else idx = s->wifi_sel + delta;
    if (idx < 0) idx = 0;
    if (idx >= s->nnet) idx = s->nnet - 1;
    wifi_select(a, idx);
    layout(&u, s);
    wifi_ensure_visible(s, &u);
    wm_invalidate();
}

static void wifi_scroll(App *a, int delta)
{
    Settings *s = (Settings *)a->state;
    Ui u;
    int max;

    if (s->nnet <= 0) return;
    layout(&u, s);
    max = s->nnet - u.wifi_rows_vis;
    if (max < 0) max = 0;
    s->wifi_top += delta;
    if (s->wifi_top > max) s->wifi_top = max;
    if (s->wifi_top < 0) s->wifi_top = 0;
    wm_invalidate();
}

static void wifi_do_scan(App *a)
{
    Settings *s = (Settings *)a->state;

    if (!wifi_available() || s->scan_pending) return;
    s->scan_pending = 1;
    s->scan_started = s->now_ms;
    s->wifi_scanned = 0;
    s->nnet = 0;
    s->wifi_sel = -1;
    s->wifi_top = 0;
    s->pass_focus = 0;
    wifi_clear_password(s);
    s->press_id = PRESS_NONE;
    wifi_scan_start();
    wm_invalidate();
}

static void wifi_do_disconnect(App *a)
{
    Settings *s = (Settings *)a->state;

    wifi_disconnect();
    s->link_state = WIFI_LINK_IDLE;
    s->wifi_off = 1;          /* /tmp/wifi-state can still say connected */
    s->link_ip[0] = 0;
    s->link_ssid[0] = 0;
    s->pass_focus = 0;
    s->press_id = PRESS_NONE;
    wm_invalidate();
}

static void wifi_connect_selected(App *a)
{
    Settings *s = (Settings *)a->state;
    WifiNet *net;

    if (!wifi_available() || s->wifi_sel < 0 || s->wifi_sel >= s->nnet)
        return;
    if (s->link_state == WIFI_LINK_CONNECTING) return;
    net = &s->nets[s->wifi_sel];
    if (net->secure && s->pass_len == 0) {
        s->pass_focus = 1;
        wm_invalidate();
        return;
    }
    snprintf(s->link_ssid, sizeof s->link_ssid, "%s", net->ssid);
    s->link_ip[0] = 0;
    s->link_state = WIFI_LINK_CONNECTING;
    s->link_since = s->now_ms;
    s->wifi_off = 0;
    s->pass_focus = 0;
    s->pass_show = 0;          /* never show the password while linking */
    s->press_id = PRESS_NONE;
    wifi_connect(net->ssid, net->secure ? s->pass : "");
    wm_invalidate();
}

/* Enter: connect the selected network, or start typing its password */
static void wifi_enter(App *a)
{
    Settings *s = (Settings *)a->state;

    if (s->wifi_sel < 0 || s->wifi_sel >= s->nnet) {
        if (!s->scan_pending) wifi_do_scan(a);
        return;
    }
    if (wifi_secure_selected(s) && !s->pass_focus && s->pass_len == 0) {
        s->pass_focus = 1;
        wm_invalidate();
        return;
    }
    wifi_connect_selected(a);
}

static void wifi_pass_append(Settings *s, char ch)
{
    if (s->pass_len >= WIFI_PASS_MAX) return;
    s->pass[s->pass_len++] = ch;
    s->pass[s->pass_len] = 0;
    wm_invalidate();
}

static void wifi_pass_backspace(Settings *s)
{
    if (s->pass_len <= 0) return;
    s->pass[--s->pass_len] = 0;
    wm_invalidate();
}

/* Esc while editing: drop the password and leave the field */
static void wifi_pass_cancel(Settings *s)
{
    wifi_clear_password(s);
    s->pass_focus = 0;
    wm_invalidate();
}

/* poll the bridge: scan results and the connection state both live here */
static void wifi_poll(App *a, unsigned now_ms)
{
    Settings *s = (Settings *)a->state;
    int st, changed = 0;

    s->now_ms = now_ms;

    if (!wifi_available()) {
        if (s->scan_pending || s->wifi_scanned || s->nnet) {
            wifi_scan_cancel();
            s->scan_pending = s->wifi_scanned = s->nnet = 0;
            s->wifi_sel = -1;
            changed = 1;
        }
        if (s->link_state != WIFI_LINK_IDLE) {
            s->link_state = WIFI_LINK_IDLE;
            changed = 1;
        }
        if (changed) wm_invalidate();
        return;
    }

    if (s->scan_pending) {
        WifiNet tmp[WIFI_MAX_NET];
        int n = wifi_scan_poll(tmp, WIFI_MAX_NET);

        if (n != 0) {
            int i;
            if (n < 0) n = 0;
            for (i = 0; i < n && i < WIFI_MAX_NET; i++) s->nets[i] = tmp[i];
            s->nnet = n;
            s->scan_pending = 0;
            s->wifi_scanned = 1;
            s->wifi_top = 0;
            if (s->wifi_sel >= s->nnet) s->wifi_sel = -1;
            changed = 1;
        } else if (now_ms - s->scan_started > 12000u) {
            /* A late response must not overwrite a subsequent scan. */
            wifi_scan_cancel();
            s->scan_pending = 0;
            s->wifi_scanned = 1;
            s->nnet = 0;
            s->wifi_sel = -1;
            changed = 1;
        }
    }

    st = wifi_state();        /* 0 idle, 1 scanning, 2 linking, 3 up, 4 failed */
    if (s->wifi_off && st == 3) st = 0;   /* stale state file after Disconnect */

    switch (st) {
    case 3: {
        const char *ip = wifi_ip();
        if (!ip) ip = "";
        if (s->link_state == WIFI_LINK_CONNECTING &&
            now_ms - s->link_since < 800u)
            break;      /* ignore a stale "connected" line from last boot */
        if (s->link_state != WIFI_LINK_CONNECTED ||
            strcmp(s->link_ip, ip) != 0) {
            s->link_state = WIFI_LINK_CONNECTED;
            snprintf(s->link_ip, sizeof s->link_ip, "%.31s", ip);
            if (s->link_ssid[0])
                snprintf(s->last_ssid, sizeof s->last_ssid, "%.33s",
                         s->link_ssid);
            s->pass_focus = 0;
            wifi_clear_password(s);
            changed = 1;
        }
        break;
    }
    case 2: {
        const char *t = wifi_state_text();
        if (s->link_state == WIFI_LINK_CONNECTED) break;
        if (s->link_state != WIFI_LINK_CONNECTING) {
            s->link_state = WIFI_LINK_CONNECTING;
            s->link_since = now_ms;
            if (t && !strncmp(t, "connecting ", 11) && t[11])
                snprintf(s->link_ssid, sizeof s->link_ssid, "%.33s", t + 11);
            changed = 1;
        }
#ifdef HMH_HOST
        else if (now_ms - s->link_since > 1200u) {
            /* the host preview backend never finishes a connection: let a
               preview run show the connected state after a short wait */
            s->link_state = WIFI_LINK_CONNECTED;
            snprintf(s->link_ip, sizeof s->link_ip, "%s", "192.168.1.42");
            if (s->link_ssid[0])
                snprintf(s->last_ssid, sizeof s->last_ssid, "%.33s",
                         s->link_ssid);
            s->pass_focus = 0;
            wifi_clear_password(s);
            changed = 1;
        }
#endif
        break;
    }
    case 4: {
        const char *t = wifi_state_text();
        if (s->link_state != WIFI_LINK_FAILED) {
            s->link_state = WIFI_LINK_FAILED;
            if (t && !strncmp(t, "failed ", 7) && t[7])
                snprintf(s->link_ssid, sizeof s->link_ssid, "%.33s", t + 7);
            changed = 1;
        }
        break;
    }
    default:
        /* 0 idle or 1 scanning: the state file is not authoritative */
        if (s->link_state == WIFI_LINK_CONNECTING &&
            now_ms - s->link_since > 30000u) {
            s->link_state = WIFI_LINK_FAILED;   /* helper never answered */
            changed = 1;
        } else if (s->link_state == WIFI_LINK_CONNECTED && s->wifi_off) {
            s->link_state = WIFI_LINK_IDLE;
            changed = 1;
        }
        break;
    }

    if (changed) wm_invalidate();
    if (s->cat == CAT_WIFI && (s->pass_focus || s->scan_pending ||
                               s->link_state == WIFI_LINK_CONNECTING))
        wm_invalidate();      /* animate the caret and the spinner */
}

static void select_category(App *a, int cat)
{
    Settings *s = (Settings *)a->state;

    if (cat < 0) cat = CAT_COUNT - 1;
    if (cat >= CAT_COUNT) cat = 0;
    if (cat == s->cat) return;
    unsigned now=wm_frame_ms();
    float velocity;
    s->row_from=selection_position(s,now,&velocity);
    s->row_velocity=fmaxf(-8.f,fminf(8.f,velocity));
    s->pulsing=0;
    s->sliding=1;
    s->transition=now;
    s->cat = cat;
    s->confirm_reboot=0;
    s->press_id = PRESS_NONE;
    collect(a);
    /* look for networks the first time the page is opened */
    if (cat == CAT_WIFI && wifi_available() && !s->wifi_scanned &&
        !s->scan_pending)
        wifi_do_scan(a);
    wm_invalidate();
}

/* The display core (gui.c) persists the choice and bumps its generation;
   main_linux.c notices that and rebuilds the render surface, so a single
   invalidate is all this app has to do. */
static void display_set_preset(Settings *s, int idx)
{
    if (idx < 0 || idx >= DISP_PRESETS) return;
    s->press_id = PRESS_NONE;
    if(!available_preset(idx)) idx=DISP_NATIVE;
    if (idx != disp_mode()) disp_set_mode(idx);
    wm_invalidate();
}

static void display_set_hz(Settings *s, int hz)
{
    if (hz != 60 && hz != 90 && hz != 120) return;
    s->press_id = PRESS_NONE;
    if (hz != disp_hz()) disp_set_hz(hz);
    wm_invalidate();
}

static void do_reboot(Settings *s)
{
#ifdef HMH_HOST
    (void)s;
    s->reboot_note = 1;
#else
    s->reboot_note = 1;
    sync();
    system("reboot");
#endif
    wm_invalidate();
}

static void activate(App *a, int id, int arg)
{
    Settings *s = (Settings *)a->state;
    if(id==PRESS_SWATCH || id==PRESS_DARK || id==PRESS_LIGHT || id==PRESS_DISP_HZ ||
       id==PRESS_DISP_PRESET || id==PRESS_LANG_EN || id==PRESS_LANG_ZH) {
        s->pulse_id=id;
        s->pulsing=1;
        s->picked=wm_frame_ms();
    }
    switch (id) {
    case PRESS_INPUT: change_input(s,arg); break;
    case PRESS_QUICK: if((unsigned)arg<3) select_category(a,quick_pages[arg]); break;
    case PRESS_DARK:
        if (s->light) {
            s->light = 0;
            apply_theme(s);
        }
        break;
    case PRESS_LIGHT:
        if (!s->light) {
            s->light = 1;
            apply_theme(s);
        }
        break;
    case PRESS_SWATCH:
        if (arg >= 0 && arg < ACCENT_COUNT && arg != s->accent_idx) {
            s->accent_idx = arg;
            apply_theme(s);
        }
        break;
    case PRESS_LANG_EN:
        set_ui_language(a, LANG_EN);
        break;
    case PRESS_LANG_ZH:
        set_ui_language(a, LANG_ZH);
        break;
    case PRESS_DISP_PRESET:
        display_set_preset(s, arg);
        break;
    case PRESS_DISP_HZ:
        display_set_hz(s, arg);
        break;
    case PRESS_WIFI_SCAN:
        wifi_do_scan(a);
        break;
    case PRESS_WIFI_DISC:
        wifi_do_disconnect(a);
        break;
    case PRESS_WIFI_CONNECT:
        wifi_connect_selected(a);
        break;
    case PRESS_WIFI_SHOW:
        if (wifi_secure_selected(s)) {
            s->pass_show = !s->pass_show;
            s->pass_focus = 1;
            s->press_id = PRESS_NONE;
            wm_invalidate();
        }
        break;
    case PRESS_REBOOT:
        if(s->confirm_reboot && wm_frame_ms()-s->confirm_time<5000) do_reboot(s);
        else { s->confirm_reboot=1; s->confirm_time=wm_frame_ms(); wm_invalidate(); }
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* app callbacks                                                     */
/* ---------------------------------------------------------------- */
static void handle_key(App *a, const Event *e)
{
    Settings *s = (Settings *)a->state;
    int cat = s->cat;

    if(s->confirm_reboot && e->key==K_ESC) {
        s->confirm_reboot=0; wm_invalidate(); return;
    }
    if(!(cat==CAT_WIFI && s->pass_focus) && (e->key=='p' || e->key=='P')) {
        select_category(a,CAT_POINTER); return;
    }
    if(cat==CAT_POINTER) {
        if(e->key==K_LEFT || e->key==K_RIGHT) {
            int i=0;
            while(i<4 && speeds[i]!=desktop_preferences().speed) i++;
            i+=e->key==K_LEFT?-1:1;
            if((unsigned)i<5) change_input(s,i);
            return;
        }
        if(e->key=='c' || e->key=='C') { change_input(s,5); return; }
        if(e->key=='r' || e->key=='R') { change_input(s,6); return; }
        if(e->key=='0') { change_input(s,7); return; }
    }

    /* On the Language page 1 / 2, Left / Right and Enter control the
       language choice; the category list keeps Up / Down and Home / End. */
    if (cat == CAT_LANGUAGE) {
        switch (e->key) {
        case '1':
        case K_LEFT:
            set_ui_language(a, LANG_EN);
            return;
        case '2':
        case K_RIGHT:
            set_ui_language(a, LANG_ZH);
            return;
        case K_ENTER:
            set_ui_language(a, lang());
            return;
        case K_HOME:
            cat = 0;
            break;
        case K_END:
            cat = CAT_COUNT - 1;
            break;
        case K_UP:
            cat--;
            break;
        case K_DOWN:
            cat++;
            break;
        default:
            if (e->key >= '1' && e->key <= '9') cat = e->key - '1';
            break;
        }
        select_category(a, cat);
        return;
    }

    /* On the Display page 1 - 6 pick a render preset and Tab / S cycle
       through them; the category list keeps Up / Down, Home / End and the
       number keys of the categories after this one. */
    if (cat == CAT_DISPLAY) {
        int step = (e->mods & MOD_SHIFT) ? DISP_PRESETS - 1 : 1;

        switch (e->key) {
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
            display_set_preset(s, e->key - '1');
            return;
        case 's':
        case 'S':
            step = 1;
            /* fall through */
        case K_TAB:
            display_set_preset(s,next_preset(step));
            return;
        case K_LEFT:
            display_set_preset(s,next_preset(DISP_PRESETS-1));
            return;
        case K_RIGHT:
            display_set_preset(s,next_preset(1));
            return;
        case K_HOME:
            cat = 0;
            break;
        case K_END:
            cat = CAT_COUNT - 1;
            break;
        case K_UP:
            cat--;
            break;
        case K_DOWN:
            cat++;
            break;
        default:
            if (e->key >= '7' && e->key <= '9') cat = e->key - '1';
            break;
        }
        select_category(a, cat);
        return;
    }

    /* On the Wi-Fi page: Up / Down walk the scan result list, Enter
       connects (or starts typing the password of a secured network), S
       rescans and Esc cancels the password editor.  While the password
       field is focused every printable key edits it. */
    if (cat == CAT_WIFI) {
        if (s->pass_focus) {
            switch (e->key) {
            case K_BACKSPACE:
            case 8:
            case 127:
                wifi_pass_backspace(s);
                break;
            case K_UP:
                wifi_move(a, -1);
                break;
            case K_DOWN:
                wifi_move(a, 1);
                break;
            case K_ENTER:
                wifi_connect_selected(a);
                break;
            case K_ESC:
                wifi_pass_cancel(s);
                break;
            case K_TAB:
                s->pass_show = !s->pass_show;
                wm_invalidate();
                break;
            default:
                if (key_is_printable(e->key))
                    wifi_pass_append(s, (char)e->key);
                break;
            }
            return;
        }

        switch (e->key) {
        case K_UP:
            wifi_move(a, -1);
            return;
        case K_DOWN:
            wifi_move(a, 1);
            return;
        case K_ENTER:
            wifi_enter(a);
            return;
        case K_ESC:
            return;
        case K_TAB:
            if (wifi_secure_selected(s)) {
                s->pass_focus = 1;
                wm_invalidate();
            }
            return;
        case 's':
        case 'S':
            wifi_do_scan(a);
            return;
        case K_LEFT:
            cat = s->cat - 1;
            break;
        case K_RIGHT:
            cat = s->cat + 1;
            break;
        case K_HOME:
            cat = 0;
            break;
        case K_END:
            cat = CAT_COUNT - 1;
            break;
        default:
            if (e->key >= '1' && e->key <= '9') cat = e->key - '1';
            break;
        }
        select_category(a, cat);
        return;
    }

    switch (e->key) {
    case K_UP:
    case K_LEFT:
        cat--;
        break;
    case K_DOWN:
    case K_RIGHT:
        cat++;
        break;
    case K_HOME:
        cat = 0;
        break;
    case K_END:
        cat = CAT_COUNT - 1;
        break;
    case 'd':
    case 'D':
        cat = CAT_DISPLAY;
        break;
    case 'w':
    case 'W':
        cat = CAT_WIFI;
        break;
    case 'l':
    case 'L':
        cat = CAT_LANGUAGE;
        break;
    default:
        if (e->key >= '1' && e->key <= '9') cat = e->key - '1';
        break;
    }
    select_category(a, cat);
}

/* mouse press on the Wi-Fi card: buttons, rows and the password field */
static void wifi_mouse_down(App *a, const Ui *u, const Event *e)
{
    Settings *s = (Settings *)a->state;
    int idx;

    if (!wifi_available()) return;

    if (!s->scan_pending && ui_button_hit(&u->wifi_scan_btn, e->x, e->y)) {
        s->press_id = PRESS_WIFI_SCAN;
        return;
    }
    if (s->link_state == WIFI_LINK_CONNECTED &&
        ui_button_hit(&u->wifi_disc_btn, e->x, e->y)) {
        s->press_id = PRESS_WIFI_DISC;
        return;
    }

    if (u->wifi_ctrl_h > 0 && s->wifi_sel >= 0 && s->wifi_sel < s->nnet) {
        if (s->nets[s->wifi_sel].secure) {
            if (e->x >= u->wifi_field_x &&
                e->x < u->wifi_field_x + u->wifi_field_w &&
                e->y >= u->wifi_field_y &&
                e->y < u->wifi_field_y + u->wifi_field_h) {
                s->pass_focus = 1;
                wm_invalidate();
                return;
            }
            if (ui_button_hit(&u->wifi_show_btn, e->x, e->y)) {
                s->press_id = PRESS_WIFI_SHOW;
                return;
            }
        }
        if (s->link_state != WIFI_LINK_CONNECTING &&
            ui_button_hit(&u->wifi_conn_btn, e->x, e->y)) {
            s->press_id = PRESS_WIFI_CONNECT;
            return;
        }
    }

    idx = wifi_row_hit(u, s, e->x, e->y);
    if (idx >= 0) wifi_select(a, idx);
}

static void event(App *a, const Event *e)
{
    Settings *s = (Settings *)a->state;
    Ui u;

    if (!s) return;
    layout(&u, s);

    switch (e->type) {
    case EV_MOUSE_MOVE:
        if (s->mx != e->x || s->my != e->y) {
            int old=hover_id(&u,s,s->mx,s->my);
            s->mx = e->x;
            s->my = e->y;
            if(s->down || old!=hover_id(&u,s,s->mx,s->my)) wm_invalidate();
        }
        break;

    case EV_MOUSE_DOWN:
        if(row_hit(&u,e->x,e->y)<0) s->sliding=0;
        s->mx = e->x;
        s->my = e->y;
        s->down = 1;
        s->press_id = PRESS_NONE;
        if (e->button != 1) break;
        {
            int row = row_hit(&u, e->x, e->y);
            if (row >= 0) {
                select_category(a, row);
                break;
            }
            if(s->cat==CAT_POINTER || s->cat==CAT_SYSTEM) {
                int input=s->cat==CAT_POINTER;
                int j=input?button_index(u.pointer,8,e->x,e->y):button_index(u.quick,3,e->x,e->y);
                if(j>=0) {s->press_id=input?PRESS_INPUT:PRESS_QUICK;s->press_arg=j;}
            } else if (s->cat == CAT_APPEARANCE) {
                if (ui_button_hit(&u.dark_btn, e->x, e->y)) {
                    s->press_id = PRESS_DARK;
                } else if (ui_button_hit(&u.light_btn, e->x, e->y)) {
                    s->press_id = PRESS_LIGHT;
                } else {
                    int sw = swatch_hit(&u, e->x, e->y);
                    if (sw >= 0) {
                        s->press_id = PRESS_SWATCH;
                        s->press_arg = sw;
                    }
                }
            } else if (s->cat == CAT_ABOUT) {
                if (ui_button_hit(&u.reboot_btn, e->x, e->y))
                    s->press_id = PRESS_REBOOT;
            } else if (s->cat == CAT_LANGUAGE) {
                int lang_ix = lang_hit(&u, e->x, e->y);
                if (lang_ix == 0) s->press_id = PRESS_LANG_EN;
                else if (lang_ix == 1) s->press_id = PRESS_LANG_ZH;
            } else if (s->cat == CAT_DISPLAY) {
                int tile = disp_tile_hit(&u, e->x, e->y);
                int hz = disp_hz_hit(&u, e->x, e->y);
                if (tile >= 0) {
                    s->press_id = PRESS_DISP_PRESET;
                    s->press_arg = tile;
                } else if (hz >= 0) {
                    s->press_id = PRESS_DISP_HZ;
                    s->press_arg = HZ_CHOICES[hz];
                }
            } else if (s->cat == CAT_WIFI) {
                wifi_mouse_down(a, &u, e);
            }
        }
        wm_invalidate();
        break;

    case EV_MOUSE_UP:
        s->mx = e->x;
        s->my = e->y;
        s->down = 0;
        if (s->press_id != PRESS_NONE) {
            int id = s->press_id;
            int arg = s->press_arg;
            s->press_id = PRESS_NONE;
            if (release_hit(&u, s, e->x, e->y, id, arg))
                activate(a, id, arg);
        }
        wm_invalidate();
        break;

    case EV_WHEEL:
        if (e->x >= u.side_x && e->x < u.side_x + u.side_w &&
            e->y >= u.side_y && e->y < u.side_y + u.side_h) {
            select_category(a, s->cat + (e->delta > 0 ? 1 : -1));
        } else if (s->cat == CAT_WIFI && e->x >= u.wifi_list_x &&
                   e->x < u.wifi_list_x + u.wifi_list_w &&
                   e->y >= u.wifi_list_y &&
                   e->y < u.wifi_list_y + u.wifi_list_h) {
            wifi_scroll(a, e->delta > 0 ? 1 : -1);
        }
        break;

    case EV_KEY:
        handle_key(a, e);
        break;

    default:
        break;
    }
}

static int init(App *a)
{
    Settings *s = (Settings *)a->state;

    if (!s) {
        s = (Settings *)calloc(1, sizeof *s);
        if (!s) return 1;
        a->state = s;
        s->cat = CAT_SYSTEM;
#ifndef HMH_HOST
        s->persistent=access("/run/hmh-volume",F_OK)==0;
#endif
        s->light = detect_light();
        s->accent_idx = detect_accent();
        s->mx = -1;
        s->my = -1;
        s->press_id = PRESS_NONE;
        s->wifi_sel = -1;
        wifi_last_load(s);
    }

    collect(a);
    a->dirty = 1;
    wm_invalidate();
    return 0;
}

static void tick(App *a, unsigned now_ms)
{
    Settings *s = (Settings *)a->state;
    if(!s) return;
    if(s->confirm_reboot && now_ms-s->confirm_time>=5000) {
        s->confirm_reboot=0;
        wm_invalidate();
    }
    /* Sample only the page being viewed. Changes in unshown clock fields
     * must not cause the network and disk pages to repaint. */
    if((s->cat==CAT_SYSTEM || s->cat==CAT_STORAGE || s->cat==CAT_NETWORK) &&
       now_ms-s->last_sample>=2000) {
        Info before=s->info;
        collect(a);
        s->last_sample=now_ms;
        if(memcmp(&before,&s->info,sizeof before)) wm_invalidate();
    }
    if(s->cat==CAT_WIFI || s->scan_pending || s->link_state==WIFI_LINK_CONNECTING)
        wifi_poll(a,now_ms);
}

static void close_app(App *a)
{
    Settings *s = (Settings *)a->state;
    if (!s) return;
    free(s);
    a->state = NULL;
}

App app_settings = { "settings", "Settings", RGB(240, 180, 60),
                     init, draw, event, tick, close_app, NULL, 0 };
