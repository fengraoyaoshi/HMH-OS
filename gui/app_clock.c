/* ============================================================
 *  HMH OS - app_clock.c : analog + digital clock
 *
 *  A polished desktop clock.  Everything is laid out from
 *  wm_client_width() / wm_client_height() every frame, so the
 *  window can be resized freely.
 *
 *  Keys:  a  cycle the view: both -> analog -> digital -> both
 * ============================================================ */
#include "gui.h"

#define MODE_BOTH    0
#define MODE_ANALOG  1
#define MODE_DIGITAL 2

typedef struct TimeInfo {
    int year, mon, day, hour, min, sec, wday;
} TimeInfo;

static int g_mode = MODE_BOTH;
static int g_last_sec = -1;

/* ------------------------------------------------------------------ */
/* 60-step direction table (no libm: rotate a unit vector by 6 deg)   */
/* index 0 = +x (3 o'clock), index 45 = up (12 o'clock)               */
/* ------------------------------------------------------------------ */
static double g_ux[60], g_uy[60];
static int g_dirs;

static void dirs_init(void)
{
    if (g_dirs) return;
    const double c = 0.99452189536827329;  /* cos(6 deg) */
    const double s = 0.10452846326765347;  /* sin(6 deg) */
    double x = 1.0, y = 0.0;
    for (int i = 0; i < 60; i++) {
        g_ux[i] = x;
        g_uy[i] = y;
        double nx = x * c - y * s;
        double ny = x * s + y * c;
        x = nx;
        y = ny;
    }
    g_dirs = 1;
}

static int iround(double v) { return (int)(v < 0.0 ? v - 0.5 : v + 0.5); }

/* direction of clock-angle idx (60 units per turn, 0 = 12 o'clock) */
static void dir_at(double idx, double *ux, double *uy)
{
    idx -= 60.0 * (double)(int)(idx / 60.0);
    if (idx < 0.0) idx += 60.0;
    if (idx >= 60.0) idx -= 60.0;
    int i = (int)idx;
    int j = (i + 1) % 60;
    double f = idx - (double)i;
    *ux = g_ux[i] + (g_ux[j] - g_ux[i]) * f;
    *uy = g_uy[i] + (g_uy[j] - g_uy[i]) * f;
}

/* ------------------------------------------------------------------ */
/* integer geometry helpers                                           */
/* ------------------------------------------------------------------ */
static int isqrt_floor(int v)
{
    if (v <= 0) return 0;
    int x = v;
    int y = (x + 1) / 2;
    while (y < x) { x = y; y = (x + v / x) / 2; }
    return x;
}

static void disc(Canvas *c, int cx, int cy, int r, unsigned int col)
{
    if (r < 1) { px(c, cx, cy, col); return; }
    for (int dy = -r; dy <= r; dy++) {
        int dx = isqrt_floor(r * r - dy * dy);
        hline(c, cx - dx, cy + dy, 2 * dx + 1, col);
    }
}

static void ring(Canvas *c, int cx, int cy, int r, int th, unsigned int col)
{
    if (r < 1) return;
    if (th < 1) th = 1;
    int ri = r - th;
    if (ri < 0) ri = 0;
    for (int dy = -r; dy <= r; dy++) {
        int xo = isqrt_floor(r * r - dy * dy);
        if (dy >= -ri && dy <= ri) {
            int xi = isqrt_floor(ri * ri - dy * dy);
            hline(c, cx - xo, cy + dy, xo - xi, col);
            hline(c, cx + xi + 1, cy + dy, xo - xi, col);
        } else {
            hline(c, cx - xo, cy + dy, 2 * xo + 1, col);
        }
    }
}

/* fill a convex quadrilateral given in cyclic order (scanline fill,
   so thick shapes are solid instead of a bundle of 1px lines) */
static void fill_quad(Canvas *c, const int xs[4], const int ys[4], unsigned int col)
{
    int ymin = ys[0], ymax = ys[0];
    for (int i = 1; i < 4; i++) {
        if (ys[i] < ymin) ymin = ys[i];
        if (ys[i] > ymax) ymax = ys[i];
    }
    for (int y = ymin; y <= ymax; y++) {
        int lo = 0, hi = 0, got = 0;
        for (int i = 0; i < 4; i++) {
            int j = (i + 1) & 3;
            int ay = ys[i], by = ys[j];
            if (ay == by) {
                if (y != ay) continue;
                int xa = xs[i], xb = xs[j];
                if (xa > xb) { int tmp = xa; xa = xb; xb = tmp; }
                if (!got) { lo = xa; hi = xb; got = 1; }
                else { if (xa < lo) lo = xa; if (xb > hi) hi = xb; }
            } else {
                int yl = ay < by ? ay : by;
                int yh = ay > by ? ay : by;
                if (y < yl || y > yh) continue;
                int x = xs[i] + (int)(((long long)(xs[j] - xs[i]) * (y - ay)) / (by - ay));
                if (!got) { lo = hi = x; got = 1; }
                else { if (x < lo) lo = x; if (x > hi) hi = x; }
            }
        }
        if (got) hline(c, lo, y, hi - lo + 1, col);
    }
}

/* solid radial bar: ticks, accent marks */
static void radial_rect(Canvas *c, int cx, int cy, double idx,
                        double ra, double rb, double halfw, unsigned int col)
{
    double ux, uy;
    dir_at(idx, &ux, &uy);
    double pxn = -uy, pyn = ux;
    int xs[4], ys[4];
    xs[0] = cx + iround(ux * ra + pxn * halfw);
    ys[0] = cy + iround(uy * ra + pyn * halfw);
    xs[1] = cx + iround(ux * rb + pxn * halfw);
    ys[1] = cy + iround(uy * rb + pyn * halfw);
    xs[2] = cx + iround(ux * rb - pxn * halfw);
    ys[2] = cy + iround(uy * rb - pyn * halfw);
    xs[3] = cx + iround(ux * ra - pxn * halfw);
    ys[3] = cy + iround(uy * ra - pyn * halfw);
    fill_quad(c, xs, ys, col);
}

/* tapered clock hand: wide at the hub, pointed at the tip */
static void draw_hand(Canvas *c, int cx, int cy, double idx, double len,
                      double wbase, double wtip, unsigned int col)
{
    double ux, uy;
    dir_at(idx, &ux, &uy);
    double pxn = -uy, pyn = ux;
    int tipx = cx + iround(ux * len);
    int tipy = cy + iround(uy * len);
    int xs[4], ys[4];
    xs[0] = cx + iround(pxn * wbase);
    ys[0] = cy + iround(pyn * wbase);
    xs[1] = tipx + iround(pxn * wtip);
    ys[1] = tipy + iround(pyn * wtip);
    xs[2] = tipx - iround(pxn * wtip);
    ys[2] = tipy - iround(pyn * wtip);
    xs[3] = cx - iround(pxn * wbase);
    ys[3] = cy - iround(pyn * wbase);
    fill_quad(c, xs, ys, col);
    /* crispen the silhouette with the line primitive */
    line(c, xs[0], ys[0], xs[1], ys[1], col);
    line(c, xs[1], ys[1], xs[2], ys[2], col);
    line(c, xs[2], ys[2], xs[3], ys[3], col);
    line(c, xs[3], ys[3], xs[0], ys[0], col);
}

/* ------------------------------------------------------------------ */
/* text helpers                                                       */
/* ------------------------------------------------------------------ */
static int text_tracked_w(const char *s, int scale, int track)
{
    int n = (int)strlen(s);
    if (n <= 0) return 0;
    return n * 8 * scale + (n - 1) * track;
}

static void text_tracked(Canvas *c, int x, int y, const char *s,
                         unsigned int col, int scale, int track)
{
    for (const char *p = s; *p; p++) {
        char one[2] = { *p, '\0' };
        text(c, x, y, one, col, scale);
        x += 8 * scale + track;
    }
}

static void text_tracked_center(Canvas *c, int cx, int y, const char *s,
                                unsigned int col, int scale, int track)
{
    text_tracked(c, cx - text_tracked_w(s, scale, track) / 2, y, s, col, scale, track);
}

static void upper_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; src[i] != '\0' && i + 1 < cap; i++) {
        char ch = src[i];
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
        dst[i] = ch;
    }
    dst[i] = '\0';
}

/* ------------------------------------------------------------------ */
/* calendar names / formatting                                        */
/* ------------------------------------------------------------------ */
static const char *g_month_full[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};
static const char *g_month_abbr[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};
static const char *g_wday_full[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday",
    "Thursday", "Friday", "Saturday"
};

/* tiny integer formatters - keeps the app free of printf formats */
static int put_uint(char *dst, unsigned int v)
{
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u);
    for (int i = 0; i < n; i++) dst[i] = tmp[n - 1 - i];
    return n;
}

static void put_2digits(char *dst, int v)
{
    dst[0] = (char)('0' + (v / 10) % 10);
    dst[1] = (char)('0' + v % 10);
}

static void fmt_clock(char *buf, int hour, int min, int sec)
{
    put_2digits(buf, hour);
    buf[2] = ':';
    put_2digits(buf + 3, min);
    buf[5] = ':';
    put_2digits(buf + 6, sec);
    buf[8] = '\0';
}

static void fmt_date(char *buf, int day, int year, const char *month)
{
    int n = put_uint(buf, (unsigned int)day);
    size_t ml;
    buf[n++] = ' ';
    ml = strlen(month);
    memcpy(buf + n, month, ml);
    n += (int)ml;
    buf[n++] = ' ';
    n += put_uint(buf + n, (unsigned int)year);
    buf[n] = '\0';
}

static void fmt_uptime(int secs, char *buf)
{
    if (secs < 0) secs = 0;
    int d = secs / 86400;
    int h = (secs / 3600) % 24;
    int m = (secs / 60) % 60;
    int s = secs % 60;
    int n = 0;
    if (d > 0) {
        n += put_uint(buf, (unsigned int)d);
        buf[n++] = 'd';
        buf[n++] = ' ';
    }
    put_2digits(buf + n, h); n += 2;
    buf[n++] = ':';
    put_2digits(buf + n, m); n += 2;
    buf[n++] = ':';
    put_2digits(buf + n, s); n += 2;
    buf[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* analog face                                                        */
/* ------------------------------------------------------------------ */
static void draw_face(Canvas *c, int cx, int cy, int R, const TimeInfo *t)
{
    if (R < 16) return;

    /* dial + bezel */
    disc(c, cx, cy, R, theme.panel);
    ring(c, cx, cy, R, 2, theme.border);
    if (R > 60) ring(c, cx, cy, R - 9, 1, theme.panel2);

    /* ticks: 60 minutes, the 12 hour marks are longer and brighter */
    int tick_out    = R - (R >= 90 ? 4 : 2);
    int tick_in_min = tick_out - (R >= 130 ? 12 : 6);
    int tick_in_hr  = tick_out - (R >= 130 ? 24 : 12);
    double min_half = R >= 150 ? 1.0 : 0.5;
    double hr_half  = R >= 150 ? 2.0 : 1.5;

    for (int i = 0; i < 60; i++) {
        if (i % 5 == 0) continue;
        radial_rect(c, cx, cy, 45.0 + (double)i,
                    (double)tick_in_min, (double)tick_out, min_half, theme.border);
    }
    for (int i = 0; i < 12; i++)
        radial_rect(c, cx, cy, 45.0 + (double)(i * 5),
                    (double)tick_in_hr, (double)tick_out, hr_half, theme.text);

    /* hour numerals, the quarter marks stand out a little */
    int num_scale = R >= 235 ? 3 : (R >= 126 ? 2 : 1);
    static const char *numeral[12] = {
        "12", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11"
    };
    int nr = R * 74 / 100;
    for (int h = 1; h <= 12; h++) {
        double ux, uy;
        dir_at(45.0 + (double)(h * 5), &ux, &uy);
        int tx = cx + iround(ux * (double)nr);
        int ty = cy + iround(uy * (double)nr);
        unsigned int col = (h % 3 == 0) ? theme.text : theme.text_dim;
        text_center(c, tx, ty - 8 * num_scale, numeral[h % 12], col, num_scale);
    }

    /* small brand line, like a real dial */
    if (R >= 130)
        text_tracked_center(c, cx, cy - R * 42 / 100 - 8, "HMH OS", theme.border, 1, 2);

    /* hands: solid tapered wedges, thin accent second hand */
    double h_idx = 45.0 + (double)(t->hour % 12) * 5.0 + (double)t->min / 12.0;
    double m_idx = 45.0 + (double)t->min + (double)t->sec / 60.0;
    double s_idx = 45.0 + (double)t->sec;
    double hwb = R * 0.030, mwb = R * 0.021;
    double hwt = R * 0.008, mwt = R * 0.006;
    if (hwb < 2.5) hwb = 2.5;
    if (mwb < 2.0) mwb = 2.0;
    if (hwt < 1.2) hwt = 1.2;
    if (mwt < 1.0) mwt = 1.0;

    draw_hand(c, cx, cy, h_idx, R * 0.50, hwb, hwt, theme.text);
    draw_hand(c, cx, cy, m_idx, R * 0.74, mwb, mwt, theme.text);

    /* second hand: a line from counterweight to tip, 2px thick */
    {
        double ux, uy;
        dir_at(s_idx, &ux, &uy);
        int tx = cx + iround(ux * R * 0.86);
        int ty = cy + iround(uy * R * 0.86);
        int bx = cx - iround(ux * R * 0.18);
        int by = cy - iround(uy * R * 0.18);
        int adx = tx > bx ? tx - bx : bx - tx;
        int ady = ty > by ? ty - by : by - ty;
        line(c, bx, by, tx, ty, theme.accent);
        if (adx >= ady)
            line(c, bx, by + 1, tx, ty + 1, theme.accent);
        else
            line(c, bx + 1, by, tx + 1, ty, theme.accent);
        disc(c, tx, ty, 3, theme.accent);
        disc(c, bx, by, 4, theme.accent);
    }
    disc(c, cx, cy, R >= 120 ? 7 : 5, theme.text);
    disc(c, cx, cy, R >= 120 ? 3 : 2, theme.accent);
}

/* ------------------------------------------------------------------ */
/* small keyboard hint at the bottom of the card                      */
/* ------------------------------------------------------------------ */
static void draw_hint(Canvas *c, int cx, int y, const char *label)
{
    int kw = 22, kh = 20, gap = 8;
    int tw = text_w(label, 1);
    int x = cx - (kw + gap + tw) / 2;

    rect_round(c, x, y, kw, kh, 4, theme.border);
    rect_round(c, x + 1, y + 1, kw - 2, kh - 2, 3, theme.panel);
    text_center(c, x + kw / 2, y + 2, "A", theme.accent, 1);
    text(c, x + kw + gap, y + 2, label, theme.text_dim, 1);
}

static void day_bar(Canvas *c, int x, int y, int w, int h, int pct)
{
    rect_round(c, x, y, w, h, h / 2, theme.panel);
    if (pct <= 0) return;
    int fw = w * pct / 100;
    if (fw < h) fw = h;
    if (fw > w) fw = w;
    rect_round(c, x, y, fw, h, h / 2, theme.accent);
}

/* ------------------------------------------------------------------ */
/* digital half                                                       */
/* ------------------------------------------------------------------ */
typedef struct DigStyle {
    int ts;             /* font scale of HH:MM:SS   */
    int cap_gap, bar_gap, week_gap, date_gap, sep_gap, prog_gap, row_gap, upt_gap;
    int week_scale, prog_h;
    int block_w;
    int cap_h, time_h, week_h, date_h;
} DigStyle;

static void dig_style(DigStyle *s, int ts, int compact)
{
    memset(s, 0, sizeof *s);
    s->ts = ts;
    s->cap_gap  = compact ? 8  : 16;
    s->bar_gap  = compact ? 8  : 12;
    s->week_gap = compact ? 14 : 24;
    s->date_gap = compact ? 2  : 6;
    s->sep_gap  = compact ? 16 : 28;
    s->prog_gap = compact ? 10 : 18;
    s->row_gap  = compact ? 5  : 8;
    s->upt_gap  = compact ? 10 : 16;
    s->prog_h   = compact ? 4  : 6;
    s->cap_h    = 16;
    s->time_h   = 16 * ts;
    s->date_h   = 32;
    s->block_w  = 64 * ts;

    int ws = compact ? 2 : 3;
    while (ws > 1 && 9 * 8 * ws + 8 * 2 > s->block_w) ws--;
    s->week_scale = ws;
    s->week_h = 16 * ws;
}

static int dig_height(const DigStyle *s)
{
    return s->cap_h + s->cap_gap + s->time_h + s->bar_gap + 3 + s->week_gap
         + s->week_h + s->date_gap + s->date_h + s->sep_gap + 1 + s->prog_gap
         + 16 + s->row_gap + s->prog_h + s->upt_gap + 16;
}

static void draw_digital(Canvas *c, const DigStyle *s, int cx, int top,
                         const TimeInfo *t, int uptime)
{
    int y = top;
    int block_w = s->block_w;
    int left = cx - block_w / 2;

    /* caption */
    text_tracked_center(c, cx, y, "LOCAL TIME", theme.accent, 1, 4);
    y += s->cap_h + s->cap_gap;

    /* HH:MM in text colour, SS in the accent colour */
    {
        char clock[9];
        fmt_clock(clock, t->hour, t->min, t->sec);
        text(c, left, y, clock, theme.text, s->ts);
        text(c, left + 6 * 8 * s->ts, y, clock + 6, theme.accent, s->ts);
    }
    y += s->time_h + s->bar_gap;

    /* short accent rule under the time */
    {
        int bw = block_w / 4;
        if (bw < 40) bw = 40;
        rect(c, cx - bw / 2, y, bw, 3, theme.accent);
    }
    y += 3 + s->week_gap;

    /* weekday */
    {
        char wd[16];
        upper_copy(wd, sizeof wd, g_wday_full[t->wday % 7]);
        text_tracked_center(c, cx, y, wd, theme.text, s->week_scale, 2);
    }
    y += s->week_h + s->date_gap;

    /* date */
    {
        char date[48];
        int ds = 2;
        int mi = (t->mon - 1) % 12;
        if (mi < 0) mi += 12;
        fmt_date(date, t->day, t->year, g_month_full[mi]);
        if (text_w(date, ds) > block_w) {
            fmt_date(date, t->day, t->year, g_month_abbr[mi]);
            if (text_w(date, ds) > block_w) ds = 1;
        }
        text_center(c, cx, y, date, theme.text_dim, ds);
    }
    y += s->date_h + s->sep_gap;

    /* separator */
    hline(c, left + block_w / 8, y, block_w - block_w / 4, theme.border);
    y += 1 + s->prog_gap;

    /* day progress */
    {
        char pbuf[8];
        int pct = (t->hour * 3600 + t->min * 60 + t->sec) * 100 / 86400;
        const char *label = block_w >= 220 ? "DAY PROGRESS" : "DAY";
        int n = put_uint(pbuf, (unsigned int)pct);
        pbuf[n++] = '%';
        pbuf[n] = '\0';
        text_tracked(c, left, y, label, theme.text_dim, 1, 1);
        text_right(c, left + block_w, y, pbuf, theme.accent, 1);
        y += 16 + s->row_gap;
        day_bar(c, left, y, block_w, s->prog_h, pct);
    }
    y += s->prog_h + s->upt_gap;

    /* uptime */
    {
        char up[32];
        fmt_uptime(uptime, up);
        text_tracked(c, left, y, "UPTIME", theme.text_dim, 1, 1);
        text_right(c, left + block_w, y, up, theme.text, 1);
    }
}

/* ------------------------------------------------------------------ */
/* app callbacks                                                      */
/* ------------------------------------------------------------------ */
static int init(App *a)
{
    (void)a;
    dirs_init();
    g_mode = MODE_BOTH;
    g_last_sec = -1;
    return 0;
}

static void draw(App *a, Canvas *c)
{
    (void)a;
    dirs_init();

    int W = wm_client_width();
    int H = wm_client_height();
    if (W < 32 || H < 32) return;

    TimeInfo t;
    sys_now(&t.year, &t.mon, &t.day, &t.hour, &t.min, &t.sec, &t.wday);

    int uptime = sys_uptime_seconds();
    if (uptime < 0) uptime = 0;

    /* soft backdrop */
    gradient_v(c, 0, 0, W, H, theme.panel, theme.bg);

    int m = (W < 640 || H < 420) ? 8 : (W < 900 ? 14 : 20);
    int hx = m, hy = m, hw = W - 2 * m, hh = H - 2 * m;
    if (hw < 8 || hh < 8) return;

    /* rounded card with a 1px border */
    rect_round(c, hx, hy, hw, hh, 16, theme.border);
    rect_round(c, hx + 1, hy + 1, hw - 2, hh - 2, 15, theme.panel2);

    int compact = hh < 420;
    int hint_y = hy + hh - 30;
    int show_hint = hh >= 300;

    if (g_mode == MODE_ANALOG) {
        /* one big face in the middle */
        int pad = hw / 22;
        if (pad < 14) pad = 14;
        if (pad > 40) pad = 40;
        int r = hw / 2 - pad;
        int rv = hh / 2 - pad;
        if (rv > hh / 2 - 36) rv = hh / 2 - 36;
        if (rv < r) r = rv;
        if (r > 0) draw_face(c, hx + hw / 2, hy + hh / 2, r, &t);
        if (show_hint) draw_hint(c, W / 2, hint_y, "Switch view");

    } else if (g_mode == MODE_DIGITAL) {
        /* one big digital block in the middle */
        int ts = 5;
        while (ts > 2 && 64 * ts + 60 > hw) ts--;
        DigStyle st;
        dig_style(&st, ts, compact);
        int bh = dig_height(&st);
        int top = hy + (hh - bh) / 2;
        if (top < hy + 12) top = hy + 12;
        draw_digital(c, &st, W / 2, top, &t, uptime);
        if (show_hint) draw_hint(c, W / 2, hint_y, "Switch view");

    } else {
        /* both: analog on the left, digital on the right */
        int frac = hw >= 700 ? 55 : 52;
        int split = hx + hw * frac / 100;
        if (split < hx + 80) split = hx + 80;

        /* divider, stopped short of the hint footer */
        vline(c, split, hy + 26, hh - 84, theme.border);

        int pad = (split - hx) / 18;
        if (pad < 12) pad = 12;
        if (pad > 34) pad = 34;
        int r = (split - hx) / 2 - pad;
        int rv = hh / 2 - pad;
        if (rv > hh / 2 - 36) rv = hh / 2 - 36;
        if (rv < r) r = rv;
        if (r > 0) draw_face(c, (hx + split) / 2, hy + hh / 2, r, &t);

        int avail = (hx + hw - split) - 48;
        int ts = 5;
        while (ts > 2 && 64 * ts > avail) ts--;
        DigStyle st;
        dig_style(&st, ts, compact);
        int bh = dig_height(&st);
        int cx = split + (hx + hw - split) / 2;
        int top = hy + (hh - bh) / 2;
        if (top < hy + 12) top = hy + 12;
        draw_digital(c, &st, cx, top, &t, uptime);

        if (show_hint) draw_hint(c, W / 2, hint_y, "Switch view");
    }
}

static void event(App *a, const Event *e)
{
    (void)a;
    if (!e) return;
    if (e->type == EV_KEY && (e->key == 'a' || e->key == 'A')) {
        g_mode = (g_mode + 1) % 3;
        g_last_sec = -1;
        wm_invalidate();
    }
}

static void tick(App *a, unsigned now_ms)
{
    (void)a;
    (void)now_ms;
    int sec = 0;
    sys_now(NULL, NULL, NULL, NULL, NULL, &sec, NULL);
    if (sec != g_last_sec) {
        g_last_sec = sec;
        wm_invalidate();
    }
}

static void clock_close(App *a)
{
    (void)a;
    g_last_sec = -1;
}

App app_clock = { "clock", "Clock", RGB(0, 190, 220), init, draw, event, tick, clock_close, NULL, 0 };
