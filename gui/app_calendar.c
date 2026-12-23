/* ============================================================
 *  HMH OS - app_calendar.c : perpetual calendar
 *
 *  Left : month grid (Mon..Sun, 6 rows) with lunar day sub-labels,
 *         today filled with the accent colour, selected day outlined.
 *  Right: full details of the selected day - Gregorian date,
 *         day of year, ISO week, lunar date (1900..2100 table),
 *         zodiac animal and the 24 solar terms (pinyin).
 *
 *  Keys  : arrows move the selection (left/right = 1 day,
 *          up/down = 1 week), PgUp/PgDn = month, Home = today.
 *  Mouse : click a day to select it, click < > Today buttons,
 *          wheel over the grid changes the month.
 * ============================================================ */
#include "gui.h"

/* ---------------------------------------------------------------- */
/* small date helpers: proleptic Gregorian, day 0 = 1970-01-01      */
/* ---------------------------------------------------------------- */
static long days_from_civil(int y, int m, int d)
{
    y -= (m <= 2);
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;                       /* [0, 399] */
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 719468L;
}

static void civil_from_days(long z, int *py, int *pm, int *pd)
{
    z += 719468L;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long y = yoe + era * 400;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    long d = doy - (153 * mp + 2) / 5 + 1;
    long m = mp + (mp < 10 ? 3 : -9);
    *py = (int)(y + (m <= 2));
    *pm = (int)m;
    *pd = (int)d;
}

static int is_leap_year(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int days_in_year(int y) { return 365 + is_leap_year(y); }

static int days_in_month(int y, int m)
{
    static const int md[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12) return 31;
    return md[m - 1] + (m == 2 && is_leap_year(y));
}

/* 0 = Monday .. 6 = Sunday */
static int weekday_mon(long days)
{
    return (int)(((days + 3) % 7 + 7) % 7);
}

static const char *month_name(int m)
{
    static const char *names[12] = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"
    };
    return (m >= 1 && m <= 12) ? names[m - 1] : "?";
}

static const char *month_abbr(int m)
{
    static const char *abbr[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    return (m >= 1 && m <= 12) ? abbr[m - 1] : "???";
}

static const char *weekday_full(int wd)
{
    static const char *names[7] = {
        "Monday", "Tuesday", "Wednesday", "Thursday",
        "Friday", "Saturday", "Sunday"
    };
    return names[((wd % 7) + 7) % 7];
}

/* ISO-8601 week number (and its week-year) */
static int iso_week(int y, int m, int d, int *iso_year)
{
    long days = days_from_civil(y, m, d);
    int wd = weekday_mon(days);
    long thu = days + (3 - wd);                 /* Thursday of this ISO week */
    int ty, tm, td;
    civil_from_days(thu, &ty, &tm, &td);
    long jan1 = days_from_civil(ty, 1, 1);
    *iso_year = ty;
    return (int)((thu - jan1) / 7) + 1;
}

/* ---------------------------------------------------------------- */
/* Lunar calendar (1900..2100)                                      */
/*                                                                  */
/* Each entry encodes one lunar year:                               */
/*   bits 0..3   leap month number (0 = no leap month)              */
/*   bit 16      length of the leap month (1 = 30 days, 0 = 29)     */
/*   bits 4..15  lengths of months 1..12 (1 = 30 days, 0 = 29)      */
/* 1900-01-31 is lunar 1900-01-01.                                  */
/* ---------------------------------------------------------------- */
static const unsigned int lunar_info[201] = {
    0x04bd8,0x04ae0,0x0a570,0x054d5,0x0d260,0x0d950,0x16554,0x056a0,0x09ad0,0x055d2, /* 1900 */
    0x04ae0,0x0a5b6,0x0a4d0,0x0d250,0x1d255,0x0b540,0x0d6a0,0x0ada2,0x095b0,0x14977, /* 1910 */
    0x04970,0x0a4b0,0x0b4b5,0x06a50,0x06d40,0x1ab54,0x02b60,0x09570,0x052f2,0x04970, /* 1920 */
    0x06566,0x0d4a0,0x0ea50,0x06e95,0x05ad0,0x02b60,0x186e3,0x092e0,0x1c8d7,0x0c950, /* 1930 */
    0x0d4a0,0x1d8a6,0x0b550,0x056a0,0x1a5b4,0x025d0,0x092d0,0x0d2b2,0x0a950,0x0b557, /* 1940 */
    0x06ca0,0x0b550,0x15355,0x04da0,0x0a5b0,0x14573,0x052b0,0x0a9a8,0x0e950,0x06aa0, /* 1950 */
    0x0aea6,0x0ab50,0x04b60,0x0aae4,0x0a570,0x05260,0x0f263,0x0d950,0x05b57,0x056a0, /* 1960 */
    0x096d0,0x04dd5,0x04ad0,0x0a4d0,0x0d4d4,0x0d250,0x0d558,0x0b540,0x0b6a0,0x195a6, /* 1970 */
    0x095b0,0x049b0,0x0a974,0x0a4b0,0x0b27a,0x06a50,0x06d40,0x0af46,0x0ab60,0x09570, /* 1980 */
    0x04af5,0x04970,0x064b0,0x074a3,0x0ea50,0x06b58,0x055c0,0x0ab60,0x096d5,0x092e0, /* 1990 */
    0x0c960,0x0d954,0x0d4a0,0x0da50,0x07552,0x056a0,0x0abb7,0x025d0,0x092d0,0x0cab5, /* 2000 */
    0x0a950,0x0b4a0,0x0baa4,0x0ad50,0x055d9,0x04ba0,0x0a5b0,0x15176,0x052b0,0x0a930, /* 2010 */
    0x07954,0x06aa0,0x0ad50,0x05b52,0x04b60,0x0a6e6,0x0a4e0,0x0d260,0x0ea65,0x0d530, /* 2020 */
    0x05aa0,0x076a3,0x096d0,0x04afb,0x04ad0,0x0a4d0,0x1d0b6,0x0d250,0x0d520,0x0dd45, /* 2030 */
    0x0b5a0,0x056d0,0x055b2,0x049b0,0x0a577,0x0a4b0,0x0aa50,0x1b255,0x06d20,0x0ada0, /* 2040 */
    0x14b63,0x09370,0x049f8,0x04970,0x064b0,0x168a6,0x0ea50,0x06b20,0x1a6c4,0x0aae0, /* 2050 */
    0x0a2e0,0x0d2e3,0x0c960,0x0d557,0x0d4a0,0x0da50,0x05d55,0x056a0,0x0a6d0,0x055d4, /* 2060 */
    0x052d0,0x0a9b8,0x0a950,0x0b4a0,0x0b6a6,0x0ad50,0x055a0,0x0aba4,0x0a5b0,0x052b0, /* 2070 */
    0x0b273,0x06930,0x07337,0x06aa0,0x0ad50,0x14b55,0x04b60,0x0a570,0x054e4,0x0d160, /* 2080 */
    0x0e968,0x0d520,0x0daa0,0x16aa6,0x056d0,0x04ae0,0x0a9d4,0x0a2d0,0x0d150,0x0f252, /* 2090 */
    0x0d520                                                                          /* 2100 */
};

typedef struct LunarDate {
    int year, month, day, leap;
} LunarDate;

static int lunar_leap_month(int ly)
{
    return (int)(lunar_info[ly - 1900] & 0xfu);
}

static int lunar_leap_days(int ly)
{
    if (!lunar_leap_month(ly)) return 0;
    return (lunar_info[ly - 1900] & 0x10000u) ? 30 : 29;
}

static int lunar_month_days(int ly, int lm)
{
    return (lunar_info[ly - 1900] & (0x10000u >> lm)) ? 30 : 29;
}

static int lunar_year_days(int ly)
{
    unsigned int v = lunar_info[ly - 1900];
    int sum = 348;
    unsigned int bit;
    for (bit = 0x8000u; bit >= 0x10u; bit >>= 1)
        if (v & bit) sum++;
    return sum + lunar_leap_days(ly);
}

static int solar_to_lunar(int y, int m, int d, LunarDate *out)
{
    long off;
    int ly, leap, lm, leap_now;

    if (y < 1900 || y > 2100) return 0;
    off = days_from_civil(y, m, d) - days_from_civil(1900, 1, 31);
    if (off < 0) return 0;

    ly = 1900;
    while (ly <= 2100) {
        int yd = lunar_year_days(ly);
        if (off < yd) break;
        off -= yd;
        ly++;
    }
    if (ly > 2100) return 0;

    leap = lunar_leap_month(ly);
    lm = 1;
    leap_now = 0;
    for (;;) {
        int md = leap_now ? lunar_leap_days(ly) : lunar_month_days(ly, lm);
        if (off < md) {
            out->year = ly;
            out->month = lm;
            out->day = (int)off + 1;
            out->leap = leap_now;
            return 1;
        }
        off -= md;
        if (leap_now) {
            leap_now = 0;
            lm++;
        } else if (lm == leap) {
            leap_now = 1;
        } else {
            lm++;
        }
    }
}

static const char *zodiac_name(int lunar_year)
{
    static const char *animals[12] = {
        "Rat", "Ox", "Tiger", "Rabbit", "Dragon", "Snake",
        "Horse", "Goat", "Monkey", "Rooster", "Dog", "Pig"
    };
    return animals[((lunar_year - 1900) % 12 + 12) % 12];
}

/* ---------------------------------------------------------------- */
/* 24 solar terms                                                   */
/*                                                                  */
/* day = floor((year % 100) * 0.2422 + C) - leap correction         */
/* (the four January/February terms use (Y-1)/4, all others Y/4),   */
/* followed by a small table of published one-day corrections.      */
/* ---------------------------------------------------------------- */
static const char *term_name[24] = {
    "Xiaohan", "Dahan", "Lichun", "Yushui", "Jingzhe", "Chunfen",
    "Qingming", "Guyu", "Lixia", "Xiaoman", "Mangzhong", "Xiazhi",
    "Xiaoshu", "Dashu", "Liqiu", "Chushu", "Bailu", "Qiufen",
    "Hanlu", "Shuangjiang", "Lidong", "Xiaoxue", "Daxue", "Dongzhi"
};

/* C constants for the 20th and 21st centuries, January..December */
static const double term_c20[24] = {
    6.11, 20.84, 4.6295, 19.4599, 6.3926, 21.4155,
    5.59, 20.888, 6.318, 21.86, 6.5, 22.20,
    7.928, 23.65, 8.35, 23.95, 8.44, 23.822,
    9.098, 24.218, 8.218, 23.08, 7.9, 22.60
};
static const double term_c21[24] = {
    5.4055, 20.12, 3.87, 18.73, 5.63, 20.646,
    4.81, 20.1, 5.52, 21.04, 5.678, 21.37,
    7.108, 22.83, 7.5, 23.13, 7.646, 23.042,
    8.318, 23.438, 7.438, 22.36, 7.18, 21.94
};

typedef struct TermFix {
    short year;
    signed char term;
    signed char delta;
} TermFix;

static const TermFix term_fix[] = {
    { 1902, 10,  1 }, { 1911,  8,  1 }, { 1918, 23, -1 },
    { 1922, 13,  1 }, { 1925, 12,  1 }, { 1927, 15,  1 },
    { 1928, 11,  1 }, { 1942, 16,  1 }, { 1954, 22,  1 },
    { 1978, 21,  1 }, { 1982,  0,  1 }, { 2002, 14,  1 },
    { 2008,  9,  1 }, { 2016, 12,  1 }, { 2019,  0, -1 },
    { 2021, 23, -1 }, { 2026,  3, -1 }, { 2082,  1,  1 },
    { 2084,  5,  1 }, { 2089, 19,  1 }, { 2089, 20,  1 }
};

static int solar_term_day(int year, int term)
{
    int y = year % 100;
    int l, day, i;
    const double *c = (year >= 2000) ? term_c21 : term_c20;

    if (year < 1900 || year > 2100 || term < 0 || term > 23) return 0;

    if (term <= 3) {
        /* January / February: the leap day of this year is not behind us */
        l = (y == 0) ? -1 : (y - 1) / 4;
    } else {
        l = y / 4;
    }
    day = (int)(y * 0.2422 + c[term]) - l;

    for (i = 0; i < (int)(sizeof term_fix / sizeof term_fix[0]); i++) {
        if (term_fix[i].year == year && term_fix[i].term == term) {
            day += term_fix[i].delta;
            break;
        }
    }
    return day;
}

/* index of the solar term starting on y-m-d, or -1 */
static int solar_term_on(int y, int m, int d)
{
    int t0 = (m - 1) * 2;
    int t;
    for (t = t0; t <= t0 + 1; t++)
        if (solar_term_day(y, t) == d) return t;
    return -1;
}

/* ---------------------------------------------------------------- */
/* application state                                                */
/* ---------------------------------------------------------------- */
#define CAL_MIN_YEAR 1901
#define CAL_MAX_YEAR 2100

typedef struct CalState {
    int today_y, today_m, today_d;
    int sel_y, sel_m, sel_d;
    int view_y, view_m;
} CalState;

static CalState g_cal;

static long clamp_days(long d)
{
    long lo = days_from_civil(CAL_MIN_YEAR, 1, 1);
    long hi = days_from_civil(CAL_MAX_YEAR, 12, 31);
    if (d < lo) d = lo;
    if (d > hi) d = hi;
    return d;
}

static void set_selected(CalState *s, int y, int m, int d)
{
    long days;
    if (m < 1) { m = 12; y--; }
    if (m > 12) { m = 1; y++; }
    if (d < 1) d = 1;
    if (d > days_in_month(y, m)) d = days_in_month(y, m);
    days = clamp_days(days_from_civil(y, m, d));
    civil_from_days(days, &s->sel_y, &s->sel_m, &s->sel_d);
    s->view_y = s->sel_y;
    s->view_m = s->sel_m;
}

static void move_selected_days(CalState *s, long delta)
{
    long days = clamp_days(days_from_civil(s->sel_y, s->sel_m, s->sel_d) + delta);
    civil_from_days(days, &s->sel_y, &s->sel_m, &s->sel_d);
    s->view_y = s->sel_y;
    s->view_m = s->sel_m;
}

static void move_selected_months(CalState *s, int delta)
{
    int y = s->view_y, m = s->view_m + delta;
    int d = s->sel_d;
    while (m < 1) { m += 12; y--; }
    while (m > 12) { m -= 12; y++; }
    if (y < CAL_MIN_YEAR) { y = CAL_MIN_YEAR; m = 1; }
    if (y > CAL_MAX_YEAR) { y = CAL_MAX_YEAR; m = 12; }
    if (d > days_in_month(y, m)) d = days_in_month(y, m);
    if (d < 1) d = 1;
    set_selected(s, y, m, d);
}

/* ---------------------------------------------------------------- */
/* geometry                                                         */
/* ---------------------------------------------------------------- */
#define CAL_PAD      16
#define CAL_GAP      12
#define CAL_INNER    20

typedef struct CalLayout {
    int w, h;
    int card_x, card_y, card_w, card_h;
    int right_x, right_y, right_w, right_h;
    int grid_x, grid_y, cell_w, cell_h;
    int btn_x_prev, btn_x_next, btn_x_today, btn_w_today;
    int btn_y, btn_h;
} CalLayout;

static void cal_layout(CalLayout *l, int w, int h)
{
    int right_w, inner_w;

    memset(l, 0, sizeof *l);
    l->w = w;
    l->h = h;

    right_w = (w >= 880) ? 296 : w / 3;
    if (right_w < 200) right_w = 200;
    if (right_w > w / 2) right_w = w / 2;

    l->card_x = CAL_PAD;
    l->card_y = CAL_PAD;
    l->card_w = w - 2 * CAL_PAD - CAL_GAP - right_w;
    l->card_h = h - 2 * CAL_PAD;
    if (l->card_w < 320) l->card_w = 320;

    l->right_x = l->card_x + l->card_w + CAL_GAP;
    l->right_y = l->card_y;
    l->right_w = right_w;
    l->right_h = l->card_h;

    inner_w = l->card_w - 2 * CAL_INNER;
    l->cell_w = inner_w / 7;
    if (l->cell_w < 40) l->cell_w = 40;
    l->grid_x = l->card_x + CAL_INNER + (inner_w - l->cell_w * 7) / 2;
    l->grid_y = l->card_y + 82;
    l->cell_h = (l->card_y + l->card_h - 64 - l->grid_y) / 6;
    if (l->cell_h < 44) l->cell_h = 44;

    l->btn_h = 32;
    l->btn_y = l->card_y + 14;
    l->btn_w_today = 64;
    l->btn_x_next = l->card_x + l->card_w - CAL_INNER - 32;
    l->btn_x_prev = l->btn_x_next - 8 - 32;
    l->btn_x_today = l->btn_x_prev - 8 - l->btn_w_today;
}

/* ---------------------------------------------------------------- */
/* drawing helpers                                                  */
/* ---------------------------------------------------------------- */
static void draw_kv(Canvas *c, int x, int y, int w, const char *key, const char *value)
{
    text(c, x, y + 4, key, theme.text_dim, 1);
    text_right(c, x + w, y + 4, value, theme.text, 1);
}

static void draw_round_outline(Canvas *c, int x, int y, int w, int h, int rad, unsigned int col)
{
    rect_round(c, x, y, w, h, rad, col);
}

static void draw_month_grid(Canvas *c, CalState *s, const CalLayout *l)
{
    static const char *wd[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
    int i, row, col;
    long first, start;
    int wd0;

    ui_card(c, l->card_x, l->card_y, l->card_w, l->card_h);

    /* month title */
    {
        int x0 = l->card_x + CAL_INNER;
        const char *mn = month_name(s->view_m);
        char year[16];
        snprintf(year, sizeof year, "%d", s->view_y);
        text(c, x0, l->card_y + 14, mn, theme.text, 2);
        text(c, x0 + text_w(mn, 2) + 8, l->card_y + 14, year, theme.accent, 2);
    }

    /* navigation buttons */
    {
        Button b;
        memset(&b, 0, sizeof b);
        b.h = l->btn_h;
        b.y = l->btn_y;
        b.enabled = 1;

        b.x = l->btn_x_prev;
        b.w = 32;
        b.label = "<";
        ui_button(c, &b);

        b.x = l->btn_x_next;
        b.label = ">";
        ui_button(c, &b);

        b.x = l->btn_x_today;
        b.y = l->btn_y + 2;
        b.w = l->btn_w_today;
        b.h = l->btn_h - 4;
        b.label = "Today";
        ui_button(c, &b);
    }

    hline(c, l->card_x + CAL_INNER, l->card_y + 54, l->card_w - 2 * CAL_INNER, theme.border);

    /* weekday header */
    for (i = 0; i < 7; i++) {
        int cx = l->grid_x + i * l->cell_w + l->cell_w / 2;
        text_center(c, cx, l->card_y + 60, wd[i],
                    (i >= 5) ? theme.accent2 : theme.text_dim, 1);
    }

    /* day cells */
    first = days_from_civil(s->view_y, s->view_m, 1);
    wd0 = weekday_mon(first);
    start = first - wd0;

    for (row = 0; row < 6; row++) {
        for (col = 0; col < 7; col++) {
            long dd = start + row * 7 + col;
            int cy, cm, cd;
            int cx = l->grid_x + col * l->cell_w;
            int cyy = l->grid_y + row * l->cell_h;
            int in_month, is_today, is_sel;
            unsigned int num_col;
            char buf[40];
            LunarDate lu = { 0, 0, 0, 0 };

            civil_from_days(dd, &cy, &cm, &cd);
            in_month = (cy == s->view_y && cm == s->view_m);
            is_today = (cy == s->today_y && cm == s->today_m && cd == s->today_d);
            is_sel = (cy == s->sel_y && cm == s->sel_m && cd == s->sel_d);

            /* cell background */
            if (is_sel) {
                draw_round_outline(c, cx + 2, cyy + 2, l->cell_w - 4, l->cell_h - 4, 8, theme.text);
                rect_round(c, cx + 4, cyy + 4, l->cell_w - 8, l->cell_h - 8, 6,
                           is_today ? theme.accent : theme.panel);
            } else if (is_today) {
                rect_round(c, cx + 3, cyy + 3, l->cell_w - 6, l->cell_h - 6, 8, theme.accent);
            }

            /* day number */
            if (is_today) num_col = C_BLACK;
            else num_col = in_month ? theme.text : theme.text_dim;
            snprintf(buf, sizeof buf, "%d", cd);
            text_center(c, cx + l->cell_w / 2, cyy + 10, buf, num_col, 2);

            if (!in_month) continue;

            /* lunar month/day under the number */
            if (solar_to_lunar(cy, cm, cd, &lu)) {
                if (lu.leap) snprintf(buf, sizeof buf, "L%d/%d", lu.month, lu.day);
                else         snprintf(buf, sizeof buf, "%d/%d", lu.month, lu.day);
                text_center(c, cx + l->cell_w / 2, cyy + 48, buf,
                            is_today ? RGB(20, 30, 36) : theme.text_dim, 1);
            }

            /* solar term marker */
            if (solar_term_on(cy, cm, cd) >= 0)
                rect_round(c, cx + l->cell_w - 13, cyy + 10, 6, 6, 3,
                           is_today ? C_BLACK : theme.success);
        }
    }

    /* footer: legend + help */
    {
        int x0 = l->card_x + CAL_INNER;
        int fy = l->card_y + l->card_h - 50;
        int lx = x0;

        rect_round(c, lx, fy + 2, 12, 12, 6, theme.accent);
        text(c, lx + 18, fy, "Today", theme.text_dim, 1);
        lx += 18 + text_w("Today", 1) + 24;

        frame(c, lx, fy + 2, 12, 12, theme.text);
        text(c, lx + 18, fy, "Selected", theme.text_dim, 1);
        lx += 18 + text_w("Selected", 1) + 24;

        text(c, lx, fy, "dimmed = other month", theme.text_dim, 1);
        lx += text_w("dimmed = other month", 1) + 24;

        rect_round(c, lx, fy + 3, 10, 10, 5, theme.success);
        text(c, lx + 16, fy, "solar term", theme.text_dim, 1);

        text(c, x0, l->card_y + l->card_h - 28,
             "Click a day - Arrows move - PgUp/PgDn month - Home today", theme.text_dim, 1);
    }
}

static void draw_details(Canvas *c, CalState *s, const CalLayout *l)
{
    int x = l->right_x + CAL_INNER;
    int w = l->right_w - 2 * CAL_INNER;
    int y = l->right_y + 14;
    int bottom = l->right_y + l->right_h;
    int is_today, doy, wd, isoy, isow, quarter, left;
    long sel_days, today_days, diff;
    char buf[64];
    LunarDate lu = { 0, 0, 0, 0 };
    int have_lunar;
    int term;

    sel_days = days_from_civil(s->sel_y, s->sel_m, s->sel_d);
    today_days = days_from_civil(s->today_y, s->today_m, s->today_d);
    diff = sel_days - today_days;
    wd = weekday_mon(sel_days);
    doy = (int)(sel_days - days_from_civil(s->sel_y, 1, 1)) + 1;
    isow = iso_week(s->sel_y, s->sel_m, s->sel_d, &isoy);
    quarter = (s->sel_m - 1) / 3 + 1;
    left = days_in_year(s->sel_y) - doy;
    is_today = (diff == 0);
    have_lunar = solar_to_lunar(s->sel_y, s->sel_m, s->sel_d, &lu);
    term = solar_term_on(s->sel_y, s->sel_m, s->sel_d);

    ui_card(c, l->right_x, l->right_y, l->right_w, l->right_h);

    /* header ------------------------------------------------------ */
    text(c, x, y, "SELECTED DAY", theme.text_dim, 1);
    if (is_today) ui_badge(c, x + w - 54, y - 2, "TODAY", theme.accent);
    y += 22;

    text(c, x, y, weekday_full(wd), theme.accent, 3);
    y += 48;

    snprintf(buf, sizeof buf, "%04d-%02d-%02d", s->sel_y, s->sel_m, s->sel_d);
    text(c, x, y, buf, theme.text, 2);
    y += 36;

    snprintf(buf, sizeof buf, "Day %d of %d", doy, days_in_year(s->sel_y));
    text(c, x, y, buf, theme.text_dim, 1);
    y += 26;

    ui_separator(c, x, y, w);
    y += 16;

    /* gregorian --------------------------------------------------- */
    text(c, x, y, "GREGORIAN", theme.text_dim, 1);
    y += 20;

    snprintf(buf, sizeof buf, "%d", doy);
    draw_kv(c, x, y, w, "Day of year", buf);
    y += 24;

    if (isoy == s->sel_y) snprintf(buf, sizeof buf, "W%02d", isow);
    else                  snprintf(buf, sizeof buf, "W%02d of %d", isow, isoy);
    draw_kv(c, x, y, w, "ISO week", buf);
    y += 24;

    snprintf(buf, sizeof buf, "Q%d", quarter);
    draw_kv(c, x, y, w, "Quarter", buf);
    y += 24;

    snprintf(buf, sizeof buf, "%d", left);
    draw_kv(c, x, y, w, "Days left in year", buf);
    y += 24;

    if (diff == 0) snprintf(buf, sizeof buf, "today");
    else if (diff > 0) snprintf(buf, sizeof buf, "in %ld days", (long)diff);
    else snprintf(buf, sizeof buf, "%ld days ago", (long)-diff);
    draw_kv(c, x, y, w, "From today", buf);
    y += 24;

    y += 8;
    ui_separator(c, x, y, w);
    y += 18;

    /* lunar ------------------------------------------------------- */
    text(c, x, y, "LUNAR CALENDAR", theme.text_dim, 1);
    y += 20;

    if (have_lunar) {
        snprintf(buf, sizeof buf, "Lunar %04d-%02d-%02d%s",
                 lu.year, lu.month, lu.day, lu.leap ? " (leap)" : "");
    } else {
        snprintf(buf, sizeof buf, "Lunar date unavailable");
    }
    text(c, x, y, buf, theme.text, 1);
    y += 22;

    if (have_lunar) {
        char daybuf[32];
        snprintf(daybuf, sizeof daybuf, "day %d", lu.day);
        text(c, x, y, daybuf, theme.accent2, 2);
        textf(c, x + text_w(daybuf, 2) + 6, y + 8, theme.text_dim, 1,
              "of month %d", lu.month);
        y += 40;

        snprintf(buf, sizeof buf, "Zodiac: %s", zodiac_name(lu.year));
        text(c, x, y, buf, theme.text, 2);
        y += 36;
    } else {
        y += 14;
    }

    ui_separator(c, x, y, w);
    y += 16;

    /* solar terms ------------------------------------------------- */
    text(c, x, y, "SOLAR TERM", theme.text_dim, 1);
    y += 20;

    if (term >= 0) {
        text(c, x, y, term_name[term], theme.success, 2);
    } else {
        text(c, x, y, "None today", theme.text_dim, 1);
    }
    y += 36;

    if (y + 48 < bottom) {
        int t;
        text(c, x, y, "THIS MONTH", theme.text_dim, 1);
        y += 20;
        for (t = (s->sel_m - 1) * 2; t <= (s->sel_m - 1) * 2 + 1; t++) {
            int td = solar_term_day(s->sel_y, t);
            int hit = (td == s->sel_d);
            unsigned int name_col = hit ? theme.accent2 : theme.text;
            unsigned int day_col = hit ? theme.accent2 : theme.text_dim;
            char vbuf[64];

            if (hit) rect_round(c, x - 6, y - 2, w + 12, 22, 6, theme.panel2);

            text(c, x, y + 3, term_name[t], name_col, 1);
            snprintf(vbuf, sizeof vbuf, "%s %d", month_abbr(s->sel_m), td);
            text_right(c, x + w, y + 3, vbuf, day_col, 1);
            y += 22;
        }
    }
}

static void draw(App *a, Canvas *c)
{
    CalState *s = (CalState *)a->state;
    CalLayout l;
    int w, h;

    if (!s) return;
    w = wm_client_width();
    h = wm_client_height();
    if (w < 200 || h < 200) return;

    cal_layout(&l, w, h);

    /* window background: a soft vertical gradient behind the cards */
    gradient_v(c, 0, 0, w, h, theme.bg, theme.bg2);

    draw_month_grid(c, s, &l);
    draw_details(c, s, &l);
}

/* ---------------------------------------------------------------- */
/* events                                                           */
/* ---------------------------------------------------------------- */
static int hit_button(const CalLayout *l, int x, int y, int *which)
{
    if (y >= l->btn_y && y < l->btn_y + l->btn_h) {
        if (x >= l->btn_x_prev && x < l->btn_x_prev + 32) { *which = 0; return 1; }
        if (x >= l->btn_x_next && x < l->btn_x_next + 32) { *which = 1; return 1; }
        if (x >= l->btn_x_today && x < l->btn_x_today + l->btn_w_today) { *which = 2; return 1; }
    }
    return 0;
}

static int hit_day(const CalLayout *l, CalState *s, int x, int y)
{
    int col, row;
    long dd;
    int cy, cm, cd;

    if (x < l->grid_x || y < l->grid_y) return 0;
    col = (x - l->grid_x) / l->cell_w;
    row = (y - l->grid_y) / l->cell_h;
    if (col < 0 || col > 6 || row < 0 || row > 5) return 0;

    dd = days_from_civil(s->view_y, s->view_m, 1)
         - weekday_mon(days_from_civil(s->view_y, s->view_m, 1))
         + (long)row * 7 + col;
    civil_from_days(clamp_days(dd), &cy, &cm, &cd);
    set_selected(s, cy, cm, cd);
    return 1;
}

static void event(App *a, const Event *e)
{
    CalState *s = (CalState *)a->state;
    CalLayout l;

    if (!s) return;
    cal_layout(&l, wm_client_width(), wm_client_height());

    switch (e->type) {
    case EV_KEY:
        switch (e->key) {
        case K_LEFT:  move_selected_days(s, -1); break;
        case K_RIGHT: move_selected_days(s, 1); break;
        case K_UP:    move_selected_days(s, -7); break;
        case K_DOWN:  move_selected_days(s, 7); break;
        case K_PGUP:  move_selected_months(s, -1); break;
        case K_PGDN:  move_selected_months(s, 1); break;
        case K_HOME:
            set_selected(s, s->today_y, s->today_m, s->today_d);
            break;
        default: return;
        }
        a->dirty = 1;
        break;

    case EV_MOUSE_DOWN: {
        int which = -1;
        if (hit_button(&l, e->x, e->y, &which)) {
            if (which == 0) move_selected_months(s, -1);
            else if (which == 1) move_selected_months(s, 1);
            else set_selected(s, s->today_y, s->today_m, s->today_d);
            a->dirty = 1;
        } else if (hit_day(&l, s, e->x, e->y)) {
            a->dirty = 1;
        }
        break;
    }

    case EV_WHEEL:
        if (e->delta > 0) move_selected_months(s, 1);
        else if (e->delta < 0) move_selected_months(s, -1);
        a->dirty = 1;
        break;

    default:
        break;
    }
}

/* ---------------------------------------------------------------- */
/* lifecycle                                                        */
/* ---------------------------------------------------------------- */
static int init(App *a)
{
    CalState *s = &g_cal;
    int y, m, d;

    memset(s, 0, sizeof *s);
    sys_now(&y, &m, &d, NULL, NULL, NULL, NULL);
    if (y < CAL_MIN_YEAR) { y = CAL_MIN_YEAR; m = 1; d = 1; }
    if (y > CAL_MAX_YEAR) { y = CAL_MAX_YEAR; m = 12; d = 31; }
    s->today_y = y;
    s->today_m = m;
    s->today_d = d;
    set_selected(s, y, m, d);

    a->state = s;
    a->dirty = 1;
    return 0;
}

static void tick(App *a, unsigned now_ms)
{
    CalState *s = (CalState *)a->state;
    int y, m, d;
    int was_today;

    (void)now_ms;
    if (!s) return;

    sys_now(&y, &m, &d, NULL, NULL, NULL, NULL);
    if (y == s->today_y && m == s->today_m && d == s->today_d) return;

    was_today = (s->sel_y == s->today_y && s->sel_m == s->today_m && s->sel_d == s->today_d);
    s->today_y = y;
    s->today_m = m;
    s->today_d = d;
    if (was_today) set_selected(s, y, m, d);
    a->dirty = 1;
}

static void close(App *a)
{
    (void)a;
}

App app_calendar = { "calendar", "Calendar", RGB(190, 120, 240), init, draw, event, tick, close, NULL, 0 };
