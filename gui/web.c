/* ============================================================
 *  HMH OS - web.c : "Web (Chromium)" - a real browser window
 *
 *  This app renders and drives a real headless Chromium runtime
 *  through the Chrome DevTools Protocol (CDP).  The Chromium build
 *  lives in /data/chromium ("runtime bundle", see chromium-install)
 *  and is started on demand with /bin/chromium-run, which exposes
 *  the DevTools endpoint on 127.0.0.1:9222.
 *
 *  One frame of the page:
 *      Chromium --JPEG(base64)--> cdp_poll() --jpeg_decode_bgrx_reuse()-->
 *      page buffer --> draw() scaled into the client area
 *
 *  Input flows the other way over the same WebSocket:
 *      mouse/key events --> Input.dispatchMouseEvent / dispatchKeyEvent
 *      / Input.insertText
 *
 *  Everything is non-blocking.  The app only ever does a little
 *  socket work, a base64 decode and a JPEG decode per frame (and those
 *  are small: the page viewport is capped at 1280x800).  Startup
 *  status ("starting Chromium...") is polled from the GUI loop, so a
 *  slow or missing Chromium can never freeze the desktop.
 *
 *  Keys:  Enter in the address bar navigates, F5 reloads, Ctrl+L
 *         jumps to the address bar, Esc closes the history panel.
 *  In the host preview build (-DHMH_HOST) a fake page is drawn and no
 *  network call is made at all.
 * ============================================================ */
#define _GNU_SOURCE
#include "gui.h"
#include "cdp.h"
#include "jpegdec.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef HMH_HOST
#include <sys/stat.h>
#include <unistd.h>
#endif

/* ---------------------------------------------------------------- */
/* geometry / limits                                                */
/* ---------------------------------------------------------------- */
#define TAB_H        27
#define TOOL_H       38
#define HIST_MAX     500
#define TABS_MAX     8
#define HISTORY_FILE "/data/hmh/web-history"
#define CHROMIUM_LOG "/tmp/chromium.log"
#define START_TIMEOUT_MS 22000
#define MAX_VIEW_W   1280
#define MAX_VIEW_H   800

/* phases of the Chromium connection */
enum {
    PH_OFF = 0,
    PH_PROBE,       /* looking for an already running Chromium      */
    PH_LAUNCH,      /* started /bin/chromium-run, waiting for :9222 */
    PH_CONNECT,     /* found the page target, connecting WebSocket  */
    PH_READY,       /* talking CDP, screenshot loop running         */
    PH_FAIL,        /* Chromium is not available                    */
    PH_FAKE         /* host preview build: no network at all        */
};

/* non-blocking HTTP operations */
enum {
    OP_NONE = 0,
    OP_PROBE,
    OP_REFRESH,         /* refresh the tab list only               */
    OP_CONNECTLIST,     /* refresh the list, then connect WebSocket */
    OP_NEWTAB,          /* PUT /json/new                           */
    OP_CLOSE,           /* GET /json/close/<id>                    */
    OP_ACTIVATE         /* GET /json/activate/<id>                 */
};

/* CDP reply tags */
enum {
    CB_SHOT = 1,
    CB_NAV,
    CB_METRICS,
    CB_ENABLE,
    CB_CAST
};

typedef struct Rect { int x, y, w, h; } Rect;

typedef struct HistEntry {
    unsigned long when;
    char title[80];
    char url[360];
} HistEntry;

typedef struct WebState {
    int inited;
    int phase;
    unsigned now;
    unsigned phase_ms;
    unsigned launch_ms;
    unsigned probe_ms;
    unsigned check_ms;

    int launched;           /* chromium-run was invoked this session */
    int newtab_tried;
    int connect_tries;
    int ever_navigated;
    int ws_ready;
    int casting, queued_len;
    unsigned last_cast, fps_start;
    int shown, last_shown, fps;
    unsigned char *queued;
    size_t queued_cap;
    int shot_pending;
    int force_shot;
    int frames;
    unsigned shot_ms;

    char status[200];
    int  status_err;

    /* address bar */
    char addr[400];
    int addr_focus;
    int addr_sel;

    /* page + viewport */
    unsigned char *rgb;
    size_t rgb_cap;
    int shot_w, shot_h;
    int vp_w, vp_h;
    int page_focus;
    int welcome;            /* draw our own start card (tab is about:blank) */
    int loading;
    unsigned load_start;
    int progress;

    /* tabs */
    CdpTarget tabs[TABS_MAX];
    int ntabs;
    int active;
    int select_last;
    int want_tabs;
    unsigned last_tabs_ms;

    /* history */
    HistEntry hist[HIST_MAX];
    int nhist;
    int hpos;
    int hist_open;
    int hist_scroll;
    int hist_sel;

    /* http state machine */
    int  http_op;
    unsigned http_ms;
    int  q_op;
    char q_method[8];
    char q_path[700];

    /* base64 decode buffer for the screenshot payload */
    unsigned char *b64;
    size_t b64_cap;

    /* mouse */
    int mx, my;
    int page_press;
    int press_count;
    unsigned move_ms;
    unsigned last_click_ms;
    int last_click_x, last_click_y;
    int click_count;

    /* layout rectangles, recomputed in layout() */
    int W, H;
    Rect tab, tool, page, b_addr, b_back, b_fwd, b_reload, b_go, b_hist;
    Rect b_retry, plus, hist_rect;
    Rect tab_rect[TABS_MAX];
    int ntab_drawn;

#ifdef HMH_HOST
    char fake_url[400];
    char fake_title[120];
#endif
} WebState;

static WebState g;

/* small append-only diagnostic log; /tmp is tmpfs so this is cheap and
 * never touches the data partition.  It is what makes remote debugging
 * of the device build possible: "cat /tmp/web.log" over the serial port. */
static void web_log(const char *fmt, ...)
{
#ifndef HMH_HOST
    static int lines;
    char buf[320];
    va_list ap;
    int n;
    FILE *f;
    if (lines > 400) return;
    lines++;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    f = fopen("/tmp/web.log", "a");
    if (f) {
        fprintf(f, "%s\n", buf);
        fclose(f);
    }
#else
    (void)fmt;
#endif
}

#ifdef HMH_HOST
/* preview build: fake page helpers (defined near the drawing code) */
static void web_fake_navigate(const char *from, int add_hist);
static void web_fake_event(const Event *e);
static void draw_fake_page(Canvas *c);
#endif
static void key_addr(const Event *e);

/* ---------------------------------------------------------------- */
/* tiny helpers                                                     */
/* ---------------------------------------------------------------- */
static void str_copy(char *dst, int cap, const char *src)
{
    int n;
    if (cap <= 0) return;
    if (!src) { dst[0] = 0; return; }
    n = (int)strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, (size_t)n);
    dst[n] = 0;
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int in_rect(const Rect *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static unsigned mix_color(unsigned a, unsigned b, int t)
{
    int ar = (int)((a >> 16) & 0xff), ag = (int)((a >> 8) & 0xff), ab = (int)(a & 0xff);
    int br = (int)((b >> 16) & 0xff), bg = (int)((b >> 8) & 0xff), bb = (int)(b & 0xff);
    if (t < 0) t = 0;
    if (t > 255) t = 255;
    return RGB((ar * (255 - t) + br * t) / 255,
               (ag * (255 - t) + bg * t) / 255,
               (ab * (255 - t) + bb * t) / 255);
}

static void draw_arrow(Canvas *c, const Rect *r, int dir, unsigned int col)
{
    int cx = r->x + r->w / 2, cy = r->y + r->h / 2;
    int tip = cx + 5 * dir;
    hline(c, cx - 5 * dir, cy, 6, col);
    line(c, tip, cy, cx, cy - 5, col);
    line(c, tip, cy, cx, cy + 5, col);
}

static void draw_reload(Canvas *c, const Rect *r, unsigned int col)
{
    int cx = r->x + r->w / 2, cy = r->y + r->h / 2;
    int i;
    for (i = 6; i < 30; i++) {
        double a = (double)i * 3.14159265358979 * 2.0 / 32.0;
        int x = cx + (int)(5.5 * cos(a));
        int y = cy + (int)(5.5 * sin(a));
        rect(c, x, y, 2, 2, col);
    }
    line(c, cx + 5, cy - 6, cx + 1, cy - 2, col);
    line(c, cx + 5, cy - 6, cx + 9, cy - 3, col);
}

static void draw_close_x(Canvas *c, const Rect *r, unsigned int col)
{
    line(c, r->x + 4, r->y + 4, r->x + r->w - 5, r->y + r->h - 5, col);
    line(c, r->x + r->w - 5, r->y + 4, r->x + 4, r->y + r->h - 5, col);
}

static void draw_spinner(Canvas *c, int cx, int cy, int radius, unsigned now, unsigned col)
{
    int i;
    for (i = 0; i < 10; i++) {
        double a = (double)((now / 90 + (unsigned)i * 36) % 360) * 3.14159265358979 / 180.0;
        int x = cx + (int)(radius * cos(a));
        int y = cy + (int)(radius * sin(a));
        int flash = ((int)((now / 90) % 10)) == i;
        unsigned int d = flash ? col : mix_color(col, RGB(22, 24, 30), 190);
        rect(c, x - 1, y - 1, flash ? 4 : 3, flash ? 4 : 3, d);
    }
}

/* word wrapped text; returns the y coordinate after the last line */
static int draw_wrapped(Canvas *c, int x, int y, int maxw, const char *s,
                        unsigned int col, int scale, int maxlines)
{
    char tmp[256];
    int lines = 0;

    if (!s) return y;
    while (*s && lines < maxlines) {
        int n = 0, best = 0;
        while (s[n] && n < (int)sizeof tmp - 2) {
            memcpy(tmp, s, (size_t)(n + 1));
            tmp[n + 1] = 0;
            if (text_w(tmp, scale) > maxw) break;
            if (s[n] == ' ') best = n;
            n++;
        }
        if (!s[n]) {
            text(c, x, y, s, col, scale);
            return y + text_h(scale) + 3;
        }
        if (n == 0) n = 1;
        else if (best > 0) n = best;
        if (n > (int)sizeof tmp - 1) n = (int)sizeof tmp - 1;
        memcpy(tmp, s, (size_t)n);
        tmp[n] = 0;
        text(c, x, y, tmp, col, scale);
        y += text_h(scale) + 3;
        lines++;
        s += n;
        while (*s == ' ') s++;
    }
    return y;
}

/* ---------------------------------------------------------------- */
/* history                                                          */
/* ---------------------------------------------------------------- */
static void hist_save(void)
{
#ifndef HMH_HOST
    FILE *f;
    int i;
    if (g.nhist <= 0) return;
    f = fopen(HISTORY_FILE, "w");
    if (!f) {
        mkdir("/data/hmh", 0755);
        f = fopen(HISTORY_FILE, "w");
    }
    if (!f) return;
    for (i = 0; i < g.nhist; i++) {
        const char *title = g.hist[i].title[0] ? g.hist[i].title : g.hist[i].url;
        fprintf(f, "%lu\t%s\t%s\n", g.hist[i].when, title, g.hist[i].url);
    }
    fclose(f);
#endif
}

static void hist_load(void)
{
#ifndef HMH_HOST
    FILE *f = fopen(HISTORY_FILE, "r");
    char line[512];
    if (!f) return;
    while (fgets(line, (int)sizeof line, f)) {
        char *t1, *t2;
        unsigned long when;
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (!n) continue;
        t1 = strchr(line, '\t');
        if (!t1) continue;
        t2 = strchr(t1 + 1, '\t');
        if (!t2) continue;
        *t1 = 0;
        *t2 = 0;
        when = strtoul(line, NULL, 10);
        if (g.nhist >= HIST_MAX) {
            memmove(&g.hist[0], &g.hist[1], sizeof(HistEntry) * (HIST_MAX - 1));
            g.nhist--;
            if (g.hpos > 0) g.hpos--;
        }
        str_copy(g.hist[g.nhist].title, (int)sizeof g.hist[0].title, t1 + 1);
        str_copy(g.hist[g.nhist].url, (int)sizeof g.hist[0].url, t2 + 1);
        g.hist[g.nhist].when = when;
        if (g.hist[g.nhist].url[0]) g.nhist++;
    }
    fclose(f);
    if (g.nhist > 0) g.hpos = g.nhist - 1;
#endif
}

static void hist_title_for_url(const char *url, const char *title)
{
    int i;
    if (!url || !url[0] || !title || !title[0]) return;
    for (i = g.nhist - 1; i >= 0; i--) {
        if (!strcmp(g.hist[i].url, url)) {
            if (strcmp(g.hist[i].title, title)) {
                str_copy(g.hist[i].title, (int)sizeof g.hist[i].title, title);
                hist_save();
            }
            return;
        }
    }
}

static void hist_add(const char *title, const char *url)
{
    unsigned long now = (unsigned long)time(NULL);

    if (!url || !url[0]) return;
    if (!strncmp(url, "about:", 6) || !strncmp(url, "data:", 5) ||
        !strncmp(url, "chrome:", 7) || !strncmp(url, "javascript:", 11)) return;
    if (g.nhist > 0 && g.hpos >= 0 && !strcmp(g.hist[g.hpos].url, url)) {
        if (title && title[0]) {
            str_copy(g.hist[g.hpos].title, (int)sizeof g.hist[g.hpos].title, title);
            hist_save();
        }
        return;
    }
    if (g.hpos < g.nhist - 1) g.nhist = g.hpos + 1;
    if (g.nhist >= HIST_MAX) {
        memmove(&g.hist[0], &g.hist[1], sizeof(HistEntry) * (HIST_MAX - 1));
        g.nhist--;
    }
    memset(&g.hist[g.nhist], 0, sizeof g.hist[g.nhist]);
    str_copy(g.hist[g.nhist].title, (int)sizeof g.hist[0].title, title ? title : "");
    str_copy(g.hist[g.nhist].url, (int)sizeof g.hist[0].url, url);
    g.hist[g.nhist].when = now;
    g.nhist++;
    g.hpos = g.nhist - 1;
    hist_save();
}

/* ---------------------------------------------------------------- */
/* URL helpers                                                      */
/* ---------------------------------------------------------------- */
static void normalize_url(const char *in, char *out, int cap)
{
    char tmp[360];
    int i = 0, j = 0;

    while (in && *in == ' ') in++;
    while (in && in[i] && j < (int)sizeof tmp - 1) tmp[j++] = in[i++];
    tmp[j] = 0;
    while (j > 0 && tmp[j - 1] == ' ') tmp[--j] = 0;
    if (!j) { str_copy(out, cap, "about:blank"); return; }
    if (strstr(tmp, "://") || !strncmp(tmp, "about:", 6) ||
        !strncmp(tmp, "data:", 5) || !strncmp(tmp, "file:", 5) ||
        !strncmp(tmp, "chrome:", 7) || !strncmp(tmp, "javascript:", 11)) {
        str_copy(out, cap, tmp);
    } else {
        snprintf(out, (size_t)cap, "https://%s", tmp);
    }
}

#ifdef HMH_HOST
/* host name of a URL, for the fake page title / tab label */
static int host_of_url(const char *url, char *out, int cap)
{
    const char *p = strstr(url, "://");
    int i = 0;
    if (!p || cap <= 1) { out[0] = 0; return 0; }
    p += 3;
    if (!strncmp(p, "www.", 4)) p += 4;
    while (p[i] && p[i] != '/' && p[i] != '?' && p[i] != '#' && i < cap - 1) {
        out[i] = p[i];
        i++;
    }
    out[i] = 0;
    return i > 0;
}

static void web_fake_select(int idx);
#endif /* HMH_HOST */

/* (the start page is drawn by the app itself, no navigation needed) */

/* ---------------------------------------------------------------- */
/* Chromium startup helpers                                         */
/* ---------------------------------------------------------------- */
static void set_status(const char *text, int is_err)
{
    str_copy(g.status, (int)sizeof g.status, text);
    g.status_err = is_err ? 1 : 0;
}

/* Look for the classic failure lines in /tmp/chromium.log. */
static int log_failure_reason(char *out, int cap)
{
#ifdef HMH_HOST
    (void)out;
    (void)cap;
    return 0;
#else
    FILE *f;
    static char buf[2048];
    size_t n;
    char *p;

    if (cap <= 0) return 0;
    out[0] = 0;
    f = fopen(CHROMIUM_LOG, "r");
    if (!f) return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    if (!n) return 0;
    p = strstr(buf, "not installed");
    if (p) {
        str_copy(out, cap, "Chromium runtime is not installed - run: chromium-install");
        return 1;
    }
    p = strstr(buf, "No such file");
    if (p) {
        str_copy(out, cap, "cannot start Chromium: a file or library is missing");
        return 1;
    }
    /* otherwise: keep the last non-empty line as a hint */
    p = buf + n;
    while (p > buf) {
        char *ls, *le;
        p--;
        if (*p == '\n') continue;
        le = p;
        while (p > buf && p[-1] != '\n') p--;
        ls = p;
        while (le > ls && (le[-1] == '\r' || le[-1] == ' ')) le--;
        if (le > ls) {
            char tmp[200];
            int len = (int)(le - ls);
            if (len > (int)sizeof tmp - 1) len = (int)sizeof tmp - 1;
            memcpy(tmp, ls, (size_t)len);
            tmp[len] = 0;
            str_copy(out, cap, tmp);
            return 1;
        }
    }
    return 0;
#endif
}

static void show_fail(const char *why)
{
    char detail[240];
    detail[0] = 0;
    if (!why || !why[0]) why = "Chromium did not start";
    log_failure_reason(detail, (int)sizeof detail);
    set_status(detail[0] ? detail : why, 1);
    g.phase = PH_FAIL;
    g.phase_ms = g.now;
    g.loading = 0;
    web_log("FAIL: %s", g.status);
    cdp_http_reset();
    cdp_close();
    g.http_op = OP_NONE;
    g.ws_ready = g.casting = g.queued_len = 0;
    g.shot_pending = 0;
    g.q_op = OP_NONE;
}

static void maybe_launch(void)
{
    if (!g.launched) {
#ifndef HMH_HOST
        if (access("/bin/chromium-run", X_OK) != 0) {
            show_fail("/bin/chromium-run is missing from this system");
            return;
        }
#endif
        g.launched = 1;
        g.launch_ms = g.now;
        g.phase = PH_LAUNCH;
        set_status("starting Chromium...", 0);
#ifndef HMH_HOST
        system("/bin/chromium-run about:blank >" CHROMIUM_LOG " 2>&1 &");
#endif
    } else {
        g.phase = PH_LAUNCH;
    }
    g.phase_ms = g.now;
}

/* early bail-out when the runtime is clearly missing (fast, nicer UX) */
static void launch_check_early_fail(void)
{
    char detail[240];
    if (g.now - g.launch_ms < 1200) return;
    if (g.now - g.check_ms < 900) return;
    g.check_ms = g.now;
    if (log_failure_reason(detail, (int)sizeof detail) &&
        strstr(detail, "not installed")) {
        show_fail(detail);
    }
}

/* ---------------------------------------------------------------- */
/* CDP commands                                                     */
/* ---------------------------------------------------------------- */
static void send_shot(void)
{
    if (g.phase != PH_READY || !g.ws_ready || g.shot_pending) return;
    /* Chromium can drop a captureScreenshot issued while the first frame is
     * still being committed; give a freshly navigated page a moment */
    if (g.frames == 0 && g.loading && g.now - g.load_start < 1500) return;
    if (cdp_send("Page.captureScreenshot",
                 "{\"format\":\"jpeg\",\"quality\":70,\"fromSurface\":true}",
                 CB_SHOT) > 0) {
        g.shot_pending = 1;
        g.shot_ms = g.now;
        g.force_shot = 0;
        if (g.frames == 0) web_log("shot requested");
    } else {
        web_log("shot send failed (%s)", cdp_error());
    }
}

static void request_shot(void)
{
    if (g.phase != PH_READY || !g.ws_ready) return;
    if (g.casting || g.shot_pending) { g.force_shot = 1; return; }
    send_shot();
}

static void send_metrics(int force)
{
    char params[160];
    int vw = g.page.w, vh = g.page.h;

    if (vw > MAX_VIEW_W) { vh = vh * MAX_VIEW_W / vw; vw = MAX_VIEW_W; }
    if (vh > MAX_VIEW_H) { vw = vw * MAX_VIEW_H / vh; vh = MAX_VIEW_H; }
    if (vw < 50 || vh < 50) return;
    if (!force && vw == g.vp_w && vh == g.vp_h) return;
    snprintf(params, sizeof params,
             "{\"width\":%d,\"height\":%d,\"deviceScaleFactor\":1,\"mobile\":false}",
             vw, vh);
    if (cdp_send("Emulation.setDeviceMetricsOverride", params, CB_METRICS) > 0) {
        g.vp_w = vw;
        g.vp_h = vh;
        g.force_shot = 1;
    }
}

static void navigate_to(const char *url, int add_hist)
{
    char esc[2600];
    char params[2800];
    char norm[1200];

    if (!url || !url[0]) return;
    normalize_url(url, norm, (int)sizeof norm);
    if (g.phase != PH_READY || !g.ws_ready) {
        str_copy(g.addr, (int)sizeof g.addr, norm);
        return;
    }
    if (cdp_json_escape(norm, esc, (int)sizeof esc) < 0) return;
    snprintf(params, sizeof params, "{\"url\":\"%s\"}", esc);
    if (cdp_send("Page.navigate", params, CB_NAV) <= 0) {
        set_status("cannot send Page.navigate", 1);
        return;
    }
    if (!strncmp(norm, "data:", 5)) g.addr[0] = 0;
    else str_copy(g.addr, (int)sizeof g.addr, norm);
    g.addr_focus = 0;
    g.page_focus = 1;
    g.loading = 1;
    g.load_start = g.now;
    g.progress = 12;
    if (g.ntabs > 0 && g.active >= 0 && g.active < g.ntabs) {
        str_copy(g.tabs[g.active].url, (int)sizeof g.tabs[0].url, norm);
        str_copy(g.tabs[g.active].title, (int)sizeof g.tabs[0].title, "Loading...");
    }
    g.welcome = 0;
    if (add_hist) hist_add("", norm);
    g.last_tabs_ms = 0;
}

static void send_mouse(const char *type, int x, int y, int buttons, int click_count)
{
    char params[256];
    if (!strcmp(type, "mouseMoved"))
        snprintf(params, sizeof params,
                 "{\"type\":\"mouseMoved\",\"x\":%d,\"y\":%d,\"buttons\":%d}",
                 x, y, buttons);
    else
        snprintf(params, sizeof params,
                 "{\"type\":\"%s\",\"x\":%d,\"y\":%d,\"button\":\"left\","
                 "\"buttons\":%d,\"clickCount\":%d}",
                 type, x, y, buttons, click_count);
    cdp_send("Input.dispatchMouseEvent", params, 0);
}

static void send_wheel(int x, int y, int dx, int dy)
{
    char params[256];
    snprintf(params, sizeof params,
             "{\"type\":\"mouseWheel\",\"x\":%d,\"y\":%d,\"deltaX\":%d,\"deltaY\":%d}",
             x, y, dx, dy);
    cdp_send("Input.dispatchMouseEvent", params, 0);
}

static void send_insert(const char *text)
{
    char esc[64];
    char params[128];
    if (!text || !text[0]) return;
    if (cdp_json_escape(text, esc, (int)sizeof esc) < 0) return;
    snprintf(params, sizeof params, "{\"text\":\"%s\"}", esc);
    cdp_send("Input.insertText", params, 0);
}

typedef struct KeyInfo {
    int code;
    const char *key;
    const char *dom_code;
    int vk;
    const char *text;
} KeyInfo;

static const KeyInfo key_table[] = {
    { K_ENTER,     "Enter",      "Enter",     13, "\r" },
    { K_TAB,       "Tab",        "Tab",        9, NULL },
    { K_BACKSPACE, "Backspace",  "Backspace",  8, NULL },
    { K_ESC,       "Escape",     "Escape",    27, NULL },
    { K_DELETE,    "Delete",     "Delete",    46, NULL },
    { K_HOME,      "Home",       "Home",      36, NULL },
    { K_END,       "End",        "End",       35, NULL },
    { K_LEFT,      "ArrowLeft",  "ArrowLeft", 37, NULL },
    { K_UP,        "ArrowUp",    "ArrowUp",   38, NULL },
    { K_RIGHT,     "ArrowRight", "ArrowRight",39, NULL },
    { K_DOWN,      "ArrowDown",  "ArrowDown", 40, NULL },
    { K_PGUP,      "PageUp",     "PageUp",    33, NULL },
    { K_PGDN,      "PageDown",   "PageDown",  34, NULL }
};

static void send_special_key(int key)
{
    char params[320];
    unsigned i;

    for (i = 0; i < sizeof key_table / sizeof key_table[0]; i++) {
        const KeyInfo *k = &key_table[i];
        if (k->code != key) continue;
        if (k->text)
            snprintf(params, sizeof params,
                     "{\"type\":\"keyDown\",\"key\":\"%s\",\"code\":\"%s\","
                     "\"windowsVirtualKeyCode\":%d,\"text\":\"%s\"}",
                     k->key, k->dom_code, k->vk, k->text);
        else
            snprintf(params, sizeof params,
                     "{\"type\":\"keyDown\",\"key\":\"%s\",\"code\":\"%s\","
                     "\"windowsVirtualKeyCode\":%d}",
                     k->key, k->dom_code, k->vk);
        cdp_send("Input.dispatchKeyEvent", params, 0);
        snprintf(params, sizeof params,
                 "{\"type\":\"keyUp\",\"key\":\"%s\",\"code\":\"%s\","
                 "\"windowsVirtualKeyCode\":%d}",
                 k->key, k->dom_code, k->vk);
        cdp_send("Input.dispatchKeyEvent", params, 0);
        return;
    }
}

/* the size and offset the current screenshot is drawn at */
static void page_display(int sw, int sh, int *ox, int *oy, int *dw, int *dh)
{
    int w, h;
    if (sw <= 0 || sh <= 0) { *dw = *dh = 0; *ox = *oy = 0; return; }
    w = sw;
    h = sh;
    if (w != g.page.w || h != g.page.h) {
        if ((long long)g.page.w * sh <= (long long)g.page.h * sw) {
            w = g.page.w;
            h = (int)((long long)sh * g.page.w / sw);
        } else {
            h = g.page.h;
            w = (int)((long long)sw * g.page.h / sh);
        }
    }
    *dw = w;
    *dh = h;
    *ox = g.page.x + (g.page.w - w) / 2;
    *oy = g.page.y + (g.page.h - h) / 2;
}

/* convert a click position in the app client area to page CSS pixels */
static void page_coord(int x, int y, int *px, int *py)
{
    int sw = g.shot_w > 0 ? g.shot_w : g.vp_w;
    int sh = g.shot_h > 0 ? g.shot_h : g.vp_h;
    int ox, oy, dw, dh;
    page_display(sw, sh, &ox, &oy, &dw, &dh);
    if (dw <= 0 || dh <= 0) { *px = *py = 0; return; }
    *px = clampi((x - ox) * sw / dw, 0, sw - 1);
    *py = clampi((y - oy) * sh / dh, 0, sh - 1);
}

/* ---------------------------------------------------------------- */
/* HTTP state machine                                               */
/* ---------------------------------------------------------------- */
static void http_done(int state);

static void http_start(int op, const char *method, const char *path)
{
    if (g.http_op != OP_NONE) {
        /* one slot queue: tab operations are rare and quick */
        g.q_op = op;
        str_copy(g.q_method, (int)sizeof g.q_method, method);
        str_copy(g.q_path, (int)sizeof g.q_path, path);
        return;
    }
    g.http_op = op;
    g.http_ms = g.now;
    g.probe_ms = g.now;
    if (cdp_http_begin_ex("127.0.0.1", CDP_DEFAULT_PORT, method, path) != 0) {
        http_done(CDP_HTTP_ERROR);
    }
}

static void http_service(void)
{
    int st;
    if (g.http_op == OP_NONE) return;
    st = cdp_http_poll();
    if (st == CDP_HTTP_BUSY) {
        if (g.now - g.http_ms > 6000) {
            cdp_http_reset();
            http_done(CDP_HTTP_ERROR);
        }
        return;
    }
    http_done(st);
}

static void http_followup(void)
{
    if (g.q_op == OP_NONE) return;
    {
        int op = g.q_op;
        char m[8], p[700];
        str_copy(m, (int)sizeof m, g.q_method);
        str_copy(p, (int)sizeof p, g.q_path);
        g.q_op = OP_NONE;
        http_start(op, m, p);
    }
}

/* ---------------------------------------------------------------- */
/* target bookkeeping / connection                                  */
/* ---------------------------------------------------------------- */
static void apply_targets(void)
{
    CdpTarget t[CDP_TARGETS_MAX];
    char prev_id[64];
    int n, i, act = -1;

    n = cdp_parse_targets(cdp_http_body(), t, CDP_TARGETS_MAX);
    prev_id[0] = 0;
    if (g.ntabs > 0 && g.active >= 0 && g.active < g.ntabs)
        str_copy(prev_id, (int)sizeof prev_id, g.tabs[g.active].id);
    if (n > TABS_MAX) n = TABS_MAX;
    memset(g.tabs, 0, sizeof g.tabs);
    for (i = 0; i < n; i++) g.tabs[i] = t[i];
    g.ntabs = n;
    if (n <= 0) { g.active = 0; return; }
    if (g.select_last) { act = n - 1; g.select_last = 0; }
    else if (prev_id[0]) {
        for (i = 0; i < n; i++)
            if (!strcmp(g.tabs[i].id, prev_id)) { act = i; break; }
    }
    if (act < 0) act = clampi(g.active, 0, n - 1);
    g.active = act;

    if (!g.addr_focus && g.tabs[act].url[0] &&
        strncmp(g.tabs[act].url, "data:", 5))
        str_copy(g.addr, (int)sizeof g.addr, g.tabs[act].url);
    if (g.phase == PH_READY && g.tabs[act].url[0])
        g.welcome = (!strcmp(g.tabs[act].url, "about:blank") ||
                     !strncmp(g.tabs[act].url, "data:", 5));
    if (g.phase == PH_READY && g.tabs[act].url[0]) {
        const char *u = g.tabs[act].url;
        const char *ti = g.tabs[act].title;
        if (g.nhist > 0 && g.hpos >= 0 && g.hpos < g.nhist &&
            !strcmp(g.hist[g.hpos].url, u)) {
            hist_title_for_url(u, ti);
        } else if (!g.loading && strncmp(u, "about:", 6) &&
                   strncmp(u, "data:", 5)) {
            hist_add(ti, u);
        }
    }
}

static void connect_to_active(void)
{
    cdp_close();
    g.ws_ready = g.casting = g.queued_len = 0;
    g.shot_w = g.shot_h = 0;
    g.shot_pending = 0;
    if (g.ntabs <= 0 || g.active < 0 || g.active >= g.ntabs ||
        !g.tabs[g.active].ws[0]) {
        show_fail("Chromium reports no usable page target");
        return;
    }
    if (cdp_open(g.tabs[g.active].ws) != 0) {
        show_fail(cdp_error());
        return;
    }
    g.phase = PH_CONNECT;
    g.phase_ms = g.now;
    set_status("connecting to Chromium...", 0);
}

static void on_connected(void)
{
    g.phase = PH_READY;
    g.phase_ms = g.now;
    g.ws_ready = 1;
    web_log("connected: tab=%s page=%dx%d",
            g.tabs[g.active].id, g.page.w, g.page.h);
    cdp_send("Page.enable", NULL, CB_ENABLE);
    send_metrics(1);
    g.casting = cdp_send("Page.startScreencast",
        "{\"format\":\"jpeg\",\"quality\":76,\"everyNthFrame\":1}", CB_CAST) > 0;
    g.last_cast = g.fps_start = g.now;
    g.shown = g.fps = g.last_shown = 0;
    g.force_shot = 1;
    set_status("Ready", 0);
    g.loading = 0;
    g.progress = 100;
    if (!g.ever_navigated) {
        g.ever_navigated = 1;
        if (g.tabs[g.active].url[0] && strcmp(g.tabs[g.active].url, "about:blank") &&
            strncmp(g.tabs[g.active].url, "data:", 5))
            str_copy(g.addr, (int)sizeof g.addr, g.tabs[g.active].url);
    }
    g.welcome = (g.tabs[g.active].url[0] == 0 ||
                 !strcmp(g.tabs[g.active].url, "about:blank") ||
                 !strncmp(g.tabs[g.active].url, "data:", 5));
    request_shot();
}

static void tab_path(char *out, int cap, const char *prefix, int idx)
{
    if (idx < 0 || idx >= g.ntabs) idx = g.active;
    if (idx < 0 || idx >= g.ntabs) { str_copy(out, cap, "/json/list"); return; }
    snprintf(out, (size_t)cap, "%s%s", prefix, g.tabs[idx].id);
}

static void http_done(int state)
{
    int op = g.http_op;
    int ok = (state == CDP_HTTP_DONE && cdp_http_status() == 200);

    g.http_op = OP_NONE;
    switch (op) {
    case OP_PROBE:
        if (ok) {
            apply_targets();
            if (g.ntabs <= 0 && !g.newtab_tried) {
                g.newtab_tried = 1;
                http_start(OP_NEWTAB, "PUT", "/json/new?url=about:blank");
            } else if (g.ntabs <= 0) {
                show_fail("Chromium has no page target");
            } else {
                connect_to_active();
            }
        } else if (g.phase == PH_PROBE) {
            maybe_launch();
        } else if (g.phase == PH_LAUNCH) {
            launch_check_early_fail();
        }
        break;

    case OP_REFRESH:
        if (ok) apply_targets();
        break;

    case OP_CONNECTLIST:
        if (ok) apply_targets();
        if (g.ntabs > 0) connect_to_active();
        else http_start(OP_NEWTAB, "PUT", "/json/new?url=about:blank");
        break;

    case OP_NEWTAB:
        g.select_last = 1;
        http_start(OP_CONNECTLIST, "GET", "/json/list");
        break;

    case OP_CLOSE:
        http_start(OP_CONNECTLIST, "GET", "/json/list");
        break;

    case OP_ACTIVATE:
        http_start(OP_CONNECTLIST, "GET", "/json/list");
        break;

    default:
        break;
    }
    http_followup();
}

/* ---------------------------------------------------------------- */
/* page frame decoding                                              */
/* ---------------------------------------------------------------- */
static void decode_frame(const char *data, int dlen)
{
    if (dlen <= 0) return;
    if (g.b64_cap < (size_t)dlen + 8) {
        unsigned char *nb = (unsigned char *)realloc(g.b64, (size_t)dlen + 8);
        if (!nb) return;
        g.b64 = nb;
        g.b64_cap = (size_t)dlen + 8;
    }
    {
        int n = cdp_base64_decode(data, dlen, g.b64, (int)g.b64_cap);
        int w = 0, h = 0;
        int rc;
        if (n <= 0) {
            web_log("screenshot base64 decode failed (b64=%d)", dlen);
            return;
        }
        rc = jpeg_decode_bgrx_reuse(g.b64, (size_t)n, &w, &h, &g.rgb, &g.rgb_cap);
        if (rc == JPEGDEC_OK) {
            if (g.frames == 0) web_log("first frame %dx%d jpeg=%d", w, h, n);
            g.shot_w = w;
            g.shot_h = h;
            g.frames++;
            g.force_shot = 0;
            wm_invalidate();
        } else {
            web_log("screenshot jpeg decode rc=%d jpeg=%d", rc, n);
        }
    }
}

static void on_reply(int tag, const char *json, int len, void *ud)
{
    (void)ud;
    if (cdp_json_has_error(json, len)) {
        char msg[120] = "";
        cdp_json_get_str(json, len, "message", msg, (int)sizeof msg);
        web_log("reply tag=%d error: %s", tag, msg);
    }
    switch (tag) {
    case CB_SHOT: {
        const char *data;
        int dlen = 0;
        g.shot_pending = 0;
        if (cdp_json_has_error(json, len)) {
            char msg[160] = "";
            cdp_json_get_str(json, len, "message", msg, (int)sizeof msg);
            web_log("screenshot error: %s", msg);
            return;
        }
        if (!cdp_json_find_str(json, len, "data", &data, &dlen)) {
            web_log("screenshot reply without data (%d bytes)", len);
            return;
        }
        if (!g.queued_len && (!g.casting || g.now-g.last_cast>=250)) decode_frame(data, dlen);
        break;
    }
    case CB_CAST: {
        if (cdp_json_has_error(json, len)) g.casting = 0;
        break;
    }
    case CB_NAV:
        if (cdp_json_has_error(json, len)) {
            set_status("navigation failed", 1);
            g.loading = 0;
        }
        break;
    default:
        break;
    }
}

static void on_event(const char *method, const char *json, int len, void *ud)
{
    (void)json;
    (void)len;
    (void)ud;
    if (!strcmp(method, "Page.screencastFrame")) {
        int session, n;
        const char *data;
        char ack[64];
        if (!cdp_frame_session(json, len, &session)) { g.casting = 0; return; }
        snprintf(ack, sizeof ack, "{\"sessionId\":%d}", session);
        if (cdp_send("Page.screencastFrameAck", ack, 0) < 0) { g.casting = 0; return; }
        /* CDP owns the message until this callback returns. ACK every frame
           immediately, but only decompress the newest one in each batch. */
        if (!cdp_json_find_str(json, len, "data", &data, &n) || n <= 0) return;
        if ((size_t)n > g.queued_cap) {
            unsigned char *p = realloc(g.queued, (size_t)n);
            if (!p) return;
            g.queued = p;
            g.queued_cap = n;
        }
        memcpy(g.queued, data, (size_t)n);
        g.queued_len = n;
        g.last_cast = g.now;
        return;
    }
    if (!strcmp(method, "Page.loadEventFired") ||
        !strcmp(method, "Page.frameStoppedLoading")) {
        web_log("page loaded");
        g.loading = 0;
        g.progress = 100;
        g.want_tabs = 1;
        request_shot();
    }
}

/* ---------------------------------------------------------------- */
/* per-frame work                                                   */
/* ---------------------------------------------------------------- */
static void ready_tick(void)
{
    unsigned age;

    if (g.queued_len) {
        decode_frame((const char *)g.queued, g.queued_len);
        g.queued_len = 0;
    }
    send_metrics(0);
    if (g.now - g.fps_start >= 2000) {
        g.fps = (int)(1000u * g.shown / (g.now - g.fps_start));
        if (g.shown > 1) web_log("web: %d fps displayed %dx%d (%s)", g.fps,
            g.shot_w, g.shot_h, g.casting ? "screencast" : "capture");
        g.shown = 0;
        g.fps_start = g.now;
    }

    /* never let the loading bar run forever on pages with no load event */
    if (g.loading && g.now - g.load_start > 12000) {
        g.loading = 0;
        g.progress = 100;
    }
    if (g.loading) {
        int p;
        unsigned el = g.now - g.load_start;
        p = 12 + (int)(el / 30);
        if (p > 92) p = 92;
        if (p > g.progress) g.progress = p;
    }

    if (g.shot_pending && g.now - g.shot_ms > 2500) {
        cdp_cancel_tag(CB_SHOT);
        g.shot_pending = 0;
        web_log("screenshot reply timeout, retrying");
    }
    if (!g.shot_pending) {
        age = g.now - g.shot_ms;
        /* Static pages produce no cast events. Refresh once after resize/input
           or on a quiet connection. Older Chromium can fall back to capture. */
        if ((!g.casting && age >= 33) ||
            (g.now - g.last_cast > 250 && ((g.force_shot && age >= 100) || age > 1500)))
            send_shot();
    }

    if (g.http_op == OP_NONE && g.want_tabs && g.now - g.last_tabs_ms > 400) {
        g.want_tabs = 0;
        g.last_tabs_ms = g.now;
        http_start(OP_REFRESH, "GET", "/json/list");
    } else if (g.http_op == OP_NONE && g.now - g.last_tabs_ms > 5000) {
        g.last_tabs_ms = g.now;
        http_start(OP_REFRESH, "GET", "/json/list");
    }
}

static void tick_impl(unsigned now_ms)
{
    g.now = now_ms;
    if (g.phase == PH_OFF) return;

    if (g.http_op != OP_NONE) http_service();
    if (g.phase == PH_READY || g.phase == PH_CONNECT) cdp_poll();

    switch (g.phase) {
    case PH_PROBE:
        if (g.http_op == OP_NONE && now_ms - g.probe_ms >= 150)
            http_start(OP_PROBE, "GET", "/json/list");
        break;
    case PH_LAUNCH:
        launch_check_early_fail();
        if (now_ms - g.launch_ms >= START_TIMEOUT_MS) {
            char detail[240];
            if (!log_failure_reason(detail, (int)sizeof detail))
                str_copy(detail, (int)sizeof detail,
                         "Chromium did not come up within 22 seconds");
            show_fail(detail);
        } else if (g.http_op == OP_NONE && now_ms - g.probe_ms >= 300) {
            http_start(OP_PROBE, "GET", "/json/list");
        }
        break;
    case PH_CONNECT:
        if (cdp_state() == CDP_READY) {
            g.connect_tries = 0;
            on_connected();
        } else if (cdp_state() == CDP_ERROR) {
            if (++g.connect_tries <= 3 && now_ms - g.phase_ms < 10000) {
                web_log("connect failed (%s), retrying", cdp_error());
                g.phase = PH_PROBE;
                g.probe_ms = 0;
            } else {
                show_fail(cdp_error());
            }
        }
        break;
    case PH_READY:
        if (cdp_state() != CDP_READY) show_fail(cdp_error());
        else ready_tick();
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* layout + drawing                                                 */
/* ---------------------------------------------------------------- */
static void layout(void)
{
    int i, x;

    g.W = wm_client_width();
    g.H = wm_client_height();
    if (g.W < 160) g.W = 160;
    if (g.H < 120) g.H = 120;

    g.tab.x = 0; g.tab.y = 0; g.tab.w = g.W; g.tab.h = TAB_H;
    g.tool.x = 0; g.tool.y = TAB_H; g.tool.w = g.W; g.tool.h = TOOL_H;
    g.page.x = 0;
    g.page.y = wm_fullscreen() && g.phase == PH_READY && !g.welcome && !g.addr_focus
               ? 0 : TAB_H + TOOL_H;
    g.page.w = g.W;
    g.page.h = g.H - g.page.y;
    if (g.page.h < 40) g.page.h = 40;

    /* tab strip: equal tabs until they get too small */
    {
        int n = g.ntabs > 0 ? g.ntabs : 1;
        int avail = g.W - 12 - 30;
        int tw = avail / n;
        if (tw > 180) tw = 180;
        if (tw < 78) tw = 78;
        x = 6;
        g.ntab_drawn = 0;
        for (i = 0; i < g.ntabs; i++) {
            if (x + tw > g.W - 30) break;
            g.tab_rect[i].x = x;
            g.tab_rect[i].y = 3;
            g.tab_rect[i].w = tw;
            g.tab_rect[i].h = TAB_H - 3;
            x += tw + 2;
            g.ntab_drawn++;
        }
        g.plus.x = x + 3; g.plus.y = 6;
        g.plus.w = 24; g.plus.h = TAB_H - 12;
    }

    /* toolbar buttons */
    {
        int by = g.tool.y + 6, bh = TOOL_H - 12;
        int bx = 8;
        int go_w = 44, hist_w = 62;
        int addr_w;
        g.b_back.x = bx; g.b_back.y = by; g.b_back.w = 30; g.b_back.h = bh; bx += 34;
        g.b_fwd.x = bx; g.b_fwd.y = by; g.b_fwd.w = 30; g.b_fwd.h = bh; bx += 34;
        g.b_reload.x = bx; g.b_reload.y = by; g.b_reload.w = 30; g.b_reload.h = bh; bx += 40;
        addr_w = g.W - bx - go_w - hist_w - 20;
        if (addr_w < 60) addr_w = 60;
        g.b_addr.x = bx; g.b_addr.y = by; g.b_addr.w = addr_w; g.b_addr.h = bh;
        bx += addr_w + 6;
        g.b_go.x = bx; g.b_go.y = by; g.b_go.w = go_w; g.b_go.h = bh; bx += go_w + 6;
        g.b_hist.x = bx; g.b_hist.y = by; g.b_hist.w = hist_w; g.b_hist.h = bh;
    }

    /* history panel */
    {
        int hw = g.W - 32;
        int hh = g.page.h - 20;
        if (hw > 620) hw = 620;
        if (hw < 220) hw = g.W - 8;
        if (hh > 520) hh = 520;
        if (hh < 120) hh = g.page.h - 8;
        g.hist_rect.x = (g.W - hw) / 2;
        g.hist_rect.y = g.page.y + 10;
        g.hist_rect.w = hw;
        g.hist_rect.h = hh;
    }

    /* retry button on the failure page */
    g.b_retry.w = 92; g.b_retry.h = 30;
    g.b_retry.x = g.page.x + (g.page.w - g.b_retry.w) / 2;
    g.b_retry.y = g.page.y + g.page.h / 2 + 66;
}

#define COL_BAR      RGB(31, 34, 43)
#define COL_BAR2     RGB(38, 42, 53)
#define COL_TAB_ON   RGB(50, 55, 69)
#define COL_INK      RGB(232, 237, 246)
#define COL_DIM      RGB(148, 158, 175)
#define COL_LINE     RGB(58, 64, 78)
#define COL_FIELD    RGB(20, 22, 29)
#define COL_PAGE     RGB(245, 246, 249)
#define COL_LINK     RGB(58, 110, 220)

static void draw_tab_strip(Canvas *c)
{
    int i;

    rect(c, 0, 0, g.W, TAB_H, COL_BAR);
    for (i = 0; i < g.ntab_drawn && i < g.ntabs; i++) {
        const Rect *r = &g.tab_rect[i];
        int on = (i == g.active);
        unsigned int bg = on ? COL_TAB_ON : mix_color(COL_BAR, COL_INK, 18);
        unsigned int fg = on ? C_WHITE : COL_DIM;
        Rect xr;
        rect_round(c, r->x, r->y, r->w, r->h, 7, bg);
        if (on) rect(c, r->x + 8, r->y + r->h - 3, r->w - 16, 2, theme.accent);
        rect_round(c, r->x + 9, r->y + r->h / 2 - 3, 7, 7, 2,
                   i == 0 ? RGB(90, 170, 250) : RGB(110, 200, 150));
        text_ellipsis(c, r->x + 20, r->y + (r->h - 16) / 2, r->w - 44,
                      g.tabs[i].title[0] ? g.tabs[i].title : "New Tab", fg, 1);
        xr.x = r->x + r->w - 19;
        xr.y = r->y + (r->h - 15) / 2;
        xr.w = 15;
        xr.h = 15;
        draw_close_x(c, &xr, fg);
    }
    /* + new tab */
    {
        int cx = g.plus.x + g.plus.w / 2, cy = g.plus.y + g.plus.h / 2;
        rect_round(c, g.plus.x, g.plus.y, g.plus.w, g.plus.h, 6,
                   mix_color(COL_BAR, COL_INK, 12));
        hline(c, cx - 5, cy, 11, COL_INK);
        vline(c, cx, cy - 5, 11, COL_INK);
    }
    hline(c, 0, TAB_H - 1, g.W, COL_LINE);
}

static void draw_toolbar(Canvas *c)
{
    Button b;
    unsigned int ink = COL_INK;

    rect(c, 0, g.tool.y, g.W, g.tool.h, COL_BAR2);
    hline(c, 0, g.tool.y + g.tool.h - 1, g.W, COL_LINE);

    /* back / forward / reload: small flat buttons */
    {
        Rect r = g.b_back;
        int can_back = (g.nhist > 0 && g.hpos > 0);
        rect_round(c, r.x, r.y, r.w, r.h, 6,
                   mix_color(COL_BAR2, COL_INK, can_back ? 16 : 6));
        draw_arrow(c, &r, -1, can_back ? ink : COL_DIM);
        r = g.b_fwd;
        rect_round(c, r.x, r.y, r.w, r.h, 6,
                   mix_color(COL_BAR2, COL_INK, g.hpos + 1 < g.nhist ? 16 : 6));
        draw_arrow(c, &r, 1, (g.hpos + 1 < g.nhist) ? ink : COL_DIM);
        r = g.b_reload;
        rect_round(c, r.x, r.y, r.w, r.h, 6, mix_color(COL_BAR2, COL_INK, 16));
        draw_reload(c, &r, ink);
    }

    /* address field */
    {
        Rect r = g.b_addr;
        unsigned int fg = g.status_err ? RGB(255, 190, 190) : ink;
        int avail = r.w - 16;
        int tx = r.x + 8;
        int tw = text_w(g.addr, 1);
        const char *shown = g.addr;
        rect_round(c, r.x, r.y, r.w, r.h, 6, COL_FIELD);
        frame(c, r.x, r.y, r.w, r.h, g.addr_focus ? theme.accent : COL_LINE);
        if (!g.addr[0]) {
            text_ellipsis(c, tx, r.y + (r.h - 16) / 2, avail,
                          "Type an address, then press Enter", COL_DIM, 1);
            tw = 0;
        } else {
            if (tw > avail) {
                while (*shown && text_w(shown, 1) > avail) shown++;
                while (*shown && (((unsigned char)*shown) & 0xc0) == 0x80) shown++;
                tx = r.x + 8;
                tw = text_w(shown, 1);
            }
            text(c, tx, r.y + (r.h - 16) / 2, shown, fg, 1);
            if (g.addr_focus && ((g.now / 500) % 2) == 0) {
                int cx = tx + tw;
                if (cx > r.x + r.w - 8) cx = r.x + r.w - 8;
                vline(c, cx, r.y + 5, r.h - 10, ink);
            }
        }
    }

    /* go */
    memset(&b, 0, sizeof b);
    b.x = g.b_go.x; b.y = g.b_go.y; b.w = g.b_go.w; b.h = g.b_go.h;
    b.label = "Go"; b.primary = 1; b.enabled = 1;
    b.hot = in_rect(&g.b_go, g.mx, g.my);
    ui_button(c, &b);

    /* history */
    memset(&b, 0, sizeof b);
    b.x = g.b_hist.x; b.y = g.b_hist.y; b.w = g.b_hist.w; b.h = g.b_hist.h;
    b.label = "History"; b.primary = g.hist_open; b.enabled = 1;
    b.hot = in_rect(&g.b_hist, g.mx, g.my);
    ui_button(c, &b);

    /* loading progress: a thin line along the address field */
    if (g.loading) {
        int pw = g.b_addr.w * clampi(g.progress, 0, 100) / 100;
        rect(c, g.b_addr.x, g.tool.y + g.tool.h - 3, pw, 2, theme.accent);
    }
}

static void draw_page_frame(Canvas *c)
{
    int ox, oy, dw, dh, x, y;
    int sw = g.shot_w, sh = g.shot_h;

    if (!g.rgb || sw <= 0 || sh <= 0) return;
    page_display(sw, sh, &ox, &oy, &dw, &dh);
    if (dw <= 0 || dh <= 0) return;
    if (g.last_shown != g.frames) { g.shown++; g.last_shown = g.frames; }
    if (dw != g.page.w || dh != g.page.h)
        rect(c, g.page.x, g.page.y, g.page.w, g.page.h, RGB(32, 35, 43));
    for (y = 0; y < dh; y++) {
        int sy = (dh == sh) ? y : y * sh / dh;
        const unsigned *row = (const unsigned *)g.rgb + (size_t)sy * sw;
        unsigned *d = c->px + (size_t)(c->oy + oy + y) * c->w + c->ox + ox;
        if (dw == sw) memcpy(d, row, (size_t)dw * sizeof *row);
        else {
            unsigned long long step = ((unsigned long long)sw << 32) / dw;
            for (x = 0; x < dw; x++) d[x] = row[x * step >> 32];
        }
    }
}

static void draw_status_page(Canvas *c)
{
    Rect r = g.page;
    int cx = r.x + r.w / 2;
    int cy = r.y + r.h / 2;

    rect(c, r.x, r.y, r.w, r.h, RGB(24, 26, 33));
    if (g.phase == PH_FAIL) {
        int y;
        text_center(c, cx, cy - 96, "Chromium is not available", RGB(255, 170, 160), 2);
        y = cy - 56;
        y = draw_wrapped(c, r.x + (r.w > 620 ? (r.w - 600) / 2 : 20), y,
                         r.w > 620 ? 600 : r.w - 40,
                         g.status[0] ? g.status : "unknown error", COL_DIM, 1, 3);
        y += 24;
        text_center(c, cx, y, "The Web app needs the Chromium runtime bundle.", COL_DIM, 1);
        y += 20;
        text_center(c, cx, y, "Install it once with:  chromium-install", COL_DIM, 1);
        {
            Button b;
            memset(&b, 0, sizeof b);
            b.x = g.b_retry.x; b.y = g.b_retry.y;
            b.w = g.b_retry.w; b.h = g.b_retry.h;
            b.label = "Retry"; b.primary = 1; b.enabled = 1;
            b.hot = in_rect(&g.b_retry, g.mx, g.my);
            ui_button(c, &b);
        }
        return;
    }

    draw_spinner(c, cx, cy - 70, 14, g.now, theme.accent);
    if (g.phase == PH_PROBE)
        text_center(c, cx, cy - 24, "looking for Chromium...", COL_INK, 2);
    else if (g.phase == PH_LAUNCH)
        text_center(c, cx, cy - 24, "starting Chromium...", COL_INK, 2);
    else if (g.phase == PH_CONNECT)
        text_center(c, cx, cy - 24, "connecting to Chromium...", COL_INK, 2);
    else
        text_center(c, cx, cy - 24, "loading page...", COL_INK, 2);
    if (g.status[0]) text_center(c, cx, cy + 8, g.status, COL_DIM, 1);
    text_center(c, cx, cy + 40,
                "The first start takes a few seconds (font cache, first run).",
                COL_DIM, 1);
    if (g.phase == PH_LAUNCH)
        text_center(c, cx, cy + 60,
                    "The desktop stays responsive while Chromium starts.",
                    COL_DIM, 1);
}

static void hist_open_nav(int idx)
{
    if (idx < 0 || idx >= g.nhist) return;
    g.hist_sel = idx;
    g.hpos = idx;
    g.hist_open = 0;
#ifdef HMH_HOST
    {
        web_fake_navigate(g.hist[idx].url, 0);
    }
#else
    navigate_to(g.hist[idx].url, 0);
#endif
}

static void draw_history(Canvas *c)
{
    Rect r = g.hist_rect;
    int rows, row_h = 34, i;

    rect_alpha(c, g.page.x, g.page.y, g.page.w, g.page.h, RGB(0, 0, 0), 150);
    ui_card(c, r.x, r.y, r.w, r.h);
    text(c, r.x + 14, r.y + 12, "History", theme.accent, 2);
    {
        Rect xr;
        xr.x = r.x + r.w - 30;
        xr.y = r.y + 12;
        xr.w = 18;
        xr.h = 18;
        draw_close_x(c, &xr, COL_DIM);
    }
    hline(c, r.x + 40, r.y + 36, r.w - 54, theme.border);

    rows = (r.h - 52) / row_h;
    if (g.hist_scroll > g.nhist - 1) g.hist_scroll = g.nhist - 1;
    if (g.hist_scroll < 0) g.hist_scroll = 0;
    if (g.nhist <= 0) {
        text(c, r.x + 14, r.y + 52, "No pages visited yet.", COL_DIM, 1);
        return;
    }
    for (i = 0; i < rows; i++) {
        int idx = g.nhist - 1 - g.hist_scroll - i;
        Rect row;
        unsigned int fg;
        if (idx < 0) break;
        row.x = r.x + 8;
        row.y = r.y + 44 + i * row_h;
        row.w = r.w - 16;
        row.h = row_h - 2;
        if (row.y + row.h > r.y + r.h - 6) break;
        fg = (idx == g.hist_sel) ? theme.accent : COL_INK;
        if (idx == g.hist_sel || in_rect(&row, g.mx, g.my))
            rect_round(c, row.x, row.y, row.w, row.h, 6, theme.panel2);
        text_ellipsis(c, row.x + 10, row.y + 3, row.w - 20,
                      g.hist[idx].title[0] ? g.hist[idx].title : g.hist[idx].url,
                      fg, 1);
        text_ellipsis(c, row.x + 10, row.y + 19, row.w - 20,
                      g.hist[idx].url, COL_DIM, 1);
    }
}

#ifdef HMH_HOST
static void draw_fake_page(Canvas *c);


/* host preview: keep the UI fully live without any network */
static void web_fake_select(int idx)
{
    if (idx < 0 || idx >= g.ntabs) return;
    g.active = idx;
    str_copy(g.fake_url, (int)sizeof g.fake_url, g.tabs[idx].url);
    host_of_url(g.fake_url, g.fake_title, (int)sizeof g.fake_title);
    if (!g.fake_title[0]) str_copy(g.fake_title, (int)sizeof g.fake_title, "New Tab");
    str_copy(g.addr, (int)sizeof g.addr, g.tabs[idx].url);
    g.addr_focus = 0;
    g.loading = 0;
    g.progress = 100;
    wm_invalidate();
}

static void web_fake_event(const Event *e)
{
    layout();
    switch (e->type) {
    case EV_MOUSE_MOVE:
        g.mx = e->x;
        g.my = e->y;
        break;
    case EV_MOUSE_DOWN: {
        int x = e->x, y = e->y, i, hit = -1;
        g.mx = x;
        g.my = y;
        if (g.hist_open) {
            int row_h = 34, rows, j;
            Rect r = g.hist_rect;
            if (!in_rect(&r, x, y) || (x >= r.x + r.w - 34 && y >= r.y + 8 && y <= r.y + 34)) {
                g.hist_open = 0;
                break;
            }
            rows = (r.h - 52) / row_h;
            for (j = 0; j < rows; j++) {
                int idx = g.nhist - 1 - g.hist_scroll - j;
                Rect row;
                if (idx < 0) break;
                row.x = r.x + 8;
                row.y = r.y + 44 + j * row_h;
                row.w = r.w - 16;
                row.h = row_h - 2;
                if (row.y + row.h > r.y + r.h - 6) break;
                if (in_rect(&row, x, y)) { hist_open_nav(idx); return; }
            }
            break;
        }
        if (g.page.y && in_rect(&g.b_hist, x, y)) {
            g.hist_open = !g.hist_open;
            g.hist_scroll = 0;
            g.hist_sel = -1;
            break;
        }
        if (g.page.y && y < TAB_H) {
            for (i = 0; i < g.ntab_drawn && i < g.ntabs; i++) {
                Rect r = g.tab_rect[i];
                if (x >= r.x + r.w - 22 && x < r.x + r.w - 4 &&
                    y >= r.y + 4 && y < r.y + r.h - 4) {
                    if (g.ntabs > 1) {
                        memmove(&g.tabs[i], &g.tabs[i + 1],
                                sizeof(CdpTarget) * (size_t)(g.ntabs - i - 1));
                        g.ntabs--;
                        if (g.active >= g.ntabs) g.active = g.ntabs - 1;
                        if (g.active > i) g.active--;
                        web_fake_select(g.active);
                    }
                    return;
                }
                if (in_rect(&r, x, y)) hit = i;
            }
            if (hit >= 0) { web_fake_select(hit); return; }
            if (in_rect(&g.plus, x, y) && g.ntabs < TABS_MAX) {
                memset(&g.tabs[g.ntabs], 0, sizeof g.tabs[0]);
                str_copy(g.tabs[g.ntabs].id, (int)sizeof g.tabs[0].id, "fake-tab");
                str_copy(g.tabs[g.ntabs].title, (int)sizeof g.tabs[0].title, "New Tab");
                str_copy(g.tabs[g.ntabs].url, (int)sizeof g.tabs[0].url, "about:blank");
                g.ntabs++;
                web_fake_select(g.ntabs - 1);
            }
            break;
        }
        if (g.page.y && y < g.tool.y + g.tool.h) {
            if (in_rect(&g.b_back, x, y)) {
                if (g.hpos > 0) { g.hpos--; g.hist_open = 0; web_fake_navigate(g.hist[g.hpos].url, 0); }
                break;
            }
            if (in_rect(&g.b_fwd, x, y)) {
                if (g.hpos + 1 < g.nhist) { g.hpos++; g.hist_open = 0; web_fake_navigate(g.hist[g.hpos].url, 0); }
                break;
            }
            if (in_rect(&g.b_reload, x, y)) {
                web_fake_navigate(g.fake_url, 0);
                break;
            }
            if (in_rect(&g.b_addr, x, y)) {
                g.addr_focus = 1;
                g.addr_sel = 1;
                g.page_focus = 0;
                break;
            }
            if (in_rect(&g.b_go, x, y)) { web_fake_navigate(g.addr, 1); break; }
            break;
        }
        if (in_rect(&g.page, x, y)) {
            g.addr_focus = 0;
            g.page_focus = 1;
        }
        break;
    }
    case EV_MOUSE_UP:
        break;
    case EV_WHEEL:
        if (g.hist_open) {
            g.hist_scroll += e->delta;
            if (g.hist_scroll < 0) g.hist_scroll = 0;
        }
        break;
    case EV_KEY:
        if (e->key == K_F5) { web_fake_navigate(g.fake_url, 0); break; }
        if ((e->mods & MOD_CTRL) && (e->key == 'l' || e->key == 'L')) {
            g.addr_focus = 1;
            g.addr_sel = 1;
            g.page_focus = 0;
            break;
        }
        if (g.hist_open) {
            if (e->key == K_ESC) g.hist_open = 0;
            else if (e->key == K_UP && g.hist_sel < g.nhist - 1) g.hist_sel++;
            else if (e->key == K_DOWN && g.hist_sel > 0) g.hist_sel--;
            else if (e->key == K_ENTER && g.hist_sel >= 0) hist_open_nav(g.hist_sel);
            break;
        }
        if (g.addr_focus) key_addr(e);
        break;
    default:
        break;
    }
}

static void web_fake_navigate(const char *from, int add_hist)
{
    char url[400], title[120];

    normalize_url(from, url, (int)sizeof url);
    title[0] = 0;
    host_of_url(url, title, (int)sizeof title);
    if (!title[0]) str_copy(title, (int)sizeof title, "New Tab");
    str_copy(g.fake_url, (int)sizeof g.fake_url, url);
    str_copy(g.fake_title, (int)sizeof g.fake_title, title);
    str_copy(g.addr, (int)sizeof g.addr, url);
    g.addr_focus = 0;
    g.page_focus = 1;
    g.loading = 0;
    g.progress = 100;
    if (g.ntabs > 0) {
        str_copy(g.tabs[g.active].url, (int)sizeof g.tabs[0].url, url);
        str_copy(g.tabs[g.active].title, (int)sizeof g.tabs[0].title, title);
    }
    if (add_hist) hist_add(title, url);
    else hist_title_for_url(url, title);
    wm_invalidate();
}

static void draw_fake_page(Canvas *c)
{
    Rect r = g.page;
    int cx = r.x + r.w / 2;
    int y;
    unsigned int fake = mix_color(COL_DIM, COL_INK, 120);

    rect(c, r.x, r.y, r.w, r.h, COL_PAGE);
    /* a little site header so it looks like a real page */
    rect(c, r.x, r.y, r.w, 44, RGB(236, 239, 244));
    text(c, r.x + 18, r.y + 14, "HMH OS  /  Web", RGB(60, 66, 80), 1);
    text_right(c, r.x + r.w - 18, r.y + 14, "preview build", fake, 1);

    y = r.y + (r.h > 420 ? 96 : 40);
    text_center(c, cx, y, g.fake_title, RGB(28, 32, 42), 3);
    y += 52;
    text_center(c, cx, y,
                "This domain is for use in illustrative examples in documents.",
                RGB(90, 98, 112), 1);
    y += 22;
    text_center(c, cx, y,
                "You may use this domain in literature without prior coordination.",
                RGB(90, 98, 112), 1);
    y += 42;
    {
        const char *link = "More information...";
        int lw = text_w(link, 1);
        text(c, cx - lw / 2, y, link, COL_LINK, 1);
        hline(c, cx - lw / 2, y + 18, lw, COL_LINK);
    }
    y += 52;
    text_center(c, cx, y, g.fake_url, fake, 1);
    hline(c, r.x + r.w / 4, r.y + r.h - 58, r.w / 2, RGB(220, 224, 230));
    text_center(c, cx, r.y + r.h - 44,
                "HMH_HOST preview - simulated Chromium page, no network", fake, 1);
}
#endif /* HMH_HOST */

/* the app drawn start page: shown while the tab is still about:blank */
static void draw_welcome(Canvas *c)
{
    Rect r = g.page;
    int cx = r.x + r.w / 2;
    int cy = r.y + r.h / 2;
    int cardw = r.w > 760 ? 640 : r.w - 40;
    int cardh = r.h > 420 ? 250 : r.h - 30;
    int x0 = cx - cardw / 2;
    int y0 = cy - cardh / 2;
    unsigned int line = COL_DIM;

    rect(c, r.x, r.y, r.w, r.h, RGB(24, 27, 34));
    rect_round(c, x0, y0, cardw, cardh, 14, RGB(34, 38, 48));
    frame(c, x0, y0, cardw, cardh, RGB(58, 64, 78));
    text(c, x0 + 30, y0 + 26, "HMH OS Web", RGB(121, 184, 255), 3);
    text(c, x0 + 30, y0 + 76,
         "A real Chromium engine, driven over the DevTools protocol.", line, 1);
    text(c, x0 + 30, y0 + 106,
         "Type an address in the bar above and press Enter.", line, 1);
    text(c, x0 + 30, y0 + 126,
         "F5 reloads the page.  Mouse and keyboard go to the web page.", line, 1);
    text(c, x0 + 30, y0 + 166,
         "The first start takes a few seconds (font cache, first run).",
         mix_color(line, RGB(24, 27, 34), 70), 1);
    if (g.status_err && g.status[0])
        text(c, x0 + 30, y0 + 196, g.status, RGB(255, 170, 160), 1);
    else
        text(c, x0 + 30, y0 + 196, "Ready - Chromium is running.", line, 1);
}

static void draw(App *a, Canvas *c)
{
    (void)a;
    layout();

    if (g.page.y) {
        rect(c, 0, 0, g.W, g.page.y, RGB(22, 24, 30));
        draw_tab_strip(c);
        draw_toolbar(c);
    }

    if (g.phase == PH_READY) {
        if (g.welcome || !g.rgb)
            rect(c, g.page.x, g.page.y, g.page.w, g.page.h, RGB(32, 35, 43));
        if (g.welcome) draw_welcome(c);
        else if (g.rgb && g.shot_w > 0) draw_page_frame(c);
        else draw_status_page(c);
    } else if (g.phase == PH_FAKE) {
#ifdef HMH_HOST
        draw_fake_page(c);
#else
        draw_status_page(c);
#endif
    } else {
        draw_status_page(c);
    }

    if (g.hist_open) draw_history(c);
}

/* ---------------------------------------------------------------- */
/* actions shared by device and preview                             */
/* ---------------------------------------------------------------- */
static void navigate_from_addr(void)
{
#ifdef HMH_HOST
    {
        web_fake_navigate(g.addr, 1);
    }
    return;
#else
    if (g.phase == PH_READY) {
        navigate_to(g.addr, 1);
        request_shot();
    } else {
        char norm[400];
        normalize_url(g.addr, norm, (int)sizeof norm);
        str_copy(g.addr, (int)sizeof g.addr, norm);
    }
#endif
}

static void go_back(void)
{
    if (g.hpos <= 0) return;
    g.hpos--;
    g.hist_open = 0;
    if (g.hpos < g.nhist) {
#ifdef HMH_HOST
        web_fake_navigate(g.hist[g.hpos].url, 0);
#else
        navigate_to(g.hist[g.hpos].url, 0);
#endif
    }
}

static void go_forward(void)
{
    if (g.hpos + 1 >= g.nhist) return;
    g.hpos++;
    g.hist_open = 0;
#ifdef HMH_HOST
    {
        web_fake_navigate(g.hist[g.hpos].url, 0);
    }
#else
    navigate_to(g.hist[g.hpos].url, 0);
#endif
}

static void key_addr(const Event *e)
{
    int k = e->key;

    if (k == K_ENTER) {
        navigate_from_addr();
        return;
    }
    if (k == K_ESC) {
        if (g.ntabs > 0 && g.active < g.ntabs)
            str_copy(g.addr, (int)sizeof g.addr, g.tabs[g.active].url);
        g.addr_focus = 0;
        g.page_focus = 1;
        return;
    }
    if (k == K_BACKSPACE || k == K_DELETE) {
        int len = (int)strlen(g.addr);
        if (g.addr_sel) {
            g.addr[0] = 0;
            g.addr_sel = 0;
            return;
        }
        if (len > 0) {
            int i = len;
            do { i--; } while (i > 0 && ((unsigned char)g.addr[i] & 0xc0) == 0x80);
            g.addr[i] = 0;
        }
        return;
    }
    if (k >= 32 && k < 127) {
        int len = (int)strlen(g.addr);
        if (g.addr_sel) {
            g.addr[0] = 0;
            len = 0;
            g.addr_sel = 0;
        }
        if (len < (int)sizeof g.addr - 2) {
            g.addr[len] = (char)k;
            g.addr[len + 1] = 0;
        }
    }
}

/* ---------------------------------------------------------------- */
/* mouse / keyboard (device path)                                   */
/* ---------------------------------------------------------------- */
static void page_scroll(int dx, int dy)
{
    int px = 0, py = 0;
    if (g.phase != PH_READY || !g.ws_ready) return;
    page_coord(g.page.x + g.page.w / 2, g.page.y + g.page.h / 2, &px, &py);
    send_wheel(px, py, dx, dy);
    request_shot();
}

static void key_page(const Event *e)
{
    int k = e->key;

    switch (k) {
    case K_PGUP:  page_scroll(0, -(g.page.h * 9 / 10)); break;
    case K_PGDN:  page_scroll(0, g.page.h * 9 / 10); break;
    case K_UP:    page_scroll(0, -120); break;
    case K_DOWN:  page_scroll(0, 120); break;
    case K_LEFT:  page_scroll(-120, 0); break;
    case K_RIGHT: page_scroll(120, 0); break;
    default:
        if (k >= 32 && k < 127) {
            char txt[2];
            txt[0] = (char)k;
            txt[1] = 0;
            if (g.phase == PH_READY && g.ws_ready) send_insert(txt);
            request_shot();
        } else if (k >= K_ENTER) {
            if (g.phase == PH_READY && g.ws_ready) send_special_key(k);
            request_shot();
        }
        break;
    }
}

static void do_reload(void)
{
    if (g.phase != PH_READY || !g.ws_ready) return;
    cdp_send("Page.reload", "{\"ignoreCache\":false}", 0);
    g.loading = 1;
    g.load_start = g.now;
    g.progress = 10;
    request_shot();
}

static void open_tab(void)
{
    if (g.phase != PH_READY) return;
    http_start(OP_NEWTAB, "PUT", "/json/new?url=about:blank");
}

static void close_tab_at(int idx)
{
    char path[700];
    if (g.phase != PH_READY || idx < 0 || idx >= g.ntabs) return;
    tab_path(path, (int)sizeof path, "/json/close/", idx);
    http_start(OP_CLOSE, "GET", path);
}

static void activate_tab(int idx)
{
    char path[700];
    if (idx < 0 || idx >= g.ntabs) return;
    if (g.phase != PH_READY) return;
    g.active = idx;
    tab_path(path, (int)sizeof path, "/json/activate/", idx);
    http_start(OP_ACTIVATE, "GET", path);
    connect_to_active();
}

static void hist_panel_mouse(int x, int y)
{
    Rect r = g.hist_rect;
    int row_h = 34, rows, i;

    if (!in_rect(&r, x, y) ||
        (x >= r.x + r.w - 34 && y >= r.y + 8 && y <= r.y + 34)) {
        g.hist_open = 0;
        return;
    }
    rows = (r.h - 52) / row_h;
    for (i = 0; i < rows; i++) {
        int idx = g.nhist - 1 - g.hist_scroll - i;
        Rect row;
        if (idx < 0) break;
        row.x = r.x + 8;
        row.y = r.y + 44 + i * row_h;
        row.w = r.w - 16;
        row.h = row_h - 2;
        if (row.y + row.h > r.y + r.h - 6) break;
        if (in_rect(&row, x, y)) { hist_open_nav(idx); return; }
    }
}

static void mouse_down(const Event *e)
{
    int x = e->x, y = e->y, i;

    if (g.hist_open) { hist_panel_mouse(x, y); return; }

    if (g.page.y && in_rect(&g.b_hist, x, y)) {
        g.hist_open = !g.hist_open;
        g.hist_scroll = 0;
        g.hist_sel = -1;
        return;
    }

    /* tab strip */
    if (g.page.y && y < TAB_H) {
        for (i = 0; i < g.ntab_drawn && i < g.ntabs; i++) {
            Rect r = g.tab_rect[i];
            if (x >= r.x + r.w - 22 && x < r.x + r.w - 4 &&
                y >= r.y + 4 && y < r.y + r.h - 4) {
                close_tab_at(i);
                return;
            }
        }
        for (i = 0; i < g.ntab_drawn && i < g.ntabs; i++) {
            if (in_rect(&g.tab_rect[i], x, y)) {
                if (i != g.active) activate_tab(i);
                return;
            }
        }
        if (in_rect(&g.plus, x, y)) open_tab();
        return;
    }

    /* toolbar */
    if (g.page.y && y < g.tool.y + g.tool.h) {
        if (in_rect(&g.b_back, x, y)) { go_back(); return; }
        if (in_rect(&g.b_fwd, x, y)) { go_forward(); return; }
        if (in_rect(&g.b_reload, x, y)) { do_reload(); return; }
        if (in_rect(&g.b_addr, x, y)) {
            g.addr_focus = 1;
            g.addr_sel = 1;
            g.page_focus = 0;
            return;
        }
        if (in_rect(&g.b_go, x, y)) { navigate_from_addr(); return; }
        return;
    }

    /* page */
    if (in_rect(&g.page, x, y)) {
        unsigned now = e->now_ms;
        if (g.phase == PH_FAIL) {
            if (in_rect(&g.b_retry, x, y)) {
                g.phase = PH_PROBE;
                g.launched = 0;
                g.newtab_tried = 0;
                g.ever_navigated = 0;
                g.probe_ms = 0;
                g.progress = 0;
                set_status("looking for Chromium...", 0);
            }
            return;
        }
        g.addr_focus = 0;
        g.page_focus = 1;
        {
            int cc = 1;
            if (now - g.last_click_ms < 450 &&
                abs(x - g.last_click_x) < 6 && abs(y - g.last_click_y) < 6)
                cc = g.click_count + 1;
            if (cc > 3) cc = 3;
            g.click_count = cc;
            g.last_click_ms = now;
            g.last_click_x = x;
            g.last_click_y = y;
            g.page_press = 1;
            g.press_count = cc;
            if (g.phase == PH_READY && g.ws_ready) {
                int px = 0, py = 0;
                page_coord(x, y, &px, &py);
                send_mouse("mousePressed", px, py, 1, cc);
                request_shot();
            }
        }
    }
}

static void mouse_up(const Event *e)
{
    if (g.page_press) {
        g.page_press = 0;
        if (g.phase == PH_READY && g.ws_ready) {
            int px = 0, py = 0;
            page_coord(e->x, e->y, &px, &py);
            send_mouse("mouseReleased", px, py, 0, g.press_count);
            request_shot();
        }
    }
}

static void event(App *a, const Event *e)
{
    (void)a;
    g.now = e->now_ms;
#ifdef HMH_HOST
    if (g.phase == PH_FAKE) {
        web_fake_event(e);
        return;
    }
#endif
    layout();

    switch (e->type) {
    case EV_MOUSE_MOVE:
        g.mx = e->x;
        g.my = e->y;
        if (g.phase == PH_READY && g.ws_ready && in_rect(&g.page, e->x, e->y) &&
            g.now - g.move_ms >= 8) {
            int px = 0, py = 0;
            g.move_ms = g.now;
            page_coord(e->x, e->y, &px, &py);
            send_mouse("mouseMoved", px, py, g.page_press ? 1 : 0, 0);
        }
        break;
    case EV_MOUSE_DOWN:
        g.mx = e->x;
        g.my = e->y;
        mouse_down(e);
        break;
    case EV_MOUSE_UP:
        mouse_up(e);
        break;
    case EV_WHEEL:
        if (g.hist_open) {
            g.hist_scroll += e->delta;
            if (g.hist_scroll < 0) g.hist_scroll = 0;
            return;
        }
        if (in_rect(&g.page, e->x, e->y) && g.phase == PH_READY) {
            int px = 0, py = 0;
            page_coord(e->x, e->y, &px, &py);
            send_wheel(px, py, 0, e->delta * 120);
            request_shot();
        }
        break;
    case EV_KEY:
        if (e->key == K_F5) { do_reload(); return; }
        if ((e->mods & MOD_CTRL) && (e->key == 'l' || e->key == 'L')) {
            g.addr_focus = 1;
            g.addr_sel = 1;
            g.page_focus = 0;
            return;
        }
        if (g.hist_open) {
            if (e->key == K_ESC) g.hist_open = 0;
            else if (e->key == K_UP && g.hist_sel < g.nhist - 1) g.hist_sel++;
            else if (e->key == K_DOWN && g.hist_sel > 0) g.hist_sel--;
            else if (e->key == K_ENTER && g.hist_sel >= 0) hist_open_nav(g.hist_sel);
            return;
        }
        if (g.addr_focus) key_addr(e);
        else {
            (void)key_page;
            key_page(e);
        }
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* init / tick / close                                              */
/* ---------------------------------------------------------------- */
static int init(App *a)
{
    if (!g.inited) {
        memset(&g, 0, sizeof g);
        g.inited = 1;
        g.active = 0;
        g.page_focus = 1;
        g.hpos = -1;
        g.hist_sel = -1;
        g.phase = PH_PROBE;
        hist_load();
        cdp_set_handlers(on_reply, on_event, &g);
        str_copy(g.addr, (int)sizeof g.addr, "about:blank");
#ifdef HMH_HOST
        g.phase = PH_FAKE;
        g.ntabs = 2;
        g.active = 0;
        str_copy(g.tabs[0].id, (int)sizeof g.tabs[0].id, "fake-tab-1");
        str_copy(g.tabs[0].title, (int)sizeof g.tabs[0].title, "Example Domain");
        str_copy(g.tabs[0].url, (int)sizeof g.tabs[0].url, "http://example.com/");
        str_copy(g.tabs[1].id, (int)sizeof g.tabs[1].id, "fake-tab-2");
        str_copy(g.tabs[1].title, (int)sizeof g.tabs[1].title, "HMH OS docs");
        str_copy(g.tabs[1].url, (int)sizeof g.tabs[1].url, "http://hmh.local/docs/");
        str_copy(g.addr, (int)sizeof g.addr, "http://example.com/");
        str_copy(g.fake_url, (int)sizeof g.fake_url, "http://example.com/");
        str_copy(g.fake_title, (int)sizeof g.fake_title, "Example Domain");
        hist_add("Example Domain", "http://example.com/");
        hist_add("HMH OS docs", "http://hmh.local/docs/");
        hist_add("Chromium DevTools", "http://127.0.0.1:9222/json/list");
#endif
    }
    if (g.phase == PH_OFF) g.phase = PH_PROBE;
    if (g.phase == PH_PROBE) g.welcome = 1;
    layout();
    a->state = &g;
    a->dirty = 1;
    wm_invalidate();
#ifndef HMH_HOST
    if (g.phase == PH_PROBE && g.http_op == OP_NONE && !g.ws_ready)
        http_start(OP_PROBE, "GET", "/json/list");
#endif
    return 0;
}

static void tick(App *a, unsigned now_ms)
{
    (void)a;
    g.now = now_ms;
#ifdef HMH_HOST
    if (g.phase == PH_FAKE) return;
#endif
    tick_impl(now_ms);
}

static void close_app(App *a)
{
    (void)a;
#ifdef HMH_HOST
    return;
#else
    /* closing the window or switching apps: keep Chromium running (it is
     * a shared service), drop the socket and reconnect lazily */
    cdp_close();
    cdp_http_reset();
    g.http_op = OP_NONE;
    g.q_op = OP_NONE;
    g.shot_pending = 0;
    g.ws_ready = g.casting = g.queued_len = 0;
    g.connect_tries = 0;
    if (g.phase == PH_READY || g.phase == PH_CONNECT) g.phase = PH_PROBE;
#endif
}

App app_web = { "web", "Web (Chromium)", RGB(70, 150, 240),
                init, draw, event, tick, close_app, NULL, 0 };
