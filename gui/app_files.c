/* ============================================================
 *  HMH OS - app_files.c : the Files manager
 *
 *  Layout
 *    toolbar   : Back / Up / Home, path field with the item count
 *    main left : icon grid of folders and files (folders first,
 *                then files, alphabetical), scrollable
 *    main right: preview / info pane - folder contents with item
 *                count, or the first lines of a text file, plus
 *                permissions, size and modification time
 *    status    : current path, folder/file count, selection info,
 *                /data usage chip and the hostname
 *
 *  Keys
 *    arrows        move the selection in the grid
 *    Enter         open (folder = enter, file = full screen viewer)
 *    Backspace     go to the parent folder
 *    h / Home      go to /
 *    PgUp / PgDn   move one grid row
 *    r / F5        re-read the current folder
 *    viewer        Up/Down/PgUp/PgDn/Home/End scroll, Esc/Backspace back
 *
 *  Mouse
 *    hover highlights, one click selects, a double click opens;
 *    the wheel scrolls the grid or the viewer.
 *
 *  In the host preview build (-DHMH_HOST) the Linux filesystem calls
 *  are replaced by a built-in fake tree so every screen can be
 *  inspected without booting HMH OS.
 * ============================================================ */

#define _GNU_SOURCE
#include "gui.h"
#ifdef HMH_WAVE
#include "wave_url.h"
#endif

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef HMH_HOST
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

/* ---------------------------------------------------------------- */
/* constants                                                         */
/* ---------------------------------------------------------------- */
#define PAD_X        16
#define TB_H         56          /* toolbar strip height              */
#define GAP          12
#define STATUS_H     28

#define GRID_PAD     14          /* padding inside the grid card      */
#define TILE_W       118
#define TILE_H       104
#define TILE_GAP_X   10
#define TILE_PITCH_Y 110         /* tile height + vertical gap        */
#define TILE_ICON    48

#define PV_MIN       262
#define PV_MAX       340

#define NAME_LEN     112
#define PATH_LEN     384
#define MAX_ENTS     512
#define MAX_HIST     32

#define PV_CHILDREN  8
#define PREVIEW_BYTES 8192
#define VIEW_BYTES    65536
#define VIEW_MAX_LINES 4000
#define VIEW_LINE_H   16

#define FOLDER_COL   RGB(243, 196, 86)

enum { HIT_NONE = 0, HIT_BACK, HIT_UP, HIT_HOME };

/* ---------------------------------------------------------------- */
/* weak fallbacks for toolkit helpers that gui.c may not provide yet  */
/*                                                                   */
/* gui.h declares wm_launch_arg() and icon_draw(); a weak definition */
/* here keeps Files linkable (and previewable) if the toolkit build  */
/* does not define them.  A strong definition in gui.c always wins.   */
/* ---------------------------------------------------------------- */
#ifdef __GNUC__
#define HMH_WEAK __attribute__((weak))
#else
#define HMH_WEAK
#endif

HMH_WEAK const char *wm_launch_arg(void)
{
    return "";
}

/* 0 = a, 255 = b */
static unsigned int col_mix(unsigned int a, unsigned int b, int t)
{
    unsigned int ar = (a >> 16) & 0xffu, ag = (a >> 8) & 0xffu, ab = a & 0xffu;
    unsigned int br = (b >> 16) & 0xffu, bg = (b >> 8) & 0xffu, bb = b & 0xffu;
    unsigned int r = (ar * (unsigned int)(255 - t) + br * (unsigned int)t) / 255u;
    unsigned int g = (ag * (unsigned int)(255 - t) + bg * (unsigned int)t) / 255u;
    unsigned int bl = (ab * (unsigned int)(255 - t) + bb * (unsigned int)t) / 255u;
    return RGB(r, g, bl);
}

static unsigned int col_shade(unsigned int c, int pct)
{
    if (pct >= 0) {
        if (pct > 100) pct = 100;
        return col_mix(c, C_WHITE, pct * 255 / 100);
    }
    if (pct < -100) pct = -100;
    return col_mix(C_BLACK, c, 100 + pct);
}

HMH_WEAK void icon_draw(Canvas *c, int x, int y, int size, int kind, unsigned int color)
{
    int s = size;

    if (s < 8) s = 8;

    if (kind == ICON_FOLDER) {
        unsigned int back = col_shade(color, -30);
        unsigned int tab = col_shade(color, -12);
        unsigned int hi = col_shade(color, 55);
        int bx = x + s / 16;
        int by = y + s / 5;
        int bw = s - s / 8;
        int bh = s - s / 5 - s / 8;
        int flap_y = y + (s * 40) / 100;
        int flap_h = (s * 52) / 100;

        rect_round(c, bx, by - s / 12, (s * 44) / 100, (s * 24) / 100, s / 16 + 1, tab);
        rect_round(c, bx, by, bw, bh, s / 10 + 1, back);
        if (flap_h < 4) flap_h = 4;
        rect_round(c, bx, flap_y, bw, flap_h, s / 12 + 1, color);
        hline(c, bx + s / 12, flap_y + 1, bw - s / 6, hi);
    } else {
        int pad = s / 8;
        rect_round(c, x + pad, y + pad, s - 2 * pad, s - 2 * pad, s / 5, color);
        rect_round(c, x + s / 4, y + s / 4, s / 2, s / 2, s / 10,
                   col_shade(color, 60));
        rect_round(c, x + (s * 42) / 100, y + (s * 58) / 100, s / 4, s / 8,
                   s / 24, col_shade(color, -40));
    }
}

/* ---------------------------------------------------------------- */
/* small text / colour helpers                                       */
/* ---------------------------------------------------------------- */
static void str_copy(char *dst, size_t n, const char *src)
{
    size_t i = 0;
    if (!dst || n == 0) return;
    if (!src) src = "";
    while (src[i] && i + 1 < n) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

/* keep only printable ASCII so the bitmap font always has a glyph */
static void copy_name(char *dst, const char *src)
{
    size_t i = 0;
    if (!src) src = "";
    while (src[i] && i + 1 < NAME_LEN) {
        unsigned char ch = (unsigned char)src[i];
        dst[i] = (ch >= 32 && ch < 127) ? (char)ch : '?';
        i++;
    }
    dst[i] = 0;
}

static void path_join(char *out, size_t n, const char *dir, const char *name)
{
    size_t o = 0, i;

    if (!out || n == 0) return;
    if (!dir) dir = "";
    if (!name) name = "";
    if (dir[0] == '/' && dir[1] == 0) {
        if (o + 1 < n) out[o++] = '/';
    } else {
        for (i = 0; dir[i] && o + 1 < n; i++) out[o++] = dir[i];
        if (o + 1 < n) out[o++] = '/';
    }
    for (i = 0; name[i] && o + 1 < n; i++) out[o++] = name[i];
    out[o] = 0;
}

static void path_normalize(const char *in, char *out, size_t n)
{
    char tmp[PATH_LEN];
    size_t len, i, o = 0;

    if (!out || n == 0) return;
    if (!in || in[0] != '/') {
        str_copy(out, n, "/");
        return;
    }
    len = strlen(in);
    if (len >= sizeof tmp) len = sizeof tmp - 1;
    memcpy(tmp, in, len);
    tmp[len] = 0;
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = 0;
    for (i = 0; i < len; i++) {
        if (tmp[i] == '/' && o > 0 && out[o - 1] == '/') continue;
        if (o + 1 < n) out[o++] = tmp[i];
    }
    out[o] = 0;
    if (out[0] != '/') {
        if (n > 1) out[1] = 0;
        out[0] = '/';
    }
}

static void path_parent(const char *path, char *out, size_t n)
{
    size_t i, len;

    if (!path || path[0] != '/') {
        str_copy(out, n, "/");
        return;
    }
    len = strlen(path);
    if (len <= 1) {
        str_copy(out, n, "/");
        return;
    }
    i = len;
    while (i > 0 && path[i - 1] != '/') i--;
    if (i <= 1) {
        str_copy(out, n, "/");
        return;
    }
    if (i - 1 < n) {
        memcpy(out, path, i - 1);
        out[i - 1] = 0;
    } else {
        str_copy(out, n, "/");
    }
}

/* last path component ("/data/Documents" -> "Documents") */
static void path_leaf(const char *path, char *out, size_t n)
{
    const char *slash;

    if (!path || !path[0] || strcmp(path, "/") == 0) {
        str_copy(out, n, "/");
        return;
    }
    slash = strrchr(path, '/');
    if (!slash || !slash[1]) {
        str_copy(out, n, "/");
        return;
    }
    str_copy(out, n, slash + 1);
}

static void text_center_ellipsis_s(Canvas *c, int cx, int y, int maxw, const char *s,
                                   unsigned int col, int scale)
{
    char buf[NAME_LEN];
    int fit;
    int len = s ? (int)strlen(s) : 0;

    if (!s || scale < 1) return;
    fit = maxw / (8 * scale);
    if (fit <= 0) return;
    if (fit > (int)sizeof buf - 1) fit = (int)sizeof buf - 1;
    if (len <= fit) {
        text_center(c, cx, y, s, col, scale);
        return;
    }
    if (fit < 4) return;
    memcpy(buf, s, (size_t)(fit - 2));
    buf[fit - 2] = '.';
    buf[fit - 1] = '.';
    buf[fit] = 0;
    text_center(c, cx, y, buf, col, scale);
}

static void text_center_ellipsis(Canvas *c, int cx, int y, int maxw, const char *s,
                                 unsigned int col)
{
    text_center_ellipsis_s(c, cx, y, maxw, s, col, 1);
}

static void text_right_fit(Canvas *c, int rx, int y, int maxw, const char *s,
                           unsigned int col)
{
    int len, fit;
    if (!s) return;
    len = (int)strlen(s);
    fit = maxw / 8;
    if (fit <= 0) return;
    if (len <= fit) {
        text_right(c, rx, y, s, col, 1);
        return;
    }
    if (fit <= 3) return;
    text_ellipsis(c, rx - fit * 8, y, fit * 8, s, col, 1);
}

static void kv_row(Canvas *c, int x, int y, int w, const char *label,
                   const char *value, unsigned int val_col)
{
    int lw = text_w(label, 1);
    text(c, x, y, label, theme.text_dim, 1);
    if (w - lw - 12 > 16)
        text_right_fit(c, x + w, y, w - lw - 12, value, val_col);
}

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

/* ---------------------------------------------------------------- */
/* formatting helpers                                                */
/* ---------------------------------------------------------------- */
static void fmt_size(char *buf, size_t n, unsigned long long bytes)
{
    if (bytes >= 1073741824ull) {
        snprintf(buf, n, "%llu.%llu GB", bytes / 1073741824ull,
                 (bytes % 1073741824ull) * 10ull / 1073741824ull);
    } else if (bytes >= 1048576ull) {
        snprintf(buf, n, "%llu.%llu MB", bytes / 1048576ull,
                 (bytes % 1048576ull) * 10ull / 1048576ull);
    } else if (bytes >= 1024ull) {
        snprintf(buf, n, "%llu.%llu KB", bytes / 1024ull,
                 (bytes % 1024ull) * 10ull / 1024ull);
    } else {
        snprintf(buf, n, "%llu B", bytes);
    }
}

static void fmt_mtime(char *buf, size_t n, long long t)
{
    time_t tt = (time_t)t;
    struct tm tmv;

    if (t <= 0) {
        str_copy(buf, n, "-");
        return;
    }
#if defined(_WIN32)
    if (localtime_s(&tmv, &tt) != 0) {
        str_copy(buf, n, "-");
        return;
    }
#else
    if (localtime_r(&tt, &tmv) == NULL) {
        str_copy(buf, n, "-");
        return;
    }
#endif
    snprintf(buf, n, "%04d-%02d-%02d %02d:%02d",
             tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
             tmv.tm_hour, tmv.tm_min);
}

static void perm_string(char *buf, size_t n, char kind, unsigned int mode)
{
    char type = '-';
    int i;

    if (n < 11) {
        if (n > 0) buf[0] = 0;
        return;
    }
    if (kind == 'd') type = 'd';
    else if (kind == 'l') type = 'l';
    else if (kind == 'c') type = 'c';
    else if (kind == 'b') type = 'b';
    buf[0] = type;
    for (i = 0; i < 9; i++) {
        int bit = 8 - i;
        char ch = '-';
        if (mode & (1u << bit))
            ch = (i % 3 == 0) ? 'r' : (i % 3 == 1) ? 'w' : 'x';
        buf[1 + i] = ch;
    }
    buf[10] = 0;
}

static int ext_is(const char *name, const char *ext)
{
    size_t nl = strlen(name), el = strlen(ext), i;

    if (nl < el) return 0;
    for (i = 0; i < el; i++) {
        char a = name[nl - el + i];
        char b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static int name_is_config(const char *name)
{
    static const char *names[] = {
        "motd", "fstab", "hostname", "passwd", "group", "profile",
        "inittab", "shadow", "issue", "os-release", "TZ", "mtab",
        "init", "default.script", "syslinux.cfg",
        NULL
    };
    int i;
    for (i = 0; names[i]; i++)
        if (strcmp(name, names[i]) == 0) return 1;
    return 0;
}

static const char *kind_label(const char *name, char kind, unsigned int mode)
{
    if (kind == 'd') return "Folder";
    if (kind == 'c') return "Character device";
    if (kind == 'b') return "Block device";
    if (kind == 'l') return "Symbolic link";
    if (ext_is(name, ".txt")) return "Text file";
    if (ext_is(name, ".md")) return "Markdown";
    if (ext_is(name, ".c")) return "C source";
    if (ext_is(name, ".h")) return "C header";
    if (ext_is(name, ".sh")) return "Shell script";
    if (ext_is(name, ".cfg") || ext_is(name, ".conf")) return "Configuration";
    if (ext_is(name, ".log")) return "Log file";
    if (ext_is(name, ".crt")) return "Certificate";
    if (ext_is(name, ".gz")) return "Archive";
    if (ext_is(name, ".png")) return "Image";
    if (ext_is(name, ".efi") || ext_is(name, ".c32") || ext_is(name, ".img"))
        return "Binary";
    if (name_is_config(name)) return "Text file";
    if (mode & 0111) return "Executable";
    return "File";
}

/* ---------------------------------------------------------------- */
/* drawing: document icon (drawn by hand, no toolkit helper)         */
/* ---------------------------------------------------------------- */
static int theme_is_light(void)
{
    return (((theme.panel >> 16) & 0xffu) > 128);
}

static unsigned int paper_col(void)
{
    return theme_is_light() ? RGB(253, 253, 255) : RGB(230, 234, 244);
}

static unsigned int paper_edge(void)
{
    return theme_is_light() ? RGB(190, 197, 210) : RGB(202, 209, 224);
}

static unsigned int paper_line(void)
{
    return theme_is_light() ? RGB(140, 148, 164) : RGB(132, 142, 164);
}

static unsigned int paper_fold(void)
{
    return theme_is_light() ? RGB(214, 220, 231) : RGB(176, 186, 206);
}

static void draw_doc_icon(Canvas *c, int x, int y, int size, int with_lines)
{
    int s = size;
    int px0, py0, pw, ph, fold, i;
    unsigned int paper = paper_col();
    unsigned int edge = paper_edge();
    unsigned int ink = paper_line();

    if (s < 10) s = 10;
    px0 = x + s / 5;
    py0 = y + s / 16;
    pw = s - s / 4;
    ph = s - s / 8;
    fold = s / 4;
    if (pw < 4) pw = 4;
    if (ph < 4) ph = 4;
    if (fold > pw / 2) fold = pw / 2;

    rect(c, px0, py0, pw, ph, paper);
    for (i = 0; i < fold; i++)
        hline(c, px0 + pw - fold + i, py0 + i, fold - i, paper_fold());
    frame(c, px0, py0, pw, ph, edge);

    if (with_lines && s >= 12) {
        int lx = px0 + s / 8;
        int lw = pw - s / 4;
        int ly = py0 + (ph * 42) / 100;
        int gap = s / 8;
        int total = (s >= 28) ? 3 : (s >= 16 ? 2 : 1);
        int k;
        if (gap < 2) gap = 2;
        for (k = 0; k < total; k++) {
            int ww = (total > 1 && k == total - 1) ? (lw * 2) / 3 : lw;
            hline(c, lx, ly + k * gap, ww, ink);
        }
    }
}

/* ---------------------------------------------------------------- */
/* drawing: toolbar navigation buttons                               */
/* ---------------------------------------------------------------- */
enum { NAV_BACK = 0, NAV_UP, NAV_HOME };

static void draw_nav_glyph(Canvas *c, int cx, int cy, int kind, unsigned int col)
{
    if (kind == NAV_BACK) {
        line(c, cx - 6, cy, cx + 6, cy, col);
        line(c, cx - 6, cy, cx, cy - 5, col);
        line(c, cx - 6, cy, cx, cy + 5, col);
    } else if (kind == NAV_UP) {
        line(c, cx, cy + 6, cx, cy - 6, col);
        line(c, cx, cy - 6, cx - 5, cy - 1, col);
        line(c, cx, cy - 6, cx + 5, cy - 1, col);
    } else {
        line(c, cx - 7, cy - 1, cx, cy - 7, col);
        line(c, cx, cy - 7, cx + 7, cy - 1, col);
        line(c, cx - 5, cy - 1, cx - 5, cy + 6, col);
        line(c, cx + 5, cy - 1, cx + 5, cy + 6, col);
        line(c, cx - 6, cy + 6, cx + 6, cy + 6, col);
        line(c, cx - 1, cy + 6, cx - 1, cy + 2, col);
        line(c, cx + 2, cy + 6, cx + 2, cy + 2, col);
        line(c, cx - 1, cy + 2, cx + 2, cy + 2, col);
    }
}

static void nav_button(Canvas *c, int x, int y, int w, int h, int kind,
                       const char *label, int hot, int pressed, int enabled)
{
    unsigned int bg;
    unsigned int border;
    unsigned int fg;
    int group_w, gx, gy, cx, cy;

    if (!enabled) {
        bg = theme.panel;
        border = theme.border;
        fg = theme.text_dim;
    } else if (pressed) {
        bg = theme.accent;
        border = theme.accent;
        fg = C_BLACK;
    } else if (hot) {
        bg = theme.bg;
        border = theme.accent;
        fg = theme.text;
    } else {
        bg = theme.panel;
        border = theme.border;
        fg = theme.text;
    }

    rect_round(c, x, y, w, h, 6, border);
    rect_round(c, x + 1, y + 1, w - 2, h - 2, 5, bg);

    group_w = 14 + 6 + text_w(label, 1);
    gx = x + (w - group_w) / 2;
    gy = y + (h - 16) / 2;
    cx = gx + 7;
    cy = y + h / 2;
    draw_nav_glyph(c, cx, cy, kind, fg);
    text(c, gx + 20, gy, label, fg, 1);
}

/* ---------------------------------------------------------------- */
/* state                                                             */
/* ---------------------------------------------------------------- */
typedef struct FsEnt {
    char name[NAME_LEN];
    unsigned long size;
    unsigned int mode;      /* permission bits                      */
    char kind;              /* 'd' dir, '-' file, 'l', 'c', 'b'     */
    long long mtime;
} FsEnt;

typedef struct Files {
    char cwd[PATH_LEN];
    FsEnt ent[MAX_ENTS];
    int n;
    int truncated;
    int load_error;
    int sel;
    int top_row;
    int cols, rows;             /* grid geometry of the last frame  */

    int hover;
    int hot_nav;
    int press_nav;
    int mx, my;
    unsigned last_click_ms;
    int last_click_idx;

    char hist[MAX_HIST][PATH_LEN];
    int hist_n;

    /* preview cache for the selected entry */
    int pv_sel;
    char pv_names[PV_CHILDREN][NAME_LEN];
    char pv_kinds[PV_CHILDREN];
    int pv_n;
    int pv_total;

    /* loaded text (preview or viewer) */
    char text[VIEW_BYTES + 1];
    int text_len;
    int text_read;
    int text_state;             /* 0 text, 1 binary, -1 unreadable */
    int line_off[VIEW_MAX_LINES + 1];
    int line_count;

    /* viewer */
    int view_mode;
    int view_top;
    char view_name[NAME_LEN];
    unsigned long view_size;

    /* system status */
    char host[64];
    unsigned long long disk_total;
    unsigned long long disk_free;
    unsigned disk_ms;
    unsigned download_generation;
    char launch_seen[PATH_LEN];

    char note[176];
    unsigned note_ms;
} Files;

/* ---------------------------------------------------------------- */
/* directory reading: device backend                                 */
/* ---------------------------------------------------------------- */
#ifndef HMH_HOST

static char kind_from_mode(unsigned int m)
{
    if (S_ISDIR(m)) return 'd';
    if (S_ISLNK(m)) return 'l';
    if (S_ISCHR(m)) return 'c';
    if (S_ISBLK(m)) return 'b';
    if (S_ISFIFO(m)) return 'p';
    if (S_ISSOCK(m)) return 's';
    return '-';
}

#endif /* !HMH_HOST */

/* ---------------------------------------------------------------- */
/* directory reading: host preview fake tree                         */
/* ---------------------------------------------------------------- */
#ifdef HMH_HOST

#define FT0 1795816800LL        /* 2026-11-27 22:00 UTC */
#define FTH (3600LL)
#define FTD (86400LL)

static const char F_MOTD[] =
    "\n"
    "  #   # #   # #   #\n"
    "  #   # ## ## #   #\n"
    "  ##### # # # #####\n"
    "  #   # #   # #   #\n"
    "  #   # #   # #   #\n"
    "\n"
    "  type  sysinfo  for system information\n"
    "  type  browser <url>  to browse the web\n";

static const char F_INIT[] =
    "#!/bin/sh\n"
    "# HMH OS - PID 1\n"
    "# Mount the pseudo filesystems and hand\n"
    "# control over to BusyBox init.\n"
    "\n"
    "PATH=/bin:/sbin:/usr/bin:/usr/sbin\n"
    "export PATH\n"
    "\n"
    "mkdir -p /proc /sys /dev /tmp /run 2>/dev/null\n"
    "\n"
    "mount -t proc     proc     /proc 2>/dev/null\n"
    "mount -t sysfs    sysfs    /sys  2>/dev/null\n"
    "mount -t devtmpfs devtmpfs /dev  2>/dev/null\n"
    "mount -t tmpfs    tmpfs    /tmp  2>/dev/null\n"
    "mount -t tmpfs    tmpfs    /run  2>/dev/null\n"
    "\n"
    "if [ -f /etc/hostname ]; then\n"
    "    hostname \"$(cat /etc/hostname)\"\n"
    "fi\n"
    "\n"
    "ENV=/etc/profile\n"
    "export ENV\n"
    "\n"
    "exec /bin/busybox init\n";

static const char F_FSTAB[] =
    "# HMH OS - /etc/fstab\n"
    "proc      /proc      proc      defaults   0 0\n"
    "sysfs     /sys       sysfs     defaults   0 0\n"
    "devtmpfs  /dev       devtmpfs  defaults   0 0\n"
    "devpts    /dev/pts   devpts    defaults   0 0\n"
    "tmpfs     /tmp       tmpfs     defaults   0 0\n"
    "tmpfs     /run       tmpfs     defaults   0 0\n";

static const char F_INITTAB[] =
    "# HMH OS - /etc/inittab\n"
    "# The GUI owns tty1, the serial port keeps a\n"
    "# plain shell for debugging.\n"
    "::sysinit:/etc/init.d/rcS\n"
    "tty1::respawn:/bin/hmh-gui\n"
    "ttyS0::respawn:-/bin/sh\n"
    "::ctrlaltdel:/sbin/reboot\n"
    "::shutdown:/bin/umount -a -r\n";

static const char F_ISSUE[] =
    "\n"
    "HMH OS 0.2 (preview console)\n"
    "\n";

static const char F_PROFILE[] =
    "# HMH OS - /etc/profile\n"
    "export PATH=/bin:/sbin:/usr/bin:/usr/sbin\n"
    "export PS1='\\u@\\h:\\w\\$ '\n"
    "export TERM=${TERM:-linux}\n"
    "export TZ=${TZ:-CST-8}\n"
    "export LANG=C\n"
    "umask 022\n";

static const char F_HOSTNAME[] = "hmh-os\n";

static const char F_PASSWD[] = "root:x:0:0:root:/root:/bin/sh\n";
static const char F_GROUP[] = "root:x:0:\n";
static const char F_SHADOW[] = "root:*:0:0:99999:7:::\n";
static const char F_TZ[] = "CST-8\n";

static const char F_RESOLV[] =
    "# HMH OS - /etc/resolv.conf\n"
    "nameserver 10.0.2.3\n"
    "nameserver 223.5.5.5\n";

static const char F_OSRELEASE[] =
    "NAME=\"HMH OS\"\n"
    "VERSION=\"0.2\"\n"
    "ID=hmhos\n"
    "PRETTY_NAME=\"HMH OS 0.2\"\n"
    "HOME_URL=\"https://example.local/hmh-os\"\n";

static const char F_RCS[] =
    "#!/bin/sh\n"
    "# HMH OS - /etc/init.d/rcS\n"
    "export PATH=/bin:/sbin:/usr/bin:/usr/sbin\n"
    "export HOME=/root\n"
    "export LANG=C\n"
    "\n"
    "printf '\\033[2J\\033[H'\n"
    "\n"
    "mount -a 2>/dev/null\n"
    "\n"
    "# persistent storage: the FAT32 boot partition\n"
    "mkdir -p /data\n"
    "mount -t vfat /dev/vda1 /data 2>/dev/null\n"
    "\n"
    "ifconfig lo 127.0.0.1 up\n"
    "ifconfig eth0 10.0.2.15 netmask 255.255.255.0 up\n"
    "udhcpc -i eth0 -q -n -t 3 >/dev/null 2>&1 &\n"
    "\n"
    "cat /etc/motd\n"
    "/bin/sysinfo\n"
    "\n"
    "date > /var/log/boot.log\n";

static const char F_DATA_README[] =
    "HMH OS 0.1 - this FAT partition is mounted at /data.\n"
    "Files here survive reboots.\n";

static const char F_NOTES[] =
    "HMH OS - project notes\n"
    "======================\n"
    "\n"
    "2026-11-20\n"
    "- Kernel 6.12.119 boots on\n"
    "  BIOS and UEFI.\n"
    "- The framebuffer GUI is\n"
    "  now the default on tty1.\n"
    "- Serial console still\n"
    "  gives a plain shell on\n"
    "  ttyS0 for debugging.\n"
    "\n"
    "2026-11-21\n"
    "- Static busybox build.\n"
    "- DHCP works under QEMU\n"
    "  with udhcpc.\n"
    "- /data is the FAT32\n"
    "  partition, it survives\n"
    "  reboots. Keep it tidy.\n"
    "\n"
    "2026-11-24\n"
    "- Wrote a small bitmap\n"
    "  font renderer: 8x16,\n"
    "  integer scaling only.\n"
    "- Added the window manager\n"
    "  and the task bar.\n"
    "\n"
    "2026-11-26\n"
    "- Calendar app: lunar\n"
    "  dates and solar terms.\n"
    "- Settings app reads live\n"
    "  values from /proc.\n"
    "\n"
    "2026-11-28\n"
    "- Files: icon grid plus\n"
    "  a preview pane.\n"
    "- Next: copy, rename and\n"
    "  a trash folder.\n"
    "- Remember: no threads,\n"
    "  no stdout in the GUI and\n"
    "  never crash on a bad\n"
    "  directory.\n";

static const char F_TODO[] =
    "TODO\n"
    "====\n"
    "\n"
    "- copy / move / rename in Files\n"
    "- mount points in the sidebar\n"
    "- drag and drop onto the desktop\n"
    "- a proper trash bin\n"
    "- BUG: long names clip in the grid\n";

static const char F_SYSLINUX[] =
    "DEFAULT hmh\n"
    "PROMPT 0\n"
    "TIMEOUT 30\n"
    "LABEL hmh\n"
    "  KERNEL /boot/bzImage\n"
    "  INITRD /boot/initramfs.cpio.gz\n"
    "  APPEND console=ttyS0,115200 console=tty0 quiet\n";

static const char F_DOC_README[] =
    "# Documents\n"
    "\n"
    "Notes about the HMH OS build.\n"
    "Everything here lives on the FAT32\n"
    "partition mounted at /data, so it\n"
    "survives a reboot.\n";

static const char F_IDEAS[] =
    "Ideas parking lot\n"
    "\n"
    "- A tiny text editor.\n"
    "- Show free space on the desktop.\n"
    "- Wallpaper picker in Settings.\n"
    "- Split the GUI into two windows.\n";

static const char F_KERNEL_NOTES[] =
    "Kernel notes\n"
    "============\n"
    "\n"
    "6.12.119, defconfig trimmed:\n"
    " - simplefb + efifb\n"
    " - evdev input\n"
    " - virtio + sata\n"
    " - no module support\n"
    "\n"
    "Boot args:\n"
    " console=ttyS0,115200\n"
    " console=tty0 quiet\n";

static const char F_HELLO[] =
    "#include <stdio.h>\n"
    "\n"
    "int main(void)\n"
    "{\n"
    "    printf(\"hello from HMH OS\\n\");\n"
    "    return 0;\n"
    "}\n";

static const char F_BUILD_SH[] =
    "#!/bin/sh\n"
    "# Build all HMH OS apps statically.\n"
    "set -e\n"
    "CC=gcc\n"
    "$CC -O2 -static -o hello hello.c\n"
    "echo \"built hello\"\n";

static const char F_MAKEFILE[] =
    "CC = gcc\n"
    "CFLAGS = -O2 -Wall -static\n"
    "\n"
    "all: hello\n"
    "\n"
    "hello: hello.c\n"
    "    $(CC) $(CFLAGS) -o $@ $<\n"
    "\n"
    "clean:\n"
    "    rm -f hello\n";

static const char F_BROWSER_LOG[] =
    "browser: GET http://example.local/ -> 200\n"
    "browser: GET http://example.local/docs -> 200\n"
    "browser: GET http://example.local/nope -> 404\n";

static const char F_CPUINFO[] =
    "processor       : 0\n"
    "vendor_id       : GenuineIntel\n"
    "model name      : Intel Core (QEMU)\n"
    "cpu MHz         : 2400.000\n"
    "flags           : fpu vme sse sse2\n"
    "bogomips        : 4800.00\n";

static const char F_MEMINFO[] =
    "MemTotal:        2097152 kB\n"
    "MemFree:         1363456 kB\n"
    "MemAvailable:    1469840 kB\n"
    "Buffers:           32768 kB\n"
    "Cached:           131072 kB\n";

static const char F_MOUNTS[] =
    "proc /proc proc rw 0 0\n"
    "sysfs /sys sysfs rw 0 0\n"
    "devtmpfs /dev devtmpfs rw 0 0\n"
    "tmpfs /tmp tmpfs rw 0 0\n"
    "/dev/vda1 /data vfat rw,noatime 0 0\n";

static const char F_UPTIME[] = "3412.47 12988.13\n";

static const char F_VERSION[] =
    "Linux version 6.12.119 (hmh@build)\n"
    "#1 SMP PREEMPT x86_64\n";

static const char F_NETDEV[] =
    "Inter-|   Receive\n"
    " face |bytes    packets\n"
    "    lo:    1024      12\n"
    "  eth0:  482133     421\n";

static const char F_NETROUTE[] =
    "Iface Destination Gateway\n"
    "eth0  00000000    0A000202\n";

static const char F_BOOTLOG[] = "Sat Nov 28 09:40:12 CST 2026\n";

static const char F_MESSAGES[] =
    "kernel: HMH OS 6.12.119 booting\n"
    "kernel: simplefb: framebuffer 1280x800\n"
    "kernel: virtio_blk: vda1\n"
    "rcS: /data mounted\n"
    "hmh-gui: window manager started\n";

typedef struct FakeEnt {
    const char *dir;        /* parent path, "" for the root        */
    const char *name;
    char kind;
    unsigned int mode;
    unsigned long size;
    long long mtime;
    const char *content;    /* NULL = not previewable as text      */
} FakeEnt;

static const FakeEnt g_fake[] = {
    /* ---- / ---------------------------------------------------- */
    { "", "bin",   'd', 0755,     4096, FT0 - 72 * FTD, NULL },
    { "", "data",  'd', 0755,     4096, FT0 -  2 * FTD, NULL },
    { "", "dev",   'd', 0755,     4096, FT0 - 10 * FTD, NULL },
    { "", "etc",   'd', 0755,     4096, FT0 -  3 * FTD, NULL },
    { "", "mnt",   'd', 0755,     4096, FT0 - 72 * FTD, NULL },
    { "", "proc",  'd', 0555,     4096, FT0 -  1 * FTD, NULL },
    { "", "root",  'd', 0700,     4096, FT0 - 30 * FTD, NULL },
    { "", "run",   'd', 0755,     4096, FT0,            NULL },
    { "", "sbin",  'd', 0755,     4096, FT0 - 72 * FTD, NULL },
    { "", "sys",   'd', 0555,     4096, FT0 -  1 * FTD, NULL },
    { "", "tmp",   'd', 01777,    4096, FT0,            NULL },
    { "", "usr",   'd', 0755,     4096, FT0 - 72 * FTD, NULL },
    { "", "var",   'd', 0755,     4096, FT0 -  5 * FTD, NULL },
    { "", "init",  '-', 0755,      932, FT0 - 30 * FTD, F_INIT },

    /* ---- /bin ------------------------------------------------- */
    { "/bin", "browser",  '-', 0755, 1206080, FT0 - 72 * FTD, NULL },
    { "/bin", "busybox",  '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "cat",      '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "chmod",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "cp",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "date",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "df",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "dmesg",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "echo",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "free",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "grep",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "gzip",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "hmh-gui",  '-', 0755, 1385376, FT0 -  1 * FTH, NULL },
    { "/bin", "ifconfig", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "ip",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "less",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "ln",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "ls",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "mkdir",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "more",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "mount",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "mv",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "ping",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "ps",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "rm",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "sed",      '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "sh",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "sleep",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "sysinfo",  '-', 0755,    1749, FT0 - 72 * FTD, NULL },
    { "/bin", "tar",      '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "top",      '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "touch",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "umount",   '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "vi",       '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/bin", "wget",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },

    /* ---- /data ------------------------------------------------ */
    { "/data", "boot",         'd', 0755,     4096, FT0 -  2 * FTD, NULL },
    { "/data", "Documents",    'd', 0755,     4096, FT0 -  1 * FTD, NULL },
    { "/data", "Downloads",    'd', 0755,     4096, FT0 -  4 * FTD, NULL },
    { "/data", "EFI",          'd', 0755,     4096, FT0 -  2 * FTD, NULL },
    { "/data", "ldlinux.c32",  '-', 0644,    16908, FT0 -  2 * FTD, NULL },
    { "/data", "notes.txt",    '-', 0644,     1184, FT0 -  3 * FTH, F_NOTES },
    { "/data", "README.TXT",   '-', 0644,       84, FT0 -  2 * FTD, F_DATA_README },
    { "/data", "syslinux.cfg", '-', 0644,      212, FT0 -  2 * FTD, F_SYSLINUX },
    { "/data", "todo.txt",     '-', 0644,      218, FT0 - 26 * FTH, F_TODO },

    /* ---- /data/boot ------------------------------------------- */
    { "/data/boot", "bzImage",             '-', 0755, 10151424, FT0 - 2 * FTD, NULL },
    { "/data/boot", "initramfs.cpio.gz",   '-', 0644,  1971179, FT0 - 2 * FTD, NULL },

    /* ---- /data/Documents -------------------------------------- */
    { "/data/Documents", "Projects",         'd', 0755, 4096, FT0 - 3 * FTD, NULL },
    { "/data/Documents", "README.md",        '-', 0644,  178, FT0 - 2 * FTD, F_DOC_README },
    { "/data/Documents", "ideas.txt",        '-', 0644,  182, FT0 - 2 * FTD, F_IDEAS },
    { "/data/Documents", "kernel-notes.md",  '-', 0644,  236, FT0 - 1 * FTD, F_KERNEL_NOTES },

    /* ---- /data/Documents/Projects ----------------------------- */
    { "/data/Documents/Projects", "Makefile", '-', 0644,  124, FT0 - 1 * FTD, F_MAKEFILE },
    { "/data/Documents/Projects", "build.sh", '-', 0755,  132, FT0 - 1 * FTD, F_BUILD_SH },
    { "/data/Documents/Projects", "hello.c",  '-', 0644,   96, FT0 - 1 * FTD, F_HELLO },
    { "/data/Documents/Projects", "hello",    '-', 0755, 18432, FT0 - 1 * FTD, NULL },

    /* ---- /data/Downloads -------------------------------------- */
    { "/data/Downloads", "browser-logs.txt",   '-', 0644,   168, FT0 - 6 * FTH, F_BROWSER_LOG },
    { "/data/Downloads", "hmh-wallpaper.png",  '-', 0644, 245700, FT0 - 4 * FTD, NULL },

    /* ---- /data/EFI -------------------------------------------- */
    { "/data/EFI", "BOOT", 'd', 0755, 4096, FT0 - 2 * FTD, NULL },
    { "/data/EFI/BOOT", "BOOTX64.EFI", '-', 0755, 421888, FT0 - 2 * FTD, NULL },

    /* ---- /dev ------------------------------------------------- */
    { "/dev", "console",  'c', 0600, 0, FT0, NULL },
    { "/dev", "fb0",      'c', 0660, 0, FT0, NULL },
    { "/dev", "input",    'd', 0755, 0, FT0, NULL },
    { "/dev", "kmsg",     'c', 0600, 0, FT0, NULL },
    { "/dev", "null",     'c', 0666, 0, FT0, NULL },
    { "/dev", "random",   'c', 0666, 0, FT0, NULL },
    { "/dev", "tty",      'c', 0666, 0, FT0, NULL },
    { "/dev", "tty0",     'c', 0620, 0, FT0, NULL },
    { "/dev", "tty1",     'c', 0620, 0, FT0, NULL },
    { "/dev", "urandom",  'c', 0666, 0, FT0, NULL },
    { "/dev", "zero",     'c', 0666, 0, FT0, NULL },
    { "/dev/input", "event0", 'c', 0600, 0, FT0, NULL },
    { "/dev/input", "event1", 'c', 0600, 0, FT0, NULL },
    { "/dev/input", "mice",   'c', 0600, 0, FT0, NULL },

    /* ---- /etc ------------------------------------------------- */
    { "/etc", "init.d",     'd', 0755, 4096, FT0 - 30 * FTD, NULL },
    { "/etc", "ssl",        'd', 0755, 4096, FT0 - 30 * FTD, NULL },
    { "/etc", "TZ",         '-', 0644,    6, FT0 - 30 * FTD, F_TZ },
    { "/etc", "fstab",      '-', 0644,  298, FT0 - 30 * FTD, F_FSTAB },
    { "/etc", "group",      '-', 0644,   10, FT0 - 30 * FTD, F_GROUP },
    { "/etc", "hostname",   '-', 0644,    7, FT0 - 30 * FTD, F_HOSTNAME },
    { "/etc", "inittab",    '-', 0644,  320, FT0 - 30 * FTD, F_INITTAB },
    { "/etc", "issue",      '-', 0644,   21, FT0 - 30 * FTD, F_ISSUE },
    { "/etc", "motd",       '-', 0644,  183, FT0 - 30 * FTD, F_MOTD },
    { "/etc", "mtab",       'l', 0777,    0, FT0,            NULL },
    { "/etc", "os-release", '-', 0644,  137, FT0 - 30 * FTD, F_OSRELEASE },
    { "/etc", "passwd",     '-', 0644,   30, FT0 - 30 * FTD, F_PASSWD },
    { "/etc", "profile",    '-', 0644,  165, FT0 - 30 * FTD, F_PROFILE },
    { "/etc", "resolv.conf",'-', 0644,  143, FT0 - 30 * FTD, F_RESOLV },
    { "/etc", "shadow",     '-', 0600,   22, FT0 - 30 * FTD, F_SHADOW },
    { "/etc/init.d", "rcS", '-', 0755, 1672, FT0 - 30 * FTD, F_RCS },
    { "/etc/ssl", "certs", 'd', 0755, 4096, FT0 - 30 * FTD, NULL },
    { "/etc/ssl/certs", "ca-certificates.crt", '-', 0644, 178791, FT0 - 30 * FTD, NULL },

    /* ---- /proc ------------------------------------------------ */
    { "/proc", "cpuinfo", '-', 0444, 0, FT0, F_CPUINFO },
    { "/proc", "meminfo", '-', 0444, 0, FT0, F_MEMINFO },
    { "/proc", "mounts",  '-', 0444, 0, FT0, F_MOUNTS },
    { "/proc", "net",     'd', 0555, 0, FT0, NULL },
    { "/proc", "self",    'd', 0555, 0, FT0, NULL },
    { "/proc", "uptime",  '-', 0444, 0, FT0, F_UPTIME },
    { "/proc", "version", '-', 0444, 0, FT0, F_VERSION },
    { "/proc/net", "dev",   '-', 0444, 0, FT0, F_NETDEV },
    { "/proc/net", "route", '-', 0444, 0, FT0, F_NETROUTE },

    /* ---- /sbin ------------------------------------------------ */
    { "/sbin", "fdisk",     '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/sbin", "halt",      '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/sbin", "mkfs.ext4", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/sbin", "reboot",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/sbin", "sysctl",    '-', 0755, 1181592, FT0 - 72 * FTD, NULL },

    /* ---- /sys ------------------------------------------------- */
    { "/sys", "class",  'd', 0555, 0, FT0, NULL },
    { "/sys", "kernel", 'd', 0555, 0, FT0, NULL },
    { "/sys/class", "net", 'd', 0555, 0, FT0, NULL },
    { "/sys/class/net", "eth0", 'd', 0555, 0, FT0, NULL },
    { "/sys/class/net", "lo",   'd', 0555, 0, FT0, NULL },

    /* ---- /usr ------------------------------------------------- */
    { "/usr", "bin",   'd', 0755, 4096, FT0 - 72 * FTD, NULL },
    { "/usr", "sbin",  'd', 0755, 4096, FT0 - 72 * FTD, NULL },
    { "/usr", "share", 'd', 0755, 4096, FT0 - 72 * FTD, NULL },
    { "/usr/bin", "awk",  '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/bin", "cut",  '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/bin", "head", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/bin", "sort", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/bin", "tail", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/bin", "wc",   '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/sbin", "sysctl", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/sbin", "udhcpc", '-', 0755, 1181592, FT0 - 72 * FTD, NULL },
    { "/usr/share", "udhcpc", 'd', 0755, 4096, FT0 - 72 * FTD, NULL },
    { "/usr/share/udhcpc", "default.script", '-', 0755, 778, FT0 - 72 * FTD, NULL },

    /* ---- /var ------------------------------------------------- */
    { "/var", "log", 'd', 0755, 4096, FT0 - 5 * FTD, NULL },
    { "/var", "tmp", 'd', 01777, 4096, FT0, NULL },
    { "/var/log", "boot.log", '-', 0644,  27, FT0, F_BOOTLOG },
    { "/var/log", "messages", '-', 0644, 186, FT0, F_MESSAGES }
};

#define FAKE_COUNT ((int)(sizeof g_fake / sizeof g_fake[0]))

static int fake_find(const char *path)
{
    int i;
    char full[PATH_LEN];

    if (!path || path[0] != '/') return -1;
    if (strcmp(path, "/") == 0) return -2;
    for (i = 0; i < FAKE_COUNT; i++) {
        path_join(full, sizeof full, g_fake[i].dir, g_fake[i].name);
        if (strcmp(full, path) == 0) return i;
    }
    return -1;
}

static int fake_is_dir(const char *path)
{
    int idx;
    if (!path) return 0;
    if (strcmp(path, "/") == 0) return 1;
    idx = fake_find(path);
    return idx >= 0 && g_fake[idx].kind == 'd';
}

#endif /* HMH_HOST */

/* ---------------------------------------------------------------- */
/* filesystem abstraction                                            */
/* ---------------------------------------------------------------- */
static void ent_fill(FsEnt *e, const char *name, char kind, unsigned int mode,
                     unsigned long size, long long mtime)
{
    copy_name(e->name, name);
    e->kind = kind;
    e->mode = mode & 07777u;
    e->size = size;
    e->mtime = mtime;
}

static int name_cmp(const char *a, const char *b)
{
    size_t i = 0;
    for (;;) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        int la = tolower(ca);
        int lb = tolower(cb);
        if (la != lb) return la < lb ? -1 : 1;
        if (!ca) return 0;
        i++;
    }
}

static int ent_cmp(const void *pa, const void *pb)
{
    const FsEnt *a = (const FsEnt *)pa;
    const FsEnt *b = (const FsEnt *)pb;
    int ad = (a->kind == 'd');
    int bd = (b->kind == 'd');

    if (ad != bd) return ad ? -1 : 1;
    return name_cmp(a->name, b->name);
}

static int fs_probe_dir(const char *path)
{
#ifdef HMH_HOST
    return fake_is_dir(path);
#else
    DIR *d;
    if (!path || path[0] != '/') return 0;
    d = opendir(path);
    if (!d) return 0;
    closedir(d);
    return 1;
#endif
}

static int fs_load(Files *s, const char *path)
{
    s->n = 0;
    s->truncated = 0;

#ifdef HMH_HOST
    {
        const char *parent = (strcmp(path, "/") == 0) ? "" : path;
        int i;
        for (i = 0; i < FAKE_COUNT; i++) {
            const FakeEnt *f = &g_fake[i];
            if (strcmp(f->dir, parent) != 0) continue;
            if (s->n >= MAX_ENTS) {
                s->truncated = 1;
                break;
            }
            ent_fill(&s->ent[s->n], f->name, f->kind, f->mode, f->size, f->mtime);
            s->n++;
        }
    }
#else
    {
        DIR *d = opendir(path);
        struct dirent *de;
        if (!d) return -1;
        while ((de = readdir(d)) != NULL) {
            struct stat st;
            char full[PATH_LEN];
            if (!de->d_name[0] || (!strcmp(path,"/data/Downloads") && !strcmp(de->d_name,".partial"))) continue;
            if (de->d_name[0] == '.' &&
                (de->d_name[1] == 0 || (de->d_name[1] == '.' && de->d_name[2] == 0)))
                continue;
            if (s->n >= MAX_ENTS) {
                s->truncated = 1;
                break;
            }
            path_join(full, sizeof full, path, de->d_name);
            if (stat(full, &st) != 0) continue;
            ent_fill(&s->ent[s->n], de->d_name, kind_from_mode((unsigned int)st.st_mode),
                     (unsigned int)(st.st_mode & 07777u),
                     (unsigned long)st.st_size, (long long)st.st_mtime);
            s->n++;
        }
        closedir(d);
    }
#endif

    if (s->n > 1) qsort(s->ent, (size_t)s->n, sizeof s->ent[0], ent_cmp);
    return 0;
}

/* keep the first `cap` children (folders first, alphabetical) */
static int list_cmp(const char *an, char ak, const char *bn, char bk)
{
    int ad = (ak == 'd');
    int bd = (bk == 'd');
    if (ad != bd) return ad ? -1 : 1;
    return name_cmp(an, bn);
}

static void list_insert(char names[][NAME_LEN], char kinds[], int *stored, int cap,
                        const char *name, char kind)
{
    char tmpn[NAME_LEN];
    char tmpk;
    int pos;

    if (cap <= 0) return;
    if (*stored < cap) {
        copy_name(names[*stored], name);
        kinds[*stored] = kind;
        (*stored)++;
        pos = *stored - 1;
    } else {
        if (list_cmp(name, kind, names[cap - 1], kinds[cap - 1]) >= 0) return;
        copy_name(names[cap - 1], name);
        kinds[cap - 1] = kind;
        pos = cap - 1;
    }
    copy_name(tmpn, names[pos]);
    tmpk = kinds[pos];
    while (pos > 0 && list_cmp(tmpn, tmpk, names[pos - 1], kinds[pos - 1]) < 0) {
        copy_name(names[pos], names[pos - 1]);
        kinds[pos] = kinds[pos - 1];
        pos--;
    }
    copy_name(names[pos], tmpn);
    kinds[pos] = tmpk;
}

static int fs_children(const char *path, char names[][NAME_LEN], char kinds[],
                       int cap, int *out_n)
{
    int total = 0, stored = 0;

    *out_n = 0;
#ifdef HMH_HOST
    {
        const char *parent = (strcmp(path, "/") == 0) ? "" : path;
        int i;
        for (i = 0; i < FAKE_COUNT; i++) {
            if (strcmp(g_fake[i].dir, parent) != 0) continue;
            total++;
            list_insert(names, kinds, &stored, cap, g_fake[i].name, g_fake[i].kind);
        }
    }
#else
    {
        DIR *d = opendir(path);
        struct dirent *de;
        if (d) {
            while ((de = readdir(d)) != NULL) {
                char full[PATH_LEN];
                struct stat st;
                char kind;
                if (!de->d_name[0] || (!strcmp(path,"/data/Downloads") && !strcmp(de->d_name,".partial"))) continue;
                if (de->d_name[0] == '.' &&
                    (de->d_name[1] == 0 ||
                     (de->d_name[1] == '.' && de->d_name[2] == 0)))
                    continue;
                total++;
                path_join(full, sizeof full, path, de->d_name);
                kind = '-';
                if (stat(full, &st) == 0)
                    kind = kind_from_mode((unsigned int)st.st_mode);
                list_insert(names, kinds, &stored, cap, de->d_name, kind);
            }
            closedir(d);
        }
    }
#endif
    *out_n = stored;
    return total;
}

static int sanitize_text(Files *s, size_t len)
{
    size_t i, o = 0;
    int bad = 0;

    if (len > VIEW_BYTES) len = VIEW_BYTES;
    for (i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s->text[i];
        if (ch == 0) { s->text_state = 1; s->text_len = 0; return 1; }
        if ((ch < 32 && ch != '\n' && ch != '\r' && ch != '\t') || ch >= 127) {
            if (++bad > 24) { s->text_state = 1; s->text_len = 0; return 1; }
        }
    }
    for (i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s->text[i];
        if (ch == '\r') continue;
        if (ch == '\t') { s->text[o++] = ' '; continue; }
        if (ch == '\n') { s->text[o++] = '\n'; continue; }
        if (ch >= 32 && ch < 127) s->text[o++] = (char)ch;
        else s->text[o++] = '.';
    }
    s->text[o] = 0;
    s->text_len = (int)o;
    s->text_state = 0;
    return 0;
}

static void split_lines(Files *s)
{
    int i;

    s->line_count = 0;
    if (s->text_len <= 0) return;
    s->line_off[0] = 0;
    s->line_count = 1;
    for (i = 0; i < s->text_len; i++) {
        if (s->text[i] == '\n' && i + 1 < s->text_len) {
            if (s->line_count >= VIEW_MAX_LINES) { s->line_count = VIEW_MAX_LINES; break; }
            s->line_off[s->line_count] = i + 1;
            s->line_count++;
        }
    }
}

static int fs_read_text(Files *s, const char *path, int maxbytes)
{
    size_t got = 0;

    s->text_len = 0;
    s->text_read = 0;
    s->line_count = 0;
    s->text_state = -1;
    if (maxbytes > VIEW_BYTES) maxbytes = VIEW_BYTES;

#ifdef HMH_HOST
    {
        int idx = fake_find(path);
        const char *content;
        if (idx < 0) return -1;
        content = g_fake[idx].content;
        if (!content) {
            s->text_state = 1;
            return 1;
        }
        got = strlen(content);
        if (got > (size_t)maxbytes) got = (size_t)maxbytes;
        memcpy(s->text, content, got);
    }
#else
    {
        struct stat st;
        int fd;
        ssize_t n;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
        /* O_NONBLOCK: a FIFO or a pseudo file such as /proc/kmsg must
         * never block the whole GUI while it is being previewed. */
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) return -1;
        while (got < (size_t)maxbytes) {
            n = read(fd, s->text + got, (size_t)maxbytes - got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        close(fd);
    }
#endif

    s->text_read = (int)got;
    s->text[got] = 0;
    if (sanitize_text(s, got) != 0) return 1;
    split_lines(s);
    return 0;
}

static void disk_refresh(Files *s)
{
#ifdef HMH_HOST
    s->disk_total = 16384ull * 1048576ull;
    s->disk_free = 10342ull * 1048576ull;
#else
    struct statvfs vfs;
    if (statvfs("/data", &vfs) != 0) {
        if (statvfs("/", &vfs) != 0) {
            s->disk_total = 0;
            s->disk_free = 0;
            return;
        }
    }
    s->disk_total = (unsigned long long)vfs.f_blocks * (unsigned long long)vfs.f_frsize;
    s->disk_free = (unsigned long long)vfs.f_bavail * (unsigned long long)vfs.f_frsize;
    if (s->disk_free > s->disk_total) s->disk_free = s->disk_total;
#endif
}

/* ---------------------------------------------------------------- */
/* layout                                                            */
/* ---------------------------------------------------------------- */
typedef struct Ui {
    int w, h;

    int tb_h;
    int nav_y, nav_h;
    int back_x, back_w;
    int up_x, up_w;
    int home_x, home_w;
    int path_x, path_y, path_w, path_h;

    int main_y, main_h;

    int grid_x, grid_y, grid_w, grid_h;
    int inner_x, inner_y, inner_w, inner_h;
    int cols, rows, off_x;

    int pv_x, pv_y, pv_w, pv_h;

    int status_y, status_h;

    int view_card_x, view_card_y, view_card_w, view_card_h;
    int view_rows, view_gutter, view_text_x;
} Ui;

static void layout(Ui *u)
{
    int w = wm_client_width();
    int h = wm_client_height();

    memset(u, 0, sizeof *u);
    if (w < 480) w = 480;
    if (h < 320) h = 320;
    u->w = w;
    u->h = h;

    u->tb_h = TB_H;
    u->nav_h = 30;
    u->nav_y = (u->tb_h - u->nav_h) / 2;
    u->back_w = 78;
    u->up_w = 58;
    u->home_w = 78;
    u->back_x = PAD_X;
    u->up_x = u->back_x + u->back_w + 6;
    u->home_x = w - PAD_X - u->home_w;
    u->path_x = u->up_x + u->up_w + 8;
    u->path_y = (u->tb_h - 32) / 2;
    u->path_h = 32;
    u->path_w = u->home_x - 10 - u->path_x;
    if (u->path_w < 90) u->path_w = 90;

    u->status_h = STATUS_H;
    u->status_y = h - STATUS_H;
    u->main_y = u->tb_h + GAP;
    u->main_h = u->status_y - GAP - u->main_y;
    if (u->main_h < 160) u->main_h = 160;

    u->pv_w = (w * 31) / 100;
    if (u->pv_w < PV_MIN) u->pv_w = PV_MIN;
    if (u->pv_w > PV_MAX) u->pv_w = PV_MAX;
    if (u->pv_w > w / 2) u->pv_w = w / 2;

    u->grid_x = PAD_X;
    u->grid_y = u->main_y;
    u->grid_h = u->main_h;
    u->grid_w = w - 2 * PAD_X - GAP - u->pv_w;
    if (u->grid_w < 200) {
        u->grid_w = 200;
        u->pv_w = w - 2 * PAD_X - GAP - u->grid_w;
        if (u->pv_w < 160) u->pv_w = 160;
    }

    u->pv_x = u->grid_x + u->grid_w + GAP;
    u->pv_y = u->main_y;
    u->pv_h = u->main_h;

    u->inner_x = u->grid_x + GRID_PAD;
    u->inner_y = u->grid_y + GRID_PAD;
    u->inner_w = u->grid_w - 2 * GRID_PAD;
    u->inner_h = u->grid_h - 2 * GRID_PAD;

    u->cols = (u->inner_w + TILE_GAP_X) / (TILE_W + TILE_GAP_X);
    if (u->cols < 1) u->cols = 1;
    u->off_x = (u->inner_w - (u->cols * TILE_W + (u->cols - 1) * TILE_GAP_X)) / 2;
    if (u->off_x < 0) u->off_x = 0;
    u->rows = u->inner_h / TILE_PITCH_Y;
    if (u->rows < 1) u->rows = 1;

    u->view_card_x = PAD_X;
    u->view_card_y = u->tb_h + GAP;
    u->view_card_w = w - 2 * PAD_X;
    u->view_card_h = (h - STATUS_H) - GAP - u->view_card_y;
    if (u->view_card_h < 120) u->view_card_h = 120;
    u->view_gutter = 40;
    u->view_text_x = u->view_card_x + 18 + u->view_gutter + 10;
    u->view_rows = (u->view_card_h - 20) / VIEW_LINE_H;
    if (u->view_rows < 1) u->view_rows = 1;
}

/* ---------------------------------------------------------------- */
/* preview / selection state                                         */
/* ---------------------------------------------------------------- */
static void notify(App *a, const char *fmt, ...)
{
    Files *s = (Files *)a->state;
    va_list ap;

    if (!s) return;
    va_start(ap, fmt);
    vsnprintf(s->note, sizeof s->note, fmt, ap);
    va_end(ap);
    s->note_ms = 0;
    wm_invalidate();
}

static void refresh_preview(Files *s)
{
    char path[PATH_LEN];

    s->pv_sel = s->sel;
    s->pv_n = 0;
    s->pv_total = 0;
    s->text_state = -1;
    s->text_len = 0;
    s->text_read = 0;
    s->line_count = 0;

    if (s->sel < 0 || s->sel >= s->n) return;

    path_join(path, sizeof path, s->cwd, s->ent[s->sel].name);
    if (s->ent[s->sel].kind == 'd') {
        s->pv_total = fs_children(path, s->pv_names, s->pv_kinds, PV_CHILDREN, &s->pv_n);
    } else {
        fs_read_text(s, path, PREVIEW_BYTES);
    }
}

static void set_sel(App *a, int idx)
{
    Files *s = (Files *)a->state;

    if (s->n <= 0) {
        s->sel = -1;
        refresh_preview(s);
        return;
    }
    if (idx < 0) idx = 0;
    if (idx >= s->n) idx = s->n - 1;
    if (idx == s->sel && s->pv_sel == s->sel) return;
    s->sel = idx;
    refresh_preview(s);
    a->dirty = 1;
    wm_invalidate();
}

/* ---------------------------------------------------------------- */
/* navigation                                                        */
/* ---------------------------------------------------------------- */
static void push_hist(Files *s, const char *path)
{
    int i;

    if (s->hist_n >= MAX_HIST) {
        for (i = 1; i < MAX_HIST; i++)
            str_copy(s->hist[i - 1], sizeof s->hist[0], s->hist[i]);
        s->hist_n = MAX_HIST - 1;
    }
    str_copy(s->hist[s->hist_n], sizeof s->hist[0], path);
    s->hist_n++;
}

static void nav_to(App *a, const char *path, int push)
{
    Files *s = (Files *)a->state;
    char norm[PATH_LEN];

    path_normalize(path, norm, sizeof norm);
    if (s->cwd[0] && strcmp(norm, s->cwd) == 0) {
        wm_invalidate();
        return;
    }
    if (!fs_probe_dir(norm)) {
        notify(a, "Cannot open %.120s - permission denied", norm);
        return;
    }
    if (push && s->cwd[0]) push_hist(s, s->cwd);
    str_copy(s->cwd, sizeof s->cwd, norm);
    s->sel = -1;
    s->top_row = 0;
    s->hover = -1;
    if (fs_load(s, s->cwd) != 0) {
        s->load_error = 1;
        s->n = 0;
    } else {
        s->load_error = 0;
    }
    if (s->n > 0) s->sel = 0;
    refresh_preview(s);
    a->dirty = 1;
    wm_invalidate();
}

static void go_back(App *a)
{
    Files *s = (Files *)a->state;
    char target[PATH_LEN];

    while (s->hist_n > 0) {
        s->hist_n--;
        str_copy(target, sizeof target, s->hist[s->hist_n]);
        if (fs_probe_dir(target)) {
            nav_to(a, target, 0);
            return;
        }
    }
    notify(a, "No previous folder");
}

static void go_up(App *a)
{
    Files *s = (Files *)a->state;
    char parent[PATH_LEN];

    if (strcmp(s->cwd, "/") == 0) return;
    path_parent(s->cwd, parent, sizeof parent);
    nav_to(a, parent, 1);
}

static void go_home(App *a)
{
    nav_to(a, "/", 1);
}

static void reload_dir(App *a)
{
    Files *s = (Files *)a->state;
    int keep = s->sel;
    s->sel = -1;
    if (fs_load(s, s->cwd) != 0) {
        s->load_error = 1;
        s->n = 0;
    } else {
        s->load_error = 0;
    }
    s->sel = (s->n > 0) ? (keep < s->n ? keep : s->n - 1) : -1;
    refresh_preview(s);
    a->dirty = 1;
    wm_invalidate();
}

/* ---------------------------------------------------------------- */
/* viewer                                                            */
/* ---------------------------------------------------------------- */
static void open_viewer(App *a, int idx)
{
    Files *s = (Files *)a->state;
    char path[PATH_LEN];
    const FsEnt *e;

    if (idx < 0 || idx >= s->n) return;
    e = &s->ent[idx];
    path_join(path, sizeof path, s->cwd, e->name);

    s->view_mode = 1;
    s->view_top = 0;
    s->view_size = e->size;
    str_copy(s->view_name, sizeof s->view_name, e->name);
    fs_read_text(s, path, VIEW_BYTES);
    a->dirty = 1;
    wm_invalidate();
}

static void close_viewer(App *a)
{
    Files *s = (Files *)a->state;

    s->view_mode = 0;
    s->view_top = 0;
    refresh_preview(s);
    a->dirty = 1;
    wm_invalidate();
}

static int name_ends_with_ci(const char *s, const char *suffix)
{
    size_t ls = strlen(s), lf = strlen(suffix);
    size_t i;

    if (lf > ls) return 0;
    for (i = 0; i < lf; i++) {
        char a = s[ls - lf + i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (a != suffix[i]) return 0;
    }
    return 1;
}

static void open_selected(App *a)
{
    Files *s = (Files *)a->state;
    char path[PATH_LEN];

    if (s->sel < 0 || s->sel >= s->n) return;
    if (s->ent[s->sel].kind == 'd') {
        path_join(path, sizeof path, s->cwd, s->ent[s->sel].name);
        nav_to(a, path, 1);
    } else if ((!strcmp(s->cwd,"/data/Documents") || !strncmp(s->cwd,"/data/Documents/",16) ||
                !strcmp(s->cwd,"/data/Downloads") || !strncmp(s->cwd,"/data/Downloads/",16)) &&
               (name_ends_with_ci(s->ent[s->sel].name,".odt") ||
                name_ends_with_ci(s->ent[s->sel].name,".docx") ||
                name_ends_with_ci(s->ent[s->sel].name,".doc") ||
                name_ends_with_ci(s->ent[s->sel].name,".ods") ||
                name_ends_with_ci(s->ent[s->sel].name,".xlsx") ||
                name_ends_with_ci(s->ent[s->sel].name,".xls") ||
                name_ends_with_ci(s->ent[s->sel].name,".odp") ||
                name_ends_with_ci(s->ent[s->sel].name,".pptx") ||
                name_ends_with_ci(s->ent[s->sel].name,".ppt") ||
                (!strcmp(s->cwd,"/data/Downloads") && name_ends_with_ci(s->ent[s->sel].name,".apk")))) {
        path_join(path, sizeof path, s->cwd, s->ent[s->sel].name);
        wm_open_arg("apps",path);
    } else if (name_ends_with_ci(s->ent[s->sel].name, ".md") ||
               name_ends_with_ci(s->ent[s->sel].name, ".markdown")) {
        /* markdown goes to the dedicated Reader app */
        path_join(path, sizeof path, s->cwd, s->ent[s->sel].name);
        wm_open_arg("reader", path);
#ifdef HMH_WAVE
    } else if ((!strncmp(s->cwd,"/data/",6) || !strcmp(s->cwd,"/data")) &&
               (wave_kind(s->ent[s->sel].name)!=W_PAGE ||
                name_ends_with_ci(s->ent[s->sel].name,".svg") ||
                name_ends_with_ci(s->ent[s->sel].name,".html") ||
                name_ends_with_ci(s->ent[s->sel].name,".htm"))) {
        path_join(path, sizeof path, s->cwd, s->ent[s->sel].name);
        wm_open_arg("wave", path);
#endif
    } else {
        open_viewer(a, s->sel);
    }
}

static void copy_line(Files *s, int idx, char *buf, size_t bufsz, int maxchars)
{
    int start, end, len, i;

    if (idx < 0 || idx >= s->line_count || bufsz == 0) {
        if (bufsz > 0) buf[0] = 0;
        return;
    }
    start = s->line_off[idx];
    end = (idx + 1 < s->line_count) ? s->line_off[idx + 1] - 1 : s->text_len;
    if (start < 0) start = 0;
    if (end < start) end = start;
    if (end > s->text_len) end = s->text_len;
    len = end - start;
    if (len > maxchars) len = maxchars;
    if (len > (int)bufsz - 1) len = (int)bufsz - 1;
    for (i = 0; i < len; i++) {
        char ch = s->text[start + i];
        if (ch == '\n') break;
        buf[i] = ch;
    }
    buf[i] = 0;
}

static void view_scroll(App *a, const Ui *u, int delta)
{
    Files *s = (Files *)a->state;
    int maxtop = s->line_count - u->view_rows;

    if (maxtop < 0) maxtop = 0;
    s->view_top += delta;
    if (s->view_top < 0) s->view_top = 0;
    if (s->view_top > maxtop) s->view_top = maxtop;
    a->dirty = 1;
    wm_invalidate();
}

/* ---------------------------------------------------------------- */
/* grid selection / scrolling                                        */
/* ---------------------------------------------------------------- */
static void clamp_top(Files *s, const Ui *u)
{
    int cols = u->cols > 0 ? u->cols : 1;
    int rows = u->rows > 0 ? u->rows : 1;
    int total_rows = (s->n + cols - 1) / cols;
    int maxtop = total_rows - rows;

    if (maxtop < 0) maxtop = 0;
    if (s->top_row < 0) s->top_row = 0;
    if (s->top_row > maxtop) s->top_row = maxtop;
}

static void ensure_visible(Files *s, const Ui *u)
{
    int cols = u->cols > 0 ? u->cols : 1;
    int rows = u->rows > 0 ? u->rows : 1;
    int row;

    if (s->sel < 0) return;
    row = s->sel / cols;
    if (row < s->top_row) s->top_row = row;
    if (row >= s->top_row + rows) s->top_row = row - rows + 1;
    clamp_top(s, u);
}

static void grid_move(App *a, const Ui *u, int dx, int dy)
{
    Files *s = (Files *)a->state;
    int cols = u->cols > 0 ? u->cols : 1;
    int r, c, nr, nc, maxr, idx;

    if (s->n <= 0) return;
    if (s->sel < 0) {
        set_sel(a, 0);
        ensure_visible(s, u);
        return;
    }
    r = s->sel / cols;
    c = s->sel % cols;
    maxr = (s->n - 1) / cols;
    nr = r + dy;
    nc = c + dx;
    if (nr < 0) nr = 0;
    if (nr > maxr) nr = maxr;
    if (nc < 0) nc = 0;
    if (nc >= cols) nc = cols - 1;
    idx = nr * cols + nc;
    if (idx >= s->n) idx = s->n - 1;
    set_sel(a, idx);
    ensure_visible(s, u);
    wm_invalidate();
}

/* ---------------------------------------------------------------- */
/* hit testing                                                       */
/* ---------------------------------------------------------------- */
static int tile_at(const Ui *u, const Files *s, int x, int y)
{
    int local_x = x - u->inner_x - u->off_x;
    int local_y = y - u->inner_y;
    int col, row, idx, tx, ty;
    int cols = u->cols > 0 ? u->cols : 1;

    if (local_x < -5 || local_y < -2) return -1;
    for (row = 0; row < u->rows; row++) {
        ty = row * TILE_PITCH_Y;
        if (local_y < ty - 2 || local_y >= ty + TILE_H + 2) continue;
        for (col = 0; col < cols; col++) {
            tx = col * (TILE_W + TILE_GAP_X);
            if (local_x < tx - 5 || local_x >= tx + TILE_W + 5) continue;
            idx = (s->top_row + row) * cols + col;
            if (idx < 0 || idx >= s->n) return -1;
            return idx;
        }
    }
    return -1;
}

static int hit_nav(const Ui *u, int x, int y)
{
    if (y >= u->nav_y && y < u->nav_y + u->nav_h) {
        if (x >= u->back_x && x < u->back_x + u->back_w) return HIT_BACK;
        if (x >= u->up_x && x < u->up_x + u->up_w) return HIT_UP;
        if (x >= u->home_x && x < u->home_x + u->home_w) return HIT_HOME;
    }
    return HIT_NONE;
}

/* ---------------------------------------------------------------- */
/* drawing: toolbar                                                  */
/* ---------------------------------------------------------------- */
static void draw_toolbar(Canvas *c, const Ui *u, Files *s)
{
    char count[48];
    int can_back = s->hist_n > 0;
    int can_up = strcmp(s->cwd, "/") != 0;
    int count_w, text_max;

    wm_glass(c,0,0,u->w,u->tb_h,12,theme.panel,176,GLASS_CARD);
    hline(c, 0, u->tb_h - 1, u->w, theme.border);

    nav_button(c, u->back_x, u->nav_y, u->back_w, u->nav_h, NAV_BACK, "Back",
               s->hot_nav == HIT_BACK, s->press_nav == HIT_BACK, can_back);
    nav_button(c, u->up_x, u->nav_y, u->up_w, u->nav_h, NAV_UP, "Up",
               s->hot_nav == HIT_UP, s->press_nav == HIT_UP, can_up);
    nav_button(c, u->home_x, u->nav_y, u->home_w, u->nav_h, NAV_HOME, "Home",
               s->hot_nav == HIT_HOME, s->press_nav == HIT_HOME, 1);

    /* path field */
    rect_round(c, u->path_x, u->path_y, u->path_w, u->path_h, 8, theme.border);
    rect_round(c, u->path_x + 1, u->path_y + 1, u->path_w - 2, u->path_h - 2, 7,
               theme.bg);

    icon_draw(c, u->path_x + 11, u->path_y + 8, 16, ICON_FOLDER, FOLDER_COL);

    if (s->truncated)
        snprintf(count, sizeof count, "%d+ items", s->n);
    else if (s->n == 1)
        snprintf(count, sizeof count, "1 item");
    else
        snprintf(count, sizeof count, "%d items", s->n);
    count_w = text_w(count, 1);
    text_right(c, u->path_x + u->path_w - 12, u->path_y + 8, count, theme.text_dim, 1);

    text_max = u->path_w - 36 - count_w - 24;
    if (text_max > 16) {
        char shown[PATH_LEN];
        int total = (int)strlen(s->cwd) * 8;
        if (total <= text_max) {
            str_copy(shown, sizeof shown, s->cwd);
            text(c, u->path_x + 34, u->path_y + 8, shown, theme.text, 1);
        } else {
            int fit = text_max / 8;
            if (fit > 3) {
                text(c, u->path_x + 34, u->path_y + 8, "...", theme.text_dim, 1);
                str_copy(shown, sizeof shown, s->cwd + strlen(s->cwd) - (size_t)(fit - 3));
                text(c, u->path_x + 34 + 24, u->path_y + 8, shown, theme.text, 1);
            }
        }
    }
}

/* ---------------------------------------------------------------- */
/* drawing: grid                                                     */
/* ---------------------------------------------------------------- */
static void draw_tile(Canvas *c, const Files *s, int idx, int tx, int ty)
{
    const FsEnt *e = &s->ent[idx];
    int selected = (idx == s->sel);
    int hover = (idx == s->hover);
    int center = tx + TILE_W / 2;
    char sub[48];

    if (selected) {
        wm_glass(c,tx,ty,TILE_W,TILE_H,15,col_mix(theme.accent,theme.panel2,190),185,GLASS_ACTION);
    } else if (hover) {
        wm_glass(c,tx,ty,TILE_W,TILE_H,14,theme.panel2,168,GLASS_CARD);
    }

    if (e->kind == 'd') {
        icon_draw(c, center - TILE_ICON / 2, ty + 5, TILE_ICON, ICON_FOLDER,
                  FOLDER_COL);
        str_copy(sub, sizeof sub, "Folder");
    } else {
        draw_doc_icon(c, center - 24, ty + 6, 42, 1);
        if (e->kind == 'c' || e->kind == 'b')
            str_copy(sub, sizeof sub, "Device");
        else
            fmt_size(sub, sizeof sub, (unsigned long long)e->size);
    }

    text_center_ellipsis(c, center, ty + 58, TILE_W - 10, e->name, theme.text);
    text_center(c, center, ty + 76, sub,
                selected ? theme.accent2 : theme.text_dim, 1);
}

static void draw_grid(Canvas *c, const Ui *u, Files *s)
{
    Clip cp;
    int row, col;
    int total_rows = (s->n + (u->cols > 0 ? u->cols : 1) - 1) /
                     (u->cols > 0 ? u->cols : 1);

    ui_card(c, u->grid_x, u->grid_y, u->grid_w, u->grid_h);
    cp = clip_save(c, u->grid_x + 2, u->grid_y + 2, u->grid_w - 4, u->grid_h - 4);

    if (s->n <= 0) {
        int cx = u->grid_x + u->grid_w / 2;
        int cy = u->grid_y + u->grid_h / 2;
        icon_draw(c, cx - 34, cy - 96, 68, ICON_FOLDER, FOLDER_COL);
        if (s->load_error) {
            text_center(c, cx, cy - 4, "Cannot open this folder",
                        theme.danger, 2);
            text_center(c, cx, cy + 30, "Press Backspace to go up",
                        theme.text_dim, 1);
        } else {
            text_center(c, cx, cy - 4, "This folder is empty", theme.text, 2);
            text_center(c, cx, cy + 30, "Press Backspace to go up",
                        theme.text_dim, 1);
        }
    } else {
        for (row = 0; row < u->rows; row++) {
            int logical = s->top_row + row;
            int ty = u->inner_y + row * TILE_PITCH_Y;
            if (logical >= total_rows) break;
            for (col = 0; col < u->cols; col++) {
                int idx = logical * u->cols + col;
                int tx = u->inner_x + u->off_x + col * (TILE_W + TILE_GAP_X);
                if (idx >= s->n) break;
                draw_tile(c, s, idx, tx, ty);
            }
        }
    }

    clip_restore(c, cp);

    if (s->n > u->cols * u->rows) {
        ui_scrollbar(c, u->grid_x + u->grid_w - 12, u->grid_y + 14,
                     u->grid_h - 28, total_rows, u->rows, s->top_row);
    }
}

/* ---------------------------------------------------------------- */
/* drawing: preview / info pane                                      */
/* ---------------------------------------------------------------- */
static void draw_preview_body_text(Canvas *c, const Ui *u, Files *s)
{
    int bx = u->pv_x + 16;
    int by = u->pv_y + 172;
    int bw = u->pv_w - 32;
    int bh = (u->pv_y + u->pv_h - 34) - by;
    int lines_fit, digits, gutter, maxchars, i, count;

    if (bh < 40) return;

    rect_round(c, bx, by, bw, bh, 8, theme.border);
    rect_round(c, bx + 1, by + 1, bw - 2, bh - 2, 7, theme.bg);

    if (s->text_state != 0 || s->line_count == 0) {
        const char *title;
        const char *sub;
        unsigned int title_col = theme.text;
        if (s->text_state == 1) {
            title = "Binary file";
            sub = "No text preview for this file";
        } else if (s->text_state < 0) {
            title = "No preview available";
            sub = "This file cannot be read";
            title_col = theme.text_dim;
        } else {
            title = "Empty file";
            sub = "Nothing to show here";
        }
        draw_doc_icon(c, bx + bw / 2 - 24, by + bh / 2 - 78, 48, 1);
        text_center(c, bx + bw / 2, by + bh / 2 - 12, title, title_col, 1);
        text_center(c, bx + bw / 2, by + bh / 2 + 8, sub, theme.text_dim, 1);
        return;
    }

    lines_fit = (bh - 16) / VIEW_LINE_H;
    if (lines_fit < 1) return;
    if (lines_fit > 25) lines_fit = 25;
    count = s->line_count < lines_fit ? s->line_count : lines_fit;
    if (s->line_count > count && count > 1) count--;
    if (count < 1) return;

    digits = 1;
    if (s->line_count >= 10) digits = 2;
    if (s->line_count >= 100) digits = 3;
    if (s->line_count >= 1000) digits = 4;
    gutter = digits * 8;
    maxchars = (bw - 16 - gutter - 10) / 8;
    if (maxchars < 1) maxchars = 1;

    {
        Clip cp = clip_save(c, bx + 2, by + 2, bw - 4, bh - 4);
        for (i = 0; i < count; i++) {
            char num[16];
            char linebuf[512];
            int ly = by + 8 + i * VIEW_LINE_H;
            snprintf(num, sizeof num, "%d", i + 1);
            text_right(c, bx + 8 + gutter, ly, num, theme.text_dim, 1);
            copy_line(s, i, linebuf, sizeof linebuf, maxchars);
            text(c, bx + 8 + gutter + 10, ly, linebuf, theme.text, 1);
        }
        clip_restore(c, cp);
    }

    if (s->line_count > count) {
        char more[48];
        snprintf(more, sizeof more, "+%d more lines", s->line_count - count);
        text_right(c, bx + bw - 10, by + 8 + count * VIEW_LINE_H, more,
                   theme.text_dim, 1);
    }
}

static void draw_preview(Canvas *c, const Ui *u, Files *s)
{
    Clip cp;
    int ix = u->pv_x + 16;
    int iw = u->pv_w - 32;
    int y = u->pv_y + 16;
    const FsEnt *e = NULL;
    char buf[96];
    char buf2[96];
    int ry;

    ui_card(c, u->pv_x, u->pv_y, u->pv_w, u->pv_h);
    cp = clip_save(c, u->pv_x + 2, u->pv_y + 2, u->pv_w - 4, u->pv_h - 4);

    if (s->n <= 0 || s->sel < 0 || s->sel >= s->n) {
        int cx2 = u->pv_x + u->pv_w / 2;
        char leaf[NAME_LEN];
        int y2 = u->pv_y + 36;

        path_leaf(s->cwd, leaf, sizeof leaf);
        icon_draw(c, cx2 - 28, y2, 56, ICON_FOLDER, FOLDER_COL);
        text_center_ellipsis_s(c, cx2, y2 + 74, u->pv_w - 32, leaf, theme.text, 2);
        text_center(c, cx2, y2 + 112, "Folder", theme.text_dim, 1);
        ui_separator(c, u->pv_x + 16, y2 + 142, u->pv_w - 32);
        if (s->load_error) {
            kv_row(c, ix, y2 + 160, iw, "Contents", "-", theme.text);
            text_center(c, cx2, y2 + 200, "Cannot open this folder",
                        theme.danger, 1);
        } else if (s->n == 0) {
            kv_row(c, ix, y2 + 160, iw, "Contents", "0 items", theme.text);
            text_center(c, cx2, y2 + 200, "Nothing to preview",
                        theme.text_dim, 1);
        } else {
            text_center(c, cx2, y2 + 172, "Select a file or folder",
                        theme.text, 1);
            text_center(c, cx2, y2 + 194, "Click a tile on the left",
                        theme.text_dim, 1);
        }
        clip_restore(c, cp);
        return;
    }

    e = &s->ent[s->sel];

    /* header ---------------------------------------------------- */
    if (e->kind == 'd')
        icon_draw(c, ix, y, 40, ICON_FOLDER, FOLDER_COL);
    else
        draw_doc_icon(c, ix, y + 2, 36, 1);

    text_ellipsis(c, ix + 50, y + 2, iw - 50, e->name, theme.text, 1);
    text(c, ix + 50, y + 22, kind_label(e->name, e->kind, e->mode),
         theme.text_dim, 1);

    ui_separator(c, ix, y + 50, iw);
    ry = y + 62;

    /* metadata -------------------------------------------------- */
    if (e->kind == 'd') {
        if (s->pv_total == 1) str_copy(buf, sizeof buf, "1 item");
        else snprintf(buf, sizeof buf, "%d items", s->pv_total);
        kv_row(c, ix, ry, iw, "Contents", buf, theme.text);
    } else if (e->kind == 'c' || e->kind == 'b') {
        kv_row(c, ix, ry, iw, "Size", "-", theme.text);
    } else {
        fmt_size(buf, sizeof buf, (unsigned long long)e->size);
        kv_row(c, ix, ry, iw, "Size", buf, theme.text);
    }
    ry += 20;
    if (e->mtime > 0) {
        fmt_mtime(buf2, sizeof buf2, e->mtime);
        kv_row(c, ix, ry, iw, "Modified", buf2, theme.text);
    } else {
        kv_row(c, ix, ry, iw, "Modified", "-", theme.text);
    }
    ry += 20;
    perm_string(buf, sizeof buf, e->kind, e->mode);
    kv_row(c, ix, ry, iw, "Permissions", buf, theme.text);

    ui_separator(c, ix, y + 128, iw);

    /* section body ---------------------------------------------- */
    if (e->kind == 'd') {
        int i;
        int sy = y + 140;

        snprintf(buf, sizeof buf, "%d item%s", s->pv_total, s->pv_total == 1 ? "" : "s");
        text(c, ix, sy, "CONTAINS", theme.text_dim, 1);
        if (s->pv_total > 0)
            text_right(c, ix + iw, sy, buf, theme.text_dim, 1);

        sy += 22;
        if (s->pv_total == 0) {
            text(c, ix, sy, "This folder is empty", theme.text_dim, 1);
        } else {
            for (i = 0; i < s->pv_n; i++) {
                int ry2 = sy + i * 20;
                if (s->pv_kinds[i] == 'd')
                    icon_draw(c, ix, ry2 + 2, 13, ICON_FOLDER, FOLDER_COL);
                else
                    draw_doc_icon(c, ix + 1, ry2 + 2, 12, 1);
                text_ellipsis(c, ix + 22, ry2 + 1, iw - 22, s->pv_names[i],
                              theme.text, 1);
            }
            if (s->pv_total > s->pv_n) {
                snprintf(buf, sizeof buf, "+%d more", s->pv_total - s->pv_n);
                text(c, ix, sy + s->pv_n * 20, buf, theme.text_dim, 1);
            }
        }
    } else {
        char title[64];
        int n = 0;

        if (s->text_state == 0) str_copy(title, sizeof title, "TEXT PREVIEW");
        else str_copy(title, sizeof title, "PREVIEW");
        if (s->text_state == 0) n = s->line_count;
        text(c, ix, y + 140, title, theme.text_dim, 1);
        if (s->text_state == 0) {
            if (n == 1) str_copy(buf, sizeof buf, "1 line");
            else snprintf(buf, sizeof buf, "%d lines", n);
            text_right(c, ix + iw, y + 140, buf, theme.text_dim, 1);
        }
        draw_preview_body_text(c, u, s);
    }

    /* footer hint ------------------------------------------------ */
    if (e->kind == 'd')
        str_copy(buf, sizeof buf, "Enter opens this folder");
    else
        str_copy(buf, sizeof buf, "Enter opens the full viewer");
    text_center(c, u->pv_x + u->pv_w / 2, u->pv_y + u->pv_h - 24,
                buf, theme.text_dim, 1);

    clip_restore(c, cp);
}

/* ---------------------------------------------------------------- */
/* drawing: status bar                                               */
/* ---------------------------------------------------------------- */
static void draw_status(Canvas *c, const Ui *u, Files *s)
{
    int y = u->status_y;
    int ty = y + 6;
    int xr = u->w - PAD_X;
    char sizebuf[64];
    char freebuf[96];
    char chipbuf[48];
    char counts[96];
    char selbuf[192];
    int ndirs = 0, nfiles, i, pct = 0;
    int host_x, host_w, free_x, free_w, chip_x, chip_w;
    unsigned int chip_col;
    int counts_x, path_max, sel_right;

    rect(c, 0, y, u->w, u->status_h, theme.panel2);
    hline(c, 0, y, u->w, theme.border);

    /* right cluster: disk chip, free space, hostname --------------- */
    if (s->disk_total > 0)
        pct = (int)(((s->disk_total - s->disk_free) * 100ull) / s->disk_total);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    chip_col = pct < 80 ? theme.success : (pct < 93 ? theme.accent : theme.danger);
    snprintf(chipbuf, sizeof chipbuf, "DISK %d%%", pct);
    chip_w = text_w(chipbuf, 1) + 14;
    fmt_size(sizebuf, sizeof sizebuf, s->disk_free);
    snprintf(freebuf, sizeof freebuf, "%s free", sizebuf);
    free_w = text_w(freebuf, 1);
    host_w = text_w(s->host, 1);

    host_x = xr - host_w;
    free_x = host_x - 20 - free_w;
    chip_x = free_x - 16 - chip_w;

    if (chip_x > u->w / 2) {
        ui_badge(c, chip_x, y + 4, chipbuf, chip_col);
        text_right(c, free_x + free_w, ty, freebuf, theme.text_dim, 1);
        text_right(c, xr, ty, s->host, theme.text_dim, 1);
    }

    /* left: path and item counts ---------------------------------- */
    path_max = (chip_x > 0 ? chip_x : u->w) - 24 - PAD_X - 260;
    if (path_max < 120) path_max = 120;
    if (path_max > u->w / 3) path_max = u->w / 3;
    text_ellipsis(c, PAD_X, ty, path_max, s->cwd, theme.text, 1);

    for (i = 0; i < s->n; i++)
        if (s->ent[i].kind == 'd') ndirs++;
    nfiles = s->n - ndirs;
    if (s->truncated)
        snprintf(counts, sizeof counts, "%d+ folders, %d+ files", ndirs, nfiles);
    else
        snprintf(counts, sizeof counts, "%d folder%s, %d file%s", ndirs,
                 ndirs == 1 ? "" : "s", nfiles, nfiles == 1 ? "" : "s");

    counts_x = PAD_X + text_w(s->cwd, 1) + 18;
    if (text_w(s->cwd, 1) > path_max) counts_x = PAD_X + path_max + 18;

    if (s->note[0]) {
        text_ellipsis(c, counts_x, ty, (chip_x > 0 ? chip_x : u->w) - counts_x - 24,
                      s->note, theme.danger, 1);
    } else if (counts_x + text_w(counts, 1) < (chip_x > 0 ? chip_x : u->w) - 24) {
        text(c, counts_x, ty, counts, theme.text_dim, 1);
    }

    /* selection info, right aligned before the disk chip ---------- */
    sel_right = chip_x > 0 ? chip_x - 24 : xr - 8;
    if (sel_right < counts_x + 80) return;
    if (s->sel >= 0 && s->sel < s->n) {
        const FsEnt *e = &s->ent[s->sel];
        if (e->kind == 'd') {
            snprintf(selbuf, sizeof selbuf, "%.80s - folder", e->name);
        } else if (e->kind == 'c' || e->kind == 'b') {
            snprintf(selbuf, sizeof selbuf, "%.80s - device", e->name);
        } else {
            fmt_size(sizebuf, sizeof sizebuf, (unsigned long long)e->size);
            snprintf(selbuf, sizeof selbuf, "%.70s - %s", e->name, sizebuf);
        }
        text_right_fit(c, sel_right, ty, sel_right - counts_x - 16, selbuf,
                       theme.accent2);
    } else {
        text_right_fit(c, sel_right, ty, sel_right - counts_x - 16,
                       "Nothing selected", theme.text_dim);
    }
}

/* ---------------------------------------------------------------- */
/* drawing: full screen text viewer                                  */
/* ---------------------------------------------------------------- */
static void draw_viewer(Canvas *c, const Ui *u, Files *s)
{
    int i, top, vis, maxchars;
    int cx = u->view_card_x;
    int cy = u->view_card_y;
    int cw = u->view_card_w;
    int ch = u->view_card_h;
    char linebuf[512];
    char buf[96];

    wm_glass(c,0,0,u->w,u->h,0,theme.bg,168,GLASS_BASE);

    wm_glass(c,0,0,u->w,u->tb_h,12,theme.panel,176,GLASS_CARD);
    hline(c, 0, u->tb_h - 1, u->w, theme.border);
    nav_button(c, u->back_x, u->nav_y, u->back_w, u->nav_h, NAV_BACK, "Back",
               s->hot_nav == HIT_BACK, s->press_nav == HIT_BACK, 1);
    draw_doc_icon(c, u->back_x + u->back_w + 18, 16, 24, 1);
    {
        int tx = u->back_x + u->back_w + 18 + 34;
        int hint_w = text_w("Esc to close", 1);
        int maxw = u->w - tx - hint_w - 30;
        text_ellipsis(c, tx, 12, maxw, s->view_name, theme.text, 2);
        text_right(c, u->w - PAD_X, u->nav_y + 7, "Esc to close",
                   theme.text_dim, 1);
    }

    ui_card(c, cx, cy, cw, ch);
    if (s->text_state == 0 && s->line_count > 0) {
        int maxtop = s->line_count - u->view_rows;
        if (maxtop < 0) maxtop = 0;
        top = s->view_top;
        if (top > maxtop) top = maxtop;
        if (top < 0) top = 0;
        vis = u->view_rows;
        maxchars = (cx + cw - 20 - u->view_text_x) / 8;
        if (maxchars < 1) maxchars = 1;
        if (maxchars > (int)sizeof linebuf - 1) maxchars = (int)sizeof linebuf - 1;

        {
            Clip cp = clip_save(c, cx + 2, cy + 2, cw - 4, ch - 4);
            vline(c, u->view_text_x - 12, cy + 12, ch - 24, theme.border);
            for (i = 0; i < vis; i++) {
                int ln = top + i;
                int gy = cy + 10 + i * VIEW_LINE_H;
                if (ln >= s->line_count) break;
                snprintf(buf, sizeof buf, "%d", ln + 1);
                text_right(c, u->view_text_x - 20, gy, buf, theme.text_dim, 1);
                copy_line(s, ln, linebuf, sizeof linebuf, maxchars);
                text(c, u->view_text_x, gy, linebuf, theme.text, 1);
            }
            clip_restore(c, cp);
        }
        ui_scrollbar(c, cx + cw - 16, cy + 12, ch - 24, s->line_count,
                     u->view_rows, top);
    } else {
        Clip cp = clip_save(c, cx + 2, cy + 2, cw - 4, ch - 4);
        int mx = cx + cw / 2;
        int my = cy + ch / 2;
        draw_doc_icon(c, mx - 28, my - 110, 56, 1);
        if (s->text_state == 1) {
            text_center(c, mx, my - 30, "Binary file", theme.text, 2);
            fmt_size(buf, sizeof buf, (unsigned long long)s->view_size);
            snprintf(linebuf, sizeof linebuf, "%s - no text preview available", buf);
            text_center(c, mx, my + 10, linebuf, theme.text_dim, 1);
        } else if (s->text_state < 0) {
            text_center(c, mx, my - 30, "Cannot read this file", theme.danger, 2);
            text_center(c, mx, my + 10, "Esc goes back to the folder",
                        theme.text_dim, 1);
        } else {
            text_center(c, mx, my - 30, "Empty file", theme.text, 2);
            text_center(c, mx, my + 10, "Press Esc to go back", theme.text_dim, 1);
        }
        clip_restore(c, cp);
    }

    /* bottom status strip */
    rect(c, 0, u->status_y, u->w, u->status_h, theme.panel2);
    hline(c, 0, u->status_y, u->w, theme.border);
    {
        char full[PATH_LEN + NAME_LEN];
        int maxw = u->w / 2;
        path_join(full, sizeof full, s->cwd, s->view_name);
        text_ellipsis(c, PAD_X, u->status_y + 6, maxw, full, theme.text_dim, 1);

        if (s->text_state == 0 && s->line_count > 0) {
            int a = s->view_top + 1;
            int b = s->view_top + u->view_rows;
            if (b > s->line_count) b = s->line_count;
            snprintf(buf, sizeof buf, "line %d-%d of %d", a, b, s->line_count);
        } else if (s->text_state == 0) {
            str_copy(buf, sizeof buf, "empty file");
        } else if (s->text_state == 1) {
            str_copy(buf, sizeof buf, "binary file");
        } else {
            str_copy(buf, sizeof buf, "unreadable");
        }
        text_right(c, u->w - PAD_X, u->status_y + 6, buf, theme.text_dim, 1);
        if (s->text_read >= VIEW_BYTES || s->text_len >= VIEW_BYTES - 1) {
            snprintf(buf, sizeof buf, "first 64 KB of %lu B",
                     s->view_size);
            text_right(c, u->w - PAD_X - 220, u->status_y + 6, buf,
                       theme.text_dim, 1);
        }
    }
}

/* ---------------------------------------------------------------- */
/* main draw                                                         */
/* ---------------------------------------------------------------- */
static void draw(App *a, Canvas *c)
{
    Files *s = (Files *)a->state;
    Ui u;

    layout(&u);

    if (!s) {
        rect(c, 0, 0, u.w, u.h, theme.panel);
        text(c, 24, 24, "Files: out of memory", theme.danger, 1);
        return;
    }

    if (s->view_mode) {
        draw_viewer(c, &u, s);
        return;
    }

    wm_glass(c,0,0,u.w,u.h,0,theme.bg,168,GLASS_BASE);

    if (s->n > 0 && (s->sel < 0 || s->sel >= s->n)) s->sel = 0;
    if (s->pv_sel != s->sel) refresh_preview(s);
    clamp_top(s, &u);
    s->cols = u.cols;
    s->rows = u.rows;

    draw_toolbar(c, &u, s);
    draw_grid(c, &u, s);
    draw_preview(c, &u, s);
    draw_status(c, &u, s);
}

/* ---------------------------------------------------------------- */
/* mouse events                                                      */
/* ---------------------------------------------------------------- */
static void do_nav(App *a, int which)
{
    if (which == HIT_BACK) go_back(a);
    else if (which == HIT_UP) go_up(a);
    else if (which == HIT_HOME) go_home(a);
}

static void mouse_move(App *a, const Ui *u, const Event *e)
{
    Files *s = (Files *)a->state;
    int hot, hover;

    if (s->mx == e->x && s->my == e->y) return;
    s->mx = e->x;
    s->my = e->y;

    hot = hit_nav(u, e->x, e->y);
    hover = s->view_mode ? -1 : tile_at(u, s, e->x, e->y);
    if (hot != s->hot_nav || hover != s->hover) {
        s->hot_nav = hot;
        s->hover = hover;
        wm_invalidate();
    }
}

static void mouse_down(App *a, const Ui *u, const Event *e)
{
    Files *s = (Files *)a->state;
    int which, idx;

    if (e->button != 1) return;
    s->mx = e->x;
    s->my = e->y;
    s->hot_nav = hit_nav(u, e->x, e->y);

    if (s->view_mode) {
        if (s->hot_nav == HIT_BACK) {
            s->press_nav = HIT_BACK;
            close_viewer(a);
        }
        return;
    }

    which = s->hot_nav;
    if (which != HIT_NONE) {
        if (which == HIT_BACK && s->hist_n <= 0) return;
        if (which == HIT_UP && strcmp(s->cwd, "/") == 0) return;
        s->press_nav = which;
        do_nav(a, which);
        return;
    }

    idx = tile_at(u, s, e->x, e->y);
    if (idx < 0) return;

    if (idx == s->last_click_idx && e->now_ms >= s->last_click_ms &&
        e->now_ms - s->last_click_ms <= 500) {
        s->last_click_idx = -1;
        s->last_click_ms = 0;
        set_sel(a, idx);
        open_selected(a);
        return;
    }

    set_sel(a, idx);
    s->last_click_idx = idx;
    s->last_click_ms = e->now_ms;
    wm_invalidate();
}

static void wheel_event(App *a, const Ui *u, const Event *e)
{
    Files *s = (Files *)a->state;

    if (s->view_mode) {
        view_scroll(a, u, e->delta * 3);
        return;
    }
    if (e->x >= u->grid_x && e->x < u->grid_x + u->grid_w &&
        e->y >= u->grid_y && e->y < u->grid_y + u->grid_h) {
        s->top_row += e->delta;
        clamp_top(s, u);
        wm_invalidate();
    }
}

/* ---------------------------------------------------------------- */
/* keyboard events                                                   */
/* ---------------------------------------------------------------- */
static void key_event(App *a, const Ui *u, const Event *e)
{
    Files *s = (Files *)a->state;

    if (s->view_mode) {
        switch (e->key) {
        case K_ESC:
        case K_BACKSPACE:
            close_viewer(a);
            break;
        case K_UP:
            view_scroll(a, u, -1);
            break;
        case K_DOWN:
            view_scroll(a, u, 1);
            break;
        case K_PGUP:
            view_scroll(a, u, -(u->view_rows > 2 ? u->view_rows - 1 : 1));
            break;
        case K_PGDN:
            view_scroll(a, u, u->view_rows > 2 ? u->view_rows - 1 : 1);
            break;
        case K_HOME:
            s->view_top = 0;
            a->dirty = 1;
            wm_invalidate();
            break;
        case K_END:
            s->view_top = s->line_count;
            view_scroll(a, u, 0);
            break;
        default:
            break;
        }
        return;
    }

    switch (e->key) {
    case K_UP:
        grid_move(a, u, 0, -1);
        break;
    case K_DOWN:
        grid_move(a, u, 0, 1);
        break;
    case K_LEFT:
        grid_move(a, u, -1, 0);
        break;
    case K_RIGHT:
        grid_move(a, u, 1, 0);
        break;
    case K_PGUP:
        grid_move(a, u, 0, -u->rows);
        break;
    case K_PGDN:
        grid_move(a, u, 0, u->rows);
        break;
    case K_ENTER:
        open_selected(a);
        break;
    case K_BACKSPACE:
        go_up(a);
        break;
    case K_HOME:
        go_home(a);
        break;
    case K_END:
        if (s->n > 0) {
            set_sel(a, s->n - 1);
            ensure_visible(s, u);
        }
        break;
    case K_F5:
        reload_dir(a);
        break;
    case 'h':
    case 'H':
        go_home(a);
        break;
    case 'r':
    case 'R':
        reload_dir(a);
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* event entry point                                                 */
/* ---------------------------------------------------------------- */
static void event(App *a, const Event *e)
{
    Files *s = (Files *)a->state;
    Ui u;

    if (!s) return;
    layout(&u);

    switch (e->type) {
    case EV_MOUSE_MOVE:
        mouse_move(a, &u, e);
        break;
    case EV_MOUSE_DOWN:
        mouse_down(a, &u, e);
        break;
    case EV_MOUSE_UP:
        if (s->press_nav != HIT_NONE) {
            s->press_nav = HIT_NONE;
            wm_invalidate();
        }
        break;
    case EV_WHEEL:
        wheel_event(a, &u, e);
        break;
    case EV_KEY:
        key_event(a, &u, e);
        break;
    case EV_RESIZE:
        wm_invalidate();
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* lifecycle                                                         */
/* ---------------------------------------------------------------- */
static int init(App *a)
{
    Files *s = (Files *)a->state;
    const char *host;
    const char *arg;
    char start[PATH_LEN];

    if (!s) {
        s = (Files *)calloc(1, sizeof *s);
        if (!s) return 1;
        a->state = s;
    } else {
        memset(s, 0, sizeof *s);
    }

    s->sel = -1;
    s->hover = -1;
    s->pv_sel = -1;
    s->hot_nav = HIT_NONE;
    s->press_nav = HIT_NONE;

    host = sys_hostname();
    if (!host || !*host) host = "hmh-os";
    str_copy(s->host, sizeof s->host, host);

    disk_refresh(s);

    arg = wm_launch_arg();
    if (arg && arg[0] == '/')
        str_copy(start, sizeof start, arg);
    else
        str_copy(start, sizeof start, "/data/Documents");
    if (arg && arg[0] == '/')
        str_copy(s->launch_seen, sizeof s->launch_seen, arg);
    else
        s->launch_seen[0] = 0;
    if (!fs_probe_dir(start)) {
        str_copy(start, sizeof start, "/");
        notify(a, "Start folder not available - opened /");
    }
    s->hist_n = 0;
    s->cwd[0] = 0;
    nav_to(a, start, 0);

    a->dirty = 1;
    wm_invalidate();
    return 0;
}

static void tick(App *a, unsigned now_ms)
{
    Files *s = (Files *)a->state;
    unsigned long long old_free;
    const char *launch;

    if (!s) return;

    /* The desktop icons open Files with a path hint.  If Files is already
     * the active window wm_open() cannot re-run init(), so notice a new
     * hint here and follow it. */
    launch = wm_launch_arg();
    if (launch && launch[0] == '/' && strcmp(launch, s->launch_seen) != 0) {
        str_copy(s->launch_seen, sizeof s->launch_seen, launch);
        s->view_mode = 0;
        nav_to(a, launch, 1);
    }

    if (!s->view_mode && s->download_generation != downloads_generation()) {
        s->download_generation = downloads_generation();
        if (!strcmp(s->cwd, "/data/Downloads")) reload_dir(a);
    }
    if (s->note[0]) {
        if (s->note_ms == 0) {
            s->note_ms = now_ms;
        } else if (now_ms > s->note_ms && now_ms - s->note_ms > 5000) {
            s->note[0] = 0;
            s->note_ms = 0;
            wm_invalidate();
        }
    }

    if (s->disk_ms == 0 || (now_ms > s->disk_ms && now_ms - s->disk_ms >= 5000)) {
        old_free = s->disk_free;
        disk_refresh(s);
        s->disk_ms = now_ms;
        if (old_free != s->disk_free) wm_invalidate();
    }
}

static void close_app(App *a)
{
    Files *s = (Files *)a->state;
    if (!s) return;
    free(s);
    a->state = NULL;
}

App app_files = { "files", "Files", RGB(240, 200, 90),
                  init, draw, event, tick, close_app, NULL, 0 };
