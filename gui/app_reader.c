/* ============================================================
 *  HMH OS - app_reader.c : TXT / Markdown reader
 *
 *  A line based document reader.  Markdown is parsed while the
 *  file is loaded into static memory; nothing is allocated while
 *  drawing.  The visible text and one style byte per byte are
 *  kept side by side, so the renderer only has to draw runs.
 *
 *  Markdown blocks
 *    # / ## / ### / ####   headings (scale 3 / 2 / 1 accent / 1 bold)
 *    - / *                 bullet list, nesting from indentation
 *    1.                    numbered list
 *    >                     blockquote with an accent bar
 *    ``` fence             code block on a panel2 surface
 *    ---                   horizontal rule
 *    **bold**  *italic*  `code`  [text](url)
 *
 *  Keys
 *    Up / Down            scroll one line
 *    PgUp / PgDn          scroll one page
 *    Home / End           beginning / end of the document
 *    + or -               zoom the text (scale 1 / 2)
 *    o                    open the document list
 *    Esc                  close the document list
 *
 *  Mouse
 *    wheel scrolls, the scrollbar can be clicked and dragged,
 *    the Documents button opens the list, clicking a row opens
 *    that file and hovering a link shows its address in the
 *    status bar.
 *
 *  In the host preview build (-DHMH_HOST) a fake /data/docs tree
 *  is used so all screens can be inspected without HMH OS.
 * ============================================================ */
#define _GNU_SOURCE
#include "gui.h"

#include <stdlib.h>
#include <string.h>

#ifndef HMH_HOST
#include <dirent.h>
#include <sys/stat.h>
#endif

/* ---------------------------------------------------------------- */
/* limits                                                            */
/* ---------------------------------------------------------------- */
#define DOC_MAX_BYTES   (512 * 1024)    /* hard input cap              */
#define MAX_LINES       16384
#define MAX_ROWS        24000
#define MAX_LINKS       128
#define URL_BUF_SIZE    16384
#define MAX_DOCS        24
#define NAME_LEN        96
#define PATH_LEN        256
#define DOCS_DIR        "/data/docs"

#define HEAD_H          66
#define STATUS_H        32
#define MX              36
#define SB_W            8

/* line types */
enum {
    LT_BLANK = 0,
    LT_TEXT,
    LT_H1,
    LT_H2,
    LT_H3,
    LT_H4,
    LT_BULLET,
    LT_ORDERED,
    LT_QUOTE,
    LT_CODE,
    LT_HR
};

/* inline style bits */
#define ST_BOLD   1
#define ST_ITAL   2
#define ST_CODE   4
#define ST_LINK   8

/* ---------------------------------------------------------------- */
/* built-in documents                                                */
/* ---------------------------------------------------------------- */
static const char demo_doc[] =
"# HMH OS Reader\n"
"A tiny **TXT / Markdown** reader for [HMH OS](https://hmh.os), drawn\n"
"straight into the framebuffer.\n"
"一个自制操作系统上的 **TXT / Markdown** 阅读器，直接绘制在帧缓冲上。\n"
"\n"
"The whole document is loaded into memory, split into lines and re-flowed\n"
"to the window width. Scrolling, zooming and wrapping never allocate a\n"
"single byte while drawing.\n"
"\n"
"## Features / 功能\n"
"- UTF-8 text: 8x16 ASCII and 16x16 CJK glyphs share one renderer\n"
"  - nested bullet: **bold**, *italic* and `inline code` in one line\n"
"- Headings, bullet and numbered lists, quotes, code fences and rules\n"
"- 中英文混排，中文标点：，。！？；：\n"
"- Scroll by wheel, arrows or page keys; zoom with + and -\n"
"\n"
"### Keyboard / 键盘\n"
"1. Arrow keys scroll one line at a time.\n"
"2. Page Up and Page Down move a whole page.\n"
"3. Press + or - to zoom the text, Home and End jump to the ends.\n"
"4. Press o for the document list and Esc to close it.\n"
"\n"
"> Reading is a conversation between the writer and the reader.\n"
"> 阅读是作者与读者之间的一场对话。\n"
"\n"
"### Markdown demo\n"
"```c\n"
"/* every line is classified while the file is loaded */\n"
"static void parse_line(const char *s, int n, int md);\n"
"static void reflow(void);\n"
"```\n"
"\n"
"---\n"
"\n"
"#### More about HMH OS\n"
"HMH OS boots a Linux kernel and draws its desktop with a single C file.\n"
"Each application exports an **App** struct: init, draw, event, tick and\n"
"close. The system toolkit supplies the canvas, the widgets and the UTF-8\n"
"font, so an app only has to describe its own screen.\n"
"HMH 系统直接启动 Linux 内核并绘制自己的桌面，每个应用只导出\n"
"一个 **App** 结构：init、draw、event、tick 和 close。\n"
"\n"
"### A note on links\n"
"Links such as [the HMH OS documentation](https://hmh.os/docs) are drawn\n"
"in the accent colour and underlined; hover one with the mouse and the\n"
"status bar shows the address. 将鼠标移到链接上，状态栏会显示地址。\n"
"\n"
"---\n"
"\n"
"*Made with the HMH OS toolkit.*\n";

static const char sample_welcome[] =
"# Welcome to HMH OS\n"
"HMH OS is a small, self-made operating system. It boots a Linux kernel\n"
"straight into a framebuffer GUI: no X11, no toolkit and no external\n"
"graphics libraries.\n"
"\n"
"## 欢迎使用 HMH 系统\n"
"HMH 系统是一个自制的图形操作系统。所有界面都直接绘制在帧缓冲上，\n"
"每个应用都是独立的 C 文件，共享同一个画布。\n"
"\n"
"- English and Chinese share one text renderer\n"
"- 中英文共用同一个文本渲染器\n"
"- The reader wraps long lines to the window width\n"
"\n"
"> This file lives in /data/docs.\n"
"> 这个文件位于 /data/docs 目录。\n"
"\n"
"Open `notes.txt` next to see plain text without any Markdown.\n";

static const char sample_notes[] =
"Reader notes - plain text mode\n"
"阅读器笔记 - 纯文本模式\n"
"\n"
"This file has no Markdown: every line is shown exactly as written,\n"
"wrapped to the window width. 这个文件没有 Markdown 标记，\n"
"每一行都按原样显示，并在窗口宽度内自动换行。\n"
"\n"
"Keys / 按键\n"
"  Up, Down         scroll one line / 滚动一行\n"
"  PgUp, PgDn       scroll one page / 滚动一页\n"
"  Home, End        start or end of the document / 跳到开头或结尾\n"
"  + or -           zoom in or out / 放大或缩小\n"
"  o                document list / 文档列表\n"
"\n"
"The status bar shows the file name, size, line count, position and the\n"
"encoding. 状态栏显示文件名、大小、行数和编码信息。\n"
"Press o to choose another document. 按 o 选择另一篇文档。\n";

/* ---------------------------------------------------------------- */
/* data types                                                        */
/* ---------------------------------------------------------------- */
typedef struct Row {
    int line;               /* logical line index                   */
    int start, end;         /* visible byte range                   */
    unsigned char cont;     /* continuation of a wrapped line       */
} Row;

typedef struct LineMeta {
    unsigned int start;     /* offset of the visible text           */
    unsigned int len;
    unsigned short marker;  /* number for ordered lists             */
    unsigned char type;
    unsigned char level;    /* list / quote nesting                 */
} LineMeta;

typedef struct Link {
    int start, end;         /* visible range of the link text       */
    int url_off, url_len;   /* address inside gm_url                */
} Link;

typedef struct Reader {
    char path[PATH_LEN];
    char name[NAME_LEN];
    int is_md;
    int size;
    int lines;
    int rows;
    int top;
    int max_top;
    int vis_rows;
    int total_h;
    int scale;
    int builtin;
    int truncated;
    int error;
    int picker;
    int picker_sel;
    int picker_hover;
    int picker_scroll;
    int nfiles;
    char files[MAX_DOCS][NAME_LEN];
    int drag;
    int drag_grab;
    int mx, my;
    int hover_link;
    int last_w, last_h;
} Reader;

typedef struct View {
    int w, h;
    int head_h;
    int content_x;
    int content_w;
    int view_y;
    int view_h;
    int status_y;
    int status_h;
    int sb_x;
    int sb_w;
} View;

typedef struct Pick {
    int x, y, w, h;
    int header_h, footer_h, row_h;
    int rows_y, rows_h, visible;
} Pick;

typedef struct Sb {
    int x, y, w, h;
    int has;
    int thumb_y, thumb_h;
    int max_px;
} Sb;

/* ---------------------------------------------------------------- */
/* document storage - all static, no allocation while drawing       */
/* ---------------------------------------------------------------- */
#ifndef HMH_HOST
static char gm_src[DOC_MAX_BYTES + 1];
#endif
static char gm_text[DOC_MAX_BYTES + 1];
static unsigned char gm_style[DOC_MAX_BYTES + 1];
static LineMeta gm_line[MAX_LINES];
static Row gm_row[MAX_ROWS];
static char gm_url[URL_BUF_SIZE];
static Link gm_link[MAX_LINKS];

static Reader g_rd;

/* parser scratch */
static int g_tpos;              /* write cursor into gm_text        */
static int g_line_start;        /* start of the current line        */
static int g_url_pos;
static int g_nlink;
static int g_overflow;
static int in_code_fence;       /* markdown fence state             */

/* forward declarations */
static void reflow(void);
static void view_layout(View *v);
static void picker_calc(const View *v, Pick *p);
static void sb_calc(const View *v, Sb *s);
static int  load_file(const char *path);
static void scan_docs(void);

/* ---------------------------------------------------------------- */
/* small helpers                                                     */
/* ---------------------------------------------------------------- */
static int clampi(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static unsigned int col_mix(unsigned int a, unsigned int b, int t)
{
    unsigned int ar = (a >> 16) & 0xffu, ag = (a >> 8) & 0xffu, ab = a & 0xffu;
    unsigned int br = (b >> 16) & 0xffu, bg = (b >> 8) & 0xffu, bb = b & 0xffu;
    unsigned int r, g, bl;
    if (t < 0) t = 0;
    if (t > 255) t = 255;
    r = (ar * (unsigned int)(255 - t) + br * (unsigned int)t) / 255u;
    g = (ag * (unsigned int)(255 - t) + bg * (unsigned int)t) / 255u;
    bl = (ab * (unsigned int)(255 - t) + bb * (unsigned int)t) / 255u;
    return RGB(r, g, bl);
}

static void str_copy(char *dst, int cap, const char *src)
{
    int i = 0;
    if (!dst || cap <= 0) return;
    if (src) {
        while (src[i] && i < cap - 1) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

static int lower_eq(const char *s, const char *t)
{
    while (*s && *t) {
        char a = *s, b = *t;
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
        s++; t++;
    }
    return *s == 0 && *t == 0;
}

static int utf8_len(const char *s)
{
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) return 1;
    if ((c & 0xe0) == 0xc0) return 2;
    if ((c & 0xf0) == 0xe0) return 3;
    if ((c & 0xf8) == 0xf0) return 4;
    return 1;
}

static void base_name(const char *path, char *out, int cap)
{
    const char *b = path;
    const char *p;
    if (!path) path = "";
    for (p = path; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    if (!*b) b = "untitled";
    str_copy(out, cap, b);
}

static const char *file_ext(const char *name)
{
    const char *dot = 0;
    const char *p;
    for (p = name; *p; p++)
        if (*p == '.') dot = p;
    if (!dot || !dot[1]) return "";
    return dot + 1;
}

static int is_md_name(const char *name)
{
    const char *ext = file_ext(name);
    return lower_eq(ext, "md") || lower_eq(ext, "markdown");
}

static int doc_ext_ok(const char *name)
{
    const char *ext = file_ext(name);
    return lower_eq(ext, "md") || lower_eq(ext, "markdown") || lower_eq(ext, "txt");
}

static void join_path(char *dst, int cap, const char *dir, const char *name)
{
    int i = 0, j = 0;
    while (dir[i] && i < cap - 1) { dst[i] = dir[i]; i++; }
    if (i > 0 && i < cap - 1 && dst[i - 1] != '/') dst[i++] = '/';
    while (name[j] && i < cap - 1) dst[i++] = name[j++];
    dst[i] = 0;
}

static void format_size(char *buf, int cap, int bytes)
{
    if (bytes < 1024) {
        snprintf(buf, (size_t)cap, "%d B", bytes);
    } else if (bytes < 1024 * 1024) {
        snprintf(buf, (size_t)cap, "%d.%d KB", bytes / 1024, (bytes % 1024) * 10 / 1024);
    } else {
        snprintf(buf, (size_t)cap, "%d.%d MB",
                 bytes / (1024 * 1024), (bytes % (1024 * 1024)) * 10 / (1024 * 1024));
    }
}

/* ellipsised string without allocating memory */
static void draw_ellipsis(Canvas *c, int x, int y, int maxw, const char *s,
                          unsigned int col, int scale)
{
    char buf[NAME_LEN * 2];
    int len, n;

    if (!s) s = "";
    if (maxw <= 0) return;
    if (text_w(s, scale) <= maxw) {
        text(c, x, y, s, col, scale);
        return;
    }
    len = (int)strlen(s);
    if (len > (int)sizeof buf - 4) len = (int)sizeof buf - 4;
    memcpy(buf, s, (size_t)len);
    buf[len] = 0;
    n = len;
    while (n > 0 && text_w(buf, scale) > maxw - text_w("..", scale)) {
        n--;
        while (n > 0 && ((unsigned char)buf[n] & 0xc0) == 0x80) n--;
        buf[n] = 0;
    }
    if (n > 0) {
        buf[n++] = '.';
        buf[n++] = '.';
        buf[n] = 0;
        text(c, x, y, buf, col, scale);
    }
}

/* ---------------------------------------------------------------- */
/* host preview: fake /data/docs                                     */
/* ---------------------------------------------------------------- */
#ifdef HMH_HOST
typedef struct FakeDoc {
    const char *name;
    const char *body;
} FakeDoc;

static const FakeDoc g_fake[] = {
    { "welcome.md",  sample_welcome },
    { "notes.txt",   sample_notes   },
    { "hmh-os.md",   demo_doc       }
};

static const char *fake_body(const char *name)
{
    int i;
    for (i = 0; i < (int)(sizeof g_fake / sizeof g_fake[0]); i++)
        if (strcmp(g_fake[i].name, name) == 0) return g_fake[i].body;
    return 0;
}
#endif /* HMH_HOST */

/* ---------------------------------------------------------------- */
/* markdown parser                                                   */
/* ---------------------------------------------------------------- */
static void emit_byte(unsigned char ch, unsigned char style)
{
    if (g_tpos >= DOC_MAX_BYTES) { g_overflow = 1; return; }
    gm_text[g_tpos] = (char)ch;
    gm_style[g_tpos] = style;
    g_tpos++;
}

static void emit_spaces(int n)
{
    while (n-- > 0) emit_byte(' ', 0);
}

static void trim_line(void)
{
    while (g_tpos > g_line_start && gm_text[g_tpos - 1] == ' ') g_tpos--;
}

static int find_seq(const char *s, int n, const char *pat, int plen)
{
    int i;
    for (i = 0; i + plen <= n; i++)
        if (!memcmp(s + i, pat, (size_t)plen)) return i;
    return -1;
}

static void add_line(int type, int marker, int level)
{
    LineMeta *m;
    if (g_rd.lines >= MAX_LINES) { g_rd.truncated = 1; return; }
    m = &gm_line[g_rd.lines++];
    m->start = (unsigned int)g_line_start;
    m->len = (unsigned int)(g_tpos - g_line_start);
    m->marker = (unsigned short)clampi(marker, 0, 9999);
    m->type = (unsigned char)type;
    m->level = (unsigned char)clampi(level, 0, 4);
}

/* copy the visible text of an inline markdown fragment, recording styles */
static void emit_inline(const char *s, int n)
{
    int i = 0;
    unsigned char style = 0;

    while (i < n) {
        unsigned char ch = (unsigned char)s[i];

        if (ch == '\\' && i + 1 < n) {
            int k, l = utf8_len(s + i + 1);
            if (i + 1 + l > n) l = n - i - 1;
            for (k = 0; k < l; k++) emit_byte((unsigned char)s[i + 1 + k], style);
            i += 1 + l;
            continue;
        }

        if (ch == '*') {
            if (i + 1 < n && s[i + 1] == '*') {
                if (style & ST_BOLD) { style &= (unsigned char)~ST_BOLD; i += 2; continue; }
                if (find_seq(s + i + 2, n - i - 2, "**", 2) >= 0) {
                    style |= ST_BOLD;
                    i += 2;
                    continue;
                }
                emit_byte('*', style);
                emit_byte('*', style);
                i += 2;
                continue;
            }
            if (style & ST_ITAL) { style &= (unsigned char)~ST_ITAL; i++; continue; }
            if (find_seq(s + i + 1, n - i - 1, "*", 1) >= 0) {
                style |= ST_ITAL;
                i++;
                continue;
            }
            emit_byte('*', style);
            i++;
            continue;
        }

        if (ch == '`') {
            if (style & ST_CODE) { style &= (unsigned char)~ST_CODE; i++; continue; }
            if (find_seq(s + i + 1, n - i - 1, "`", 1) >= 0) {
                style |= ST_CODE;
                i++;
                continue;
            }
            emit_byte('`', style);
            i++;
            continue;
        }

        if (ch == '[') {
            int j = i + 1;
            while (j < n && s[j] != ']') j++;
            if (j + 1 < n && s[j] == ']' && s[j + 1] == '(') {
                int k = j + 2;
                while (k < n && s[k] != ')') k++;
                if (k < n) {
                    int text_start = g_tpos;
                    int t, text_end;
                    for (t = i + 1; t < j; t++)
                        emit_byte((unsigned char)s[t], ST_LINK);
                    text_end = g_tpos;
                    if (g_nlink < MAX_LINKS && text_end > text_start) {
                        int ulen = k - (j + 2);
                        if (ulen > 0 && g_url_pos + ulen + 1 < URL_BUF_SIZE) {
                            Link *L = &gm_link[g_nlink];
                            L->start = text_start;
                            L->end = text_end;
                            L->url_off = g_url_pos;
                            L->url_len = ulen;
                            memcpy(gm_url + g_url_pos, s + j + 2, (size_t)ulen);
                            g_url_pos += ulen;
                            gm_url[g_url_pos] = 0;
                            g_url_pos++;
                            g_nlink++;
                        }
                    }
                    i = k + 1;
                    continue;
                }
            }
            emit_byte('[', style);
            i++;
            continue;
        }

        {
            int k, l = utf8_len(s + i);
            if (i + l > n) l = n - i;
            for (k = 0; k < l; k++) emit_byte((unsigned char)s[i + k], style);
            i += l;
        }
    }
}

static void parse_line(const char *s, int n, int md)
{
    int i = 0;
    int lead = 0;
    int level = 0;

    g_line_start = g_tpos;

    if (n <= 0) {
        add_line(LT_BLANK, 0, 0);
        return;
    }

    /* ---- plain text mode: verbatim, no markup ---- */
    if (!md) {
        int j, blank = 1;
        for (j = 0; j < n; j++)
            if (s[j] != ' ' && s[j] != '\t') { blank = 0; break; }
        if (blank) { add_line(LT_BLANK, 0, 0); return; }
        for (j = 0; j < n; j++) {
            unsigned char ch = (unsigned char)s[j];
            if (ch == '\t') emit_spaces(4);
            else if (ch >= 32) emit_byte(ch, 0);
        }
        add_line(LT_TEXT, 0, 0);
        return;
    }

    /* ---- markdown ---- */
    while (i < n && (s[i] == ' ' || s[i] == '\t')) {
        lead += (s[i] == '\t') ? 4 : 1;
        i++;
    }
    if (i >= n) { add_line(LT_BLANK, 0, 0); return; }

    /* inside a fenced code block */
    if (in_code_fence) {
        if (n - i >= 3 && s[i] == '`' && s[i + 1] == '`' && s[i + 2] == '`') {
            in_code_fence = 0;
            return;
        }
        {
            int t;
            for (t = 0; t < n; t++) {
                unsigned char ch = (unsigned char)s[t];
                if (ch == '\t') emit_spaces(4);
                else if (ch >= 32) emit_byte(ch, 0);
            }
        }
        add_line(LT_CODE, 0, 0);
        return;
    }

    /* fence open */
    if (n - i >= 3 && s[i] == '`' && s[i + 1] == '`' && s[i + 2] == '`') {
        in_code_fence = 1;
        return;
    }

    /* horizontal rule: three or more of the same marker, nothing else */
    if (s[i] == '-' || s[i] == '*' || s[i] == '_') {
        char hc = s[i];
        int t, cnt = 0, same = 1;
        for (t = i; t < n; t++) {
            if (s[t] == hc) cnt++;
            else if (s[t] != ' ' && s[t] != '\t') { same = 0; break; }
        }
        if (same && cnt >= 3) { add_line(LT_HR, 0, 0); return; }
    }

    /* heading */
    if (s[i] == '#') {
        int h = 0;
        while (i + h < n && s[i + h] == '#' && h < 6) h++;
        if (h >= 1 && i + h < n && (s[i + h] == ' ' || s[i + h] == '\t')) {
            int t = i + h;
            int type = (h == 1) ? LT_H1 : (h == 2) ? LT_H2 : (h == 3) ? LT_H3 : LT_H4;
            while (t < n && (s[t] == ' ' || s[t] == '\t')) t++;
            emit_inline(s + t, n - t);
            trim_line();
            add_line(type, 0, 0);
            return;
        }
    }

    /* ordered list: digits, '.', space */
    {
        int t = i, digits = 0, num = 0;
        while (t < n && s[t] >= '0' && s[t] <= '9' && digits < 6) {
            num = num * 10 + (s[t] - '0');
            t++;
            digits++;
        }
        if (digits > 0 && t + 1 < n && s[t] == '.' &&
            (s[t + 1] == ' ' || s[t + 1] == '\t')) {
            int u = t + 1;
            while (u < n && (s[u] == ' ' || s[u] == '\t')) u++;
            level = lead / 3;
            emit_inline(s + u, n - u);
            trim_line();
            add_line(LT_ORDERED, num, level);
            return;
        }
    }

    /* bullet list */
    if ((s[i] == '-' || s[i] == '*') && i + 1 < n &&
        (s[i + 1] == ' ' || s[i + 1] == '\t')) {
        int u = i + 1;
        while (u < n && (s[u] == ' ' || s[u] == '\t')) u++;
        level = lead / 2;
        emit_inline(s + u, n - u);
        trim_line();
        add_line(LT_BULLET, 0, level);
        return;
    }

    /* blockquote */
    if (s[i] == '>') {
        int t = i;
        level = 0;
        while (t < n && s[t] == '>') {
            level++;
            t++;
            if (t < n && s[t] == ' ') t++;
        }
        level = clampi(level - 1, 0, 2);
        emit_inline(s + t, n - t);
        trim_line();
        add_line(LT_QUOTE, 0, level);
        return;
    }

    /* paragraph */
    emit_inline(s + i, n - i);
    trim_line();
    add_line(LT_TEXT, 0, 0);
}

static void parse_document(const char *src, int len, int md)
{
    int pos = 0;

    g_tpos = 0;
    g_url_pos = 0;
    g_nlink = 0;
    g_overflow = 0;
    g_rd.lines = 0;
    g_rd.truncated = 0;
    in_code_fence = 0;
    gm_text[0] = 0;
    gm_style[0] = 0;
    gm_url[0] = 0;

    if (len > DOC_MAX_BYTES) { len = DOC_MAX_BYTES; g_rd.truncated = 1; }

    while (pos < len) {
        int eol = pos;
        int n;
        while (eol < len && src[eol] != '\n') eol++;
        n = eol - pos;
        if (n > 0 && src[pos + n - 1] == '\r') n--;
        parse_line(src + pos, n, md);
        if (g_overflow) { g_rd.truncated = 1; break; }
        if (g_rd.lines >= MAX_LINES) {
            if (eol < len) g_rd.truncated = 1;
            break;
        }
        pos = eol + 1;
    }
}

/* ---------------------------------------------------------------- */
/* layout and row wrapping                                           */
/* ---------------------------------------------------------------- */
static int line_scale(int type)
{
    int z = g_rd.scale;
    if (type == LT_H1) return z + 2;
    if (type == LT_H2) return z + 1;
    return z;
}

static int type_row_h(int type)
{
    int s;
    if (type == LT_BLANK) return 10;
    if (type == LT_HR) return 12;
    s = line_scale(type);
    return 16 * s + (s <= 1 ? 4 : 2);
}

static int type_gap(int type, int prev)
{
    switch (type) {
    case LT_H1: return 14;
    case LT_H2: return 12;
    case LT_H3: return 10;
    case LT_H4: return 8;
    case LT_HR: return 10;
    case LT_BULLET:
    case LT_ORDERED:
        return (prev == LT_BULLET || prev == LT_ORDERED) ? 2 : 6;
    case LT_QUOTE:
        return (prev == LT_QUOTE) ? 0 : 6;
    case LT_CODE:
        return (prev == LT_CODE) ? 0 : 8;
    case LT_BLANK:
        return 0;
    default:
        return (prev == LT_TEXT || prev == LT_H1 || prev == LT_H2 ||
                prev == LT_H3 || prev == LT_H4) ? 4 : 8;
    }
}

static void line_box(const LineMeta *m, int *indent, int *marker, int *scale)
{
    int z = g_rd.scale;
    *indent = 0;
    *marker = 0;
    *scale = line_scale(m->type);
    switch (m->type) {
    case LT_BULLET:
        *indent = m->level * 24;
        *marker = 18;
        break;
    case LT_ORDERED: {
        int digits = (m->marker > 99) ? 3 : (m->marker > 9) ? 2 : 1;
        *indent = m->level * 24;
        *marker = 10 + (digits + 1) * 8 * z;
        break;
    }
    case LT_QUOTE:
        *indent = 14 + m->level * 10;
        break;
    default:
        break;
    }
}

static int row_gap(int ri)
{
    const Row *r;
    int li, prev;
    if (ri < 0 || ri >= g_rd.rows) return 0;
    r = &gm_row[ri];
    if (r->cont) return 0;
    li = r->line;
    prev = (li > 0) ? gm_line[li - 1].type : LT_BLANK;
    return type_gap(gm_line[li].type, prev);
}

static int row_height(int ri)
{
    if (ri < 0 || ri >= g_rd.rows) return 0;
    return type_row_h(gm_line[gm_row[ri].line].type);
}

static int top_pixel(void)
{
    int i, y = 0;
    for (i = 0; i < g_rd.top && i < g_rd.rows; i++)
        y += row_gap(i) + row_height(i);
    return y;
}

static int measure_range(const char *s, int n, int scale)
{
    /* A trailing space is appended so the language layer never replaces
       document text with a dictionary entry; the extra space width is
       then subtracted again. */
    char buf[1040];
    int w = 0, i = 0;
    while (i < n) {
        int k = n - i;
        if (k > 1024) {
            k = 1024;
            while (k > 0 && ((unsigned char)s[i + k] & 0xc0) == 0x80) k--;
            if (k <= 0) k = 1;
        }
        memcpy(buf, s + i, (size_t)k);
        buf[k] = ' ';
        buf[k + 1] = 0;
        w += text_w(buf, scale) - 8 * scale;
        i += k;
    }
    return w;
}

static int fit_prefix(const char *s, int start, int end, int avail, int scale)
{
    int pos = start, w = 0;
    while (pos < end) {
        int n = utf8_len(s + pos);
        int cw;
        if (pos + n > end) n = end - pos;
        cw = measure_range(s + pos, n, scale);
        if (w + cw > avail) break;
        w += cw;
        pos += n;
    }
    return pos;
}

static int add_row(int li, int start, int end, int cont)
{
    Row *r;
    if (g_rd.rows >= MAX_ROWS) return 0;
    r = &gm_row[g_rd.rows++];
    r->line = li;
    r->start = start;
    r->end = end;
    r->cont = (unsigned char)cont;
    return 1;
}

static int has_wide_char(const char *s, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if ((unsigned char)s[i] & 0x80) return 1;
    return 0;
}

static void emit_rows(int li, int avail, int scale, int code)
{
    const LineMeta *m = &gm_line[li];
    const char *s = gm_text;
    int pos = (int)m->start;
    int end = (int)(m->start + m->len);
    int first = 1;

    if (m->len == 0) {
        add_row(li, pos, pos, 0);
        return;
    }

    while (pos < end) {
        int row_start, row_end, width = 0;

        if (!code) {
            while (pos < end && s[pos] == ' ') pos++;
        }
        if (pos >= end) {
            if (first) add_row(li, pos, pos, 0);
            break;
        }
        row_start = pos;

        while (pos < end) {
            int tok = pos;
            int is_space = (s[pos] == ' ');
            int tw;
            while (pos < end && (s[pos] == ' ') == is_space) pos++;
            tw = measure_range(s + tok, pos - tok, scale);
            if (width + tw > avail) {
                /* ASCII words move whole to the next row; CJK runs may
                   break between characters so the line stays full. */
                if (!code && width > 0 && !has_wide_char(s + tok, pos - tok)) {
                    pos = tok;
                    break;
                }
                {
                    int cut = fit_prefix(s, row_start, end, avail, scale);
                    if (cut <= row_start) cut = row_start + utf8_len(s + row_start);
                    if (cut > end) cut = end;
                    pos = cut;
                }
                break;
            }
            width += tw;
        }

        if (pos > end) pos = end;
        row_end = pos;
        while (row_end > row_start && s[row_end - 1] == ' ') row_end--;
        if (!add_row(li, row_start, row_end, !first)) return;
        first = 0;
        if (pos <= row_start) pos = row_start + 1;
    }
}

static void view_layout(View *v)
{
    int w = wm_client_width();
    int h = wm_client_height();

    if (w < 240) w = 240;
    if (h < 200) h = 200;
    v->w = w;
    v->h = h;
    v->head_h = HEAD_H;
    v->content_x = MX;
    v->sb_w = SB_W;
    v->sb_x = w - 26;
    v->content_w = v->sb_x - 16 - v->content_x;
    if (v->content_w < 80) v->content_w = 80;
    v->view_y = HEAD_H + 12;
    v->status_h = STATUS_H;
    v->status_y = h - STATUS_H;
    v->view_h = v->status_y - 10 - v->view_y;
    if (v->view_h < 60) v->view_h = 60;
}

static void reflow(void)
{
    View v;
    int li, i, total, acc, vis, mt;

    view_layout(&v);
    g_rd.last_w = v.w;
    g_rd.last_h = v.h;
    g_rd.rows = 0;

    for (li = 0; li < g_rd.lines; li++) {
        LineMeta *m = &gm_line[li];
        int indent, marker, scale, avail;
        line_box(m, &indent, &marker, &scale);
        avail = v.content_w - indent - marker;
        if (avail < 48) avail = 48;
        if (m->type == LT_BLANK || m->type == LT_HR) {
            if (!add_row(li, (int)m->start, (int)(m->start + m->len), 0)) break;
        } else {
            emit_rows(li, avail, scale, m->type == LT_CODE);
        }
        if (g_rd.rows >= MAX_ROWS) { g_rd.truncated = 1; break; }
    }

    total = 0;
    for (i = 0; i < g_rd.rows; i++) total += row_gap(i) + row_height(i);
    g_rd.total_h = total;

    vis = 0;
    acc = 0;
    for (i = 0; i < g_rd.rows; i++) {
        int h = row_gap(i) + row_height(i);
        if (vis > 0 && acc + h > v.view_h) break;
        acc += h;
        vis++;
    }
    g_rd.vis_rows = (vis > 0) ? vis : 1;

    mt = 0;
    acc = 0;
    for (i = g_rd.rows - 1; i >= 0; i--) {
        acc += row_gap(i) + row_height(i);
        mt = i;
        if (acc > v.view_h) {
            mt = i + 1;
            break;
        }
    }
    if (mt < 0) mt = 0;
    if (mt > g_rd.rows - 1) mt = g_rd.rows - 1;
    if (mt < 0) mt = 0;
    g_rd.max_top = mt;
    g_rd.top = clampi(g_rd.top, 0, g_rd.max_top);
}

/* ---------------------------------------------------------------- */
/* picker / scrollbar geometry                                       */
/* ---------------------------------------------------------------- */
static void picker_calc(const View *v, Pick *p)
{
    p->row_h = 38;
    p->header_h = 38;
    p->footer_h = 28;
    p->w = 320;
    if (p->w > v->w - 2 * MX + 16) p->w = v->w - 2 * MX + 16;
    if (p->w < 220) p->w = 220;
    p->x = MX - 16;
    p->y = v->head_h + 6;
    p->h = v->status_y - p->y - 10;
    if (p->h < 160) p->h = 160;
    p->rows_y = p->y + p->header_h;
    p->rows_h = p->h - p->header_h - p->footer_h;
    p->visible = p->rows_h / p->row_h;
    if (p->visible < 1) p->visible = 1;
}

static void picker_ensure_visible(void)
{
    View v;
    Pick p;
    int maxs;

    view_layout(&v);
    picker_calc(&v, &p);
    if (g_rd.picker_sel < g_rd.picker_scroll)
        g_rd.picker_scroll = g_rd.picker_sel;
    if (g_rd.picker_sel >= g_rd.picker_scroll + p.visible)
        g_rd.picker_scroll = g_rd.picker_sel - p.visible + 1;
    maxs = g_rd.nfiles - p.visible;
    if (maxs < 0) maxs = 0;
    g_rd.picker_scroll = clampi(g_rd.picker_scroll, 0, maxs);
}

static void sb_calc(const View *v, Sb *sb)
{
    int th, pos;

    sb->x = v->sb_x;
    sb->y = v->view_y;
    sb->w = SB_W;
    sb->h = v->view_h;
    sb->max_px = 0;
    sb->has = (g_rd.total_h > v->view_h + 1);
    if (!sb->has) {
        sb->thumb_y = sb->y;
        sb->thumb_h = sb->h;
        return;
    }
    th = sb->h * v->view_h / (g_rd.total_h > 0 ? g_rd.total_h : 1);
    if (th < 32) th = 32;
    if (th > sb->h) th = sb->h;
    sb->thumb_h = th;
    sb->max_px = g_rd.total_h - v->view_h;
    pos = 0;
    if (sb->max_px > 0) pos = (sb->h - th) * top_pixel() / sb->max_px;
    pos = clampi(pos, 0, sb->h - th);
    sb->thumb_y = sb->y + pos;
}

static void scroll_to_px(int px)
{
    int i, y = 0, top = 0;

    if (px < 0) px = 0;
    if (g_rd.rows > 0) top = g_rd.rows - 1;
    for (i = 0; i < g_rd.rows; i++) {
        int h = row_gap(i) + row_height(i);
        if (y + h > px) { top = i; break; }
        y += h;
    }
    g_rd.top = clampi(top, 0, g_rd.max_top);
}

/* ---------------------------------------------------------------- */
/* loading documents                                                 */
/* ---------------------------------------------------------------- */
static void adopt_doc(const char *name, const char *path, int is_md, int size,
                      const char *src, int len, int truncated)
{
    int i;

    parse_document(src, len, is_md);
    str_copy(g_rd.name, NAME_LEN, (name && name[0]) ? name : "untitled");
    str_copy(g_rd.path, PATH_LEN, path ? path : "");
    g_rd.is_md = is_md;
    g_rd.size = size;
    g_rd.builtin = !(path && path[0]);
    g_rd.truncated = g_rd.truncated || truncated;
    g_rd.top = 0;
    g_rd.error = 0;
    g_rd.drag = 0;
    for (i = 0; i < g_rd.nfiles; i++)
        if (strcmp(g_rd.files[i], g_rd.name) == 0) { g_rd.picker_sel = i; break; }
    reflow();
}

static void load_demo(void)
{
    int len = (int)strlen(demo_doc);
    adopt_doc("hmh-os.md", "", 1, len, demo_doc, len, 0);
}

static int load_file(const char *path)
{
    char name[NAME_LEN];
    int is_md;

    if (!path || !path[0]) return 0;
    base_name(path, name, (int)sizeof name);
    if (!name[0]) return 0;
    is_md = is_md_name(name) || !strcmp(path, "/usr/share/hmh/manual.txt");

#ifdef HMH_HOST
    {
        const char *body = fake_body(name);
        int len;
        if (!body) return 0;
        len = (int)strlen(body);
        adopt_doc(name, path, is_md, len, body, len, 0);
        return 1;
    }
#else
    {
        FILE *f;
        struct stat st;
        size_t got;
        int extra = 0;

        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
        f = fopen(path, "rb");
        if (!f) return 0;
        got = fread(gm_src, 1, DOC_MAX_BYTES, f);
        if (got == DOC_MAX_BYTES && fgetc(f) != EOF) extra = 1;
        fclose(f);
        gm_src[got] = 0;
        adopt_doc(name, path, is_md, (int)st.st_size, gm_src, (int)got, extra);
        return 1;
    }
#endif
}

#ifndef HMH_HOST
static void write_if_missing(const char *path, const char *body)
{
    FILE *f = fopen(path, "r");
    if (f) { fclose(f); return; }
    f = fopen(path, "w");
    if (!f) return;
    fputs(body, f);
    fclose(f);
}

static void seed_docs(void)
{
    mkdir("/data", 0755);
    mkdir(DOCS_DIR, 0755);
    write_if_missing(DOCS_DIR "/welcome.md", sample_welcome);
    write_if_missing(DOCS_DIR "/notes.txt", sample_notes);
}
#endif /* !HMH_HOST */

static void scan_docs(void)
{
    int i, j;

    g_rd.nfiles = 0;

#ifdef HMH_HOST
    for (i = 0; i < (int)(sizeof g_fake / sizeof g_fake[0]) &&
                g_rd.nfiles < MAX_DOCS; i++) {
        if (!doc_ext_ok(g_fake[i].name)) continue;
        str_copy(g_rd.files[g_rd.nfiles], NAME_LEN, g_fake[i].name);
        g_rd.nfiles++;
    }
#else
    {
        char full[PATH_LEN + NAME_LEN + 8];
        DIR *d = opendir(DOCS_DIR);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != 0 && g_rd.nfiles < MAX_DOCS) {
                struct stat st;
                if (de->d_name[0] == '.') continue;
                if (!doc_ext_ok(de->d_name)) continue;
                join_path(full, (int)sizeof full, DOCS_DIR, de->d_name);
                if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
                str_copy(g_rd.files[g_rd.nfiles], NAME_LEN, de->d_name);
                g_rd.nfiles++;
            }
            closedir(d);
        }
    }
#endif

    /* insertion sort by name */
    for (i = 1; i < g_rd.nfiles; i++) {
        char tmp[NAME_LEN];
        str_copy(tmp, NAME_LEN, g_rd.files[i]);
        j = i - 1;
        while (j >= 0 && strcmp(g_rd.files[j], tmp) > 0) {
            str_copy(g_rd.files[j + 1], NAME_LEN, g_rd.files[j]);
            j--;
        }
        str_copy(g_rd.files[j + 1], NAME_LEN, tmp);
    }

    if (g_rd.picker_sel >= g_rd.nfiles) g_rd.picker_sel = g_rd.nfiles - 1;
    if (g_rd.picker_sel < 0) g_rd.picker_sel = 0;
}

static void open_picker(void)
{
    int i;

    scan_docs();
    for (i = 0; i < g_rd.nfiles; i++)
        if (strcmp(g_rd.files[i], g_rd.name) == 0) { g_rd.picker_sel = i; break; }
    g_rd.picker_scroll = 0;
    g_rd.picker_hover = -1;
    g_rd.picker = 1;
    picker_ensure_visible();
}

static void picker_open_selected(void)
{
    char full[PATH_LEN];
    int idx;

    if (g_rd.nfiles <= 0) return;
    idx = clampi(g_rd.picker_sel, 0, g_rd.nfiles - 1);
    join_path(full, (int)sizeof full, DOCS_DIR, g_rd.files[idx]);
    if (!load_file(full)) g_rd.error = 1;
    g_rd.picker = 0;
    g_rd.drag = 0;
}

static void set_zoom(int z)
{
    int li = 0, i;
    z = clampi(z, 1, 2);
    if (z == g_rd.scale) return;
    if (g_rd.rows > 0) {
        int ri = clampi(g_rd.top, 0, g_rd.rows - 1);
        li = gm_row[ri].line;
    }
    g_rd.scale = z;
    reflow();
    for (i = 0; i < g_rd.rows; i++)
        if (gm_row[i].line >= li) { g_rd.top = i; break; }
    g_rd.top = clampi(g_rd.top, 0, g_rd.max_top);
}

/* ---------------------------------------------------------------- */
/* drawing helpers                                                   */
/* ---------------------------------------------------------------- */
static unsigned int base_color(int type)
{
    switch (type) {
    case LT_H1: return theme.accent;
    case LT_H2: return theme.text;
    case LT_H3: return theme.accent2;
    case LT_H4: return theme.text;
    case LT_QUOTE: return theme.text_dim;
    default: return theme.text;
    }
}

static unsigned int style_color(unsigned char st, unsigned int base)
{
    if (st & ST_CODE) return theme.accent;
    if (st & ST_LINK) return theme.accent2;
    if (st & ST_BOLD) return col_mix(base, C_WHITE, 55);
    if (st & ST_ITAL) return col_mix(base, theme.panel2, 60);
    return base;
}

static void disc(Canvas *c, int cx, int cy, int r, unsigned int col)
{
    int y, x;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
            if (x * x + y * y <= r * r) px(c, cx + x, cy + y, col);
}

static void draw_link_hover(int start, int end, int x, int w, int y, int scale)
{
    int k;
    if (g_rd.mx < x || g_rd.mx >= x + w) return;
    if (g_rd.my < y || g_rd.my >= y + 16 * scale) return;
    for (k = 0; k < g_nlink; k++) {
        if (start >= gm_link[k].start && start < gm_link[k].end) {
            g_rd.hover_link = k + 1;
            return;
        }
        if (end > gm_link[k].start && end <= gm_link[k].end) {
            g_rd.hover_link = k + 1;
            return;
        }
    }
}

static void draw_runs(Canvas *c, int start, int end, int x, int y, int scale,
                      unsigned int base)
{
    char buf[320];
    int pos = start;

    while (pos < end) {
        unsigned char st = gm_style[pos] & (ST_BOLD | ST_ITAL | ST_CODE | ST_LINK);
        int run_end = pos + 1;
        unsigned int col;
        int under;

        while (run_end < end &&
               (gm_style[run_end] & (ST_BOLD | ST_ITAL | ST_CODE | ST_LINK)) == st)
            run_end++;
        col = style_color(st, base);
        under = (st & (ST_BOLD | ST_LINK)) != 0;

        while (pos < run_end) {
            int n = run_end - pos;
            int w;
            if (n > 300) {
                n = 300;
                while (n > 1 && ((unsigned char)gm_text[pos + n] & 0xc0) == 0x80) n--;
            }
            memcpy(buf, gm_text + pos, (size_t)n);
            buf[n] = ' ';
            buf[n + 1] = 0;
            w = text_w(buf, scale) - 8 * scale;
            if ((st & ST_LINK) && !g_rd.picker)
                draw_link_hover(pos, pos + n, x, w, y, scale);
            text(c, x, y, buf, col, scale);
            if (under) hline(c, x, y + 16 * scale - 2, w, col);
            x += w;
            pos += n;
        }
        pos = run_end;
    }
}

static void draw_row(Canvas *c, const View *v, int ri, int y)
{
    const Row *r = &gm_row[ri];
    const LineMeta *m = &gm_line[r->line];
    int indent, marker, scale, h;
    int x_text, y_text;
    unsigned int base;

    h = row_height(ri);
    if (m->type == LT_BLANK) return;
    line_box(m, &indent, &marker, &scale);
    base = base_color(m->type);
    x_text = v->content_x + indent + marker;
    y_text = y + 2;

    if (m->type == LT_HR) {
        int yy = y + h / 2;
        hline(c, v->content_x, yy, v->content_w, theme.border);
        rect(c, v->content_x, yy, 56, 2, theme.accent);
        return;
    }

    if (m->type == LT_CODE) {
        rect(c, v->content_x - 10, y, v->content_w + 20, h, theme.panel2);
        rect(c, v->content_x - 10, y, 3, h, theme.accent);
    }

    if (m->type == LT_QUOTE) {
        int bx = v->content_x + m->level * 10;
        rect(c, bx, y, 3, h, theme.accent);
    }

    if (m->type == LT_BULLET) {
        if (!r->cont)
            disc(c, v->content_x + indent + 6, y + h / 2, 3, theme.accent);
    } else if (m->type == LT_ORDERED) {
        if (!r->cont) {
            char mark[16];
            snprintf(mark, (size_t)sizeof mark, "%u.", (unsigned)m->marker);
            text_right(c, x_text - 10, y_text, mark, theme.accent2, scale);
        }
    }

    draw_runs(c, r->start, r->end, x_text, y_text, scale, base);

    if (m->type == LT_H4) {
        int w = measure_range(gm_text + r->start, r->end - r->start, scale);
        rect(c, x_text, y_text + 16 * scale - 1, w, 1, theme.accent2);
    }
}

static void draw_content(Canvas *c, const View *v)
{
    int saved[4];
    int ri, y;

    saved[0] = c->cx0;
    saved[1] = c->cy0;
    saved[2] = c->cx1;
    saved[3] = c->cy1;
    canvas_clip(c, 0, v->view_y, v->w, v->view_h);

    if (g_rd.rows == 0) {
        text_center(c, v->w / 2, v->view_y + v->view_h / 2 - 8,
                    "Empty document", theme.text_dim, 1);
    } else {
        y = v->view_y;
        for (ri = g_rd.top; ri < g_rd.rows; ri++) {
            int gap = row_gap(ri);
            int rh = row_height(ri);
            y += gap;
            if (y >= v->view_y + v->view_h) break;
            if (y + rh > v->view_y) draw_row(c, v, ri, y);
            y += rh;
        }
    }

    c->cx0 = saved[0];
    c->cy0 = saved[1];
    c->cx1 = saved[2];
    c->cy1 = saved[3];
}

static void draw_scrollbar(Canvas *c, const View *v)
{
    Sb sb;
    int hot, hot_thumb;

    sb_calc(v, &sb);
    if (!sb.has) return;
    hot = (g_rd.mx >= sb.x - 6 && g_rd.mx < sb.x + sb.w + 6 &&
           g_rd.my >= sb.y && g_rd.my < sb.y + sb.h);
    hot_thumb = hot && g_rd.my >= sb.thumb_y && g_rd.my < sb.thumb_y + sb.thumb_h;
    rect_round(c, sb.x, sb.y, sb.w, sb.h, 4, theme.panel2);
    rect_round(c, sb.x, sb.thumb_y, sb.w, sb.thumb_h, 4,
               (g_rd.drag || hot_thumb) ? theme.accent2 : theme.accent);
}

static void docs_button_rect(const View *v, int *x, int *y, int *w, int *h)
{
    *h = 28;
    *w = text_w("Documents", 1) + 30;
    *x = v->w - MX - *w;
    *y = (v->head_h - *h) / 2;
}

static void draw_header(Canvas *c, const View *v)
{
    char sub[PATH_LEN + 48];
    char kind[8];
    int bx, by, bw, bh;
    int x = MX;
    int kw, maxw;

    wm_glass(c,0,0,v->w,v->head_h,10,theme.panel,177,GLASS_CARD);
    rect(c, 0, 0, 4, v->head_h, theme.accent);
    hline(c, 0, v->head_h - 1, v->w, theme.border);

    docs_button_rect(v, &bx, &by, &bw, &bh);

    str_copy(kind, (int)sizeof kind, g_rd.is_md ? "MD" : "TXT");
    kw = text_w(kind, 1) + 16;
    rect_round(c, x, 14, kw, 20, 10, g_rd.is_md ? theme.accent : theme.success);
    text_center(c, x + kw / 2, 16, kind, C_BLACK, 1);
    x += kw + 12;

    maxw = bx - 24 - x;
    draw_ellipsis(c, x, 8, maxw, g_rd.name, theme.text, 2);

    if (g_rd.builtin || !g_rd.path[0])
        str_copy(sub, (int)sizeof sub, tr("Built-in demo"));
    else
        str_copy(sub, (int)sizeof sub, g_rd.path);
    draw_ellipsis(c, MX, 44, bx - 24 - MX, sub, theme.text_dim, 1);

    if (g_rd.truncated) {
        int sw = text_w(sub, 1);
        if (sw > 0 && sw < bx - 24 - MX - 80)
            text(c, MX + sw + 14, 44, "truncated", theme.danger, 1);
    }

    if (g_rd.error) {
        int ew = text_w("Error", 1) + 16;
        rect_round(c, bx - 12 - ew, 14, ew, 20, 10, theme.danger);
        text_center(c, bx - 12 - ew + ew / 2, 16, "Error", C_BLACK, 1);
    }

    {
        Button b;
        memset(&b, 0, sizeof b);
        b.x = bx;
        b.y = by;
        b.w = bw;
        b.h = bh;
        b.label = "Documents";
        b.enabled = 1;
        b.hot = (g_rd.mx >= b.x && g_rd.mx < b.x + b.w &&
                 g_rd.my >= b.y && g_rd.my < b.y + b.h);
        ui_button(c, &b);
    }
}

static void draw_picker(Canvas *c, const View *v)
{
    Pick p;
    int i;

    picker_calc(v, &p);
    rect_alpha(c, p.x + 5, p.y + 7, p.w, p.h, C_BLACK, 90);
    ui_card(c, p.x, p.y, p.w, p.h);

    text(c, p.x + 16, p.y + 11, "DOCUMENTS", theme.text_dim, 1);
    {
        char cnt[16];
        snprintf(cnt, (size_t)sizeof cnt, "%d", g_rd.nfiles);
        text_right(c, p.x + p.w - 16, p.y + 11, cnt, theme.accent2, 1);
    }
    hline(c, p.x + 1, p.y + 34, p.w - 2, theme.border);

    if (g_rd.nfiles == 0) {
        text_center(c, p.x + p.w / 2, p.y + p.h / 2 - 8,
                    "No documents", theme.text_dim, 1);
    } else {
        for (i = 0; i < p.visible; i++) {
            int idx = g_rd.picker_scroll + i;
            int ry, selected, hover, is_md, current;
            unsigned int fg, fg2;
            const char *nm;

            if (idx >= g_rd.nfiles) break;
            ry = p.rows_y + i * p.row_h;
            selected = (idx == g_rd.picker_sel);
            hover = (idx == g_rd.picker_hover);
            nm = g_rd.files[idx];
            is_md = is_md_name(nm);
            current = (strcmp(nm, g_rd.name) == 0);

            if (selected)
                rect_round(c, p.x + 8, ry + 2, p.w - 16, p.row_h - 4, 6, theme.accent);
            else if (hover)
                rect_round(c, p.x + 8, ry + 2, p.w - 16, p.row_h - 4, 6, theme.panel2);

            fg = selected ? C_BLACK : theme.text;
            fg2 = selected ? RGB(20, 40, 45) : theme.text_dim;

            if (current)
                disc(c, p.x + 22, ry + p.row_h / 2, 3, selected ? C_BLACK : theme.accent);
            if (!selected && current) fg = theme.accent;

            draw_ellipsis(c, p.x + 34, ry + (p.row_h - 16) / 2,
                          p.w - 34 - 62, nm, fg, 1);
            text_right(c, p.x + p.w - 16, ry + (p.row_h - 16) / 2,
                       is_md ? "MD" : "TXT", fg2, 1);
        }
    }

    hline(c, p.x + 1, p.y + p.h - p.footer_h, p.w - 2, theme.border);
    text_center(c, p.x + p.w / 2, p.y + p.h - 21,
                "Up/Down - Enter open - Esc close", theme.text_dim, 1);
}

static void draw_status(Canvas *c, const View *v)
{
    char buf[64];
    int y = v->status_y;
    int ty = y + (v->status_h - 16) / 2;
    int x = MX;
    int right = v->w - MX;
    int pct = 0;
    int cur_line = 1;
    int namew, shown;

    rect(c, 0, y, v->w, v->status_h, theme.panel2);
    hline(c, 0, y, v->w, theme.border);

    if (g_rd.rows > 0) {
        int ri = clampi(g_rd.top, 0, g_rd.rows - 1);
        cur_line = gm_row[ri].line + 1;
        if (g_rd.max_top > 0 && g_rd.top >= g_rd.max_top) cur_line = g_rd.lines;
    } else {
        cur_line = 0;
    }
    if (g_rd.total_h > 0) {
        int px = top_pixel();
        int range = g_rd.total_h - v->view_h;
        if (range > 0) pct = (int)((long long)px * 100 / range);
        else pct = 100;
        if (g_rd.max_top > 0 && g_rd.top >= g_rd.max_top) pct = 100;
    }
    pct = clampi(pct, 0, 100);

    /* right side: UTF-8 note, percentage, position */
    {
        const char *enc = "UTF-8";
        int ew = text_w(enc, 1) + 18;
        int ex = right - ew;
        rect_round(c, ex, ty - 3, ew, 22, 11, theme.panel);
        text_center(c, ex + ew / 2, ty + 1, enc, theme.text_dim, 1);
        right = ex - 14;
    }
    snprintf(buf, (size_t)sizeof buf, "%d%%", pct);
    text_right(c, right, ty, buf, theme.accent, 1);
    right -= text_w(buf, 1) + 16;
    snprintf(buf, (size_t)sizeof buf, "%d / %d", cur_line, g_rd.lines);
    text_right(c, right, ty, buf, theme.text, 1);
    right -= text_w(buf, 1) + 6;
    text_right(c, right, ty, tr("Line"), theme.text_dim, 1);
    right -= text_w(tr("Line"), 1) + 18;

    /* left side: file name, size, line count */
    namew = right - x - 200;
    if (namew > 320) namew = 320;
    if (namew < 90) namew = 90;
    shown = text_w(g_rd.name, 1);
    if (shown > namew) shown = namew;
    draw_ellipsis(c, x, ty, namew, g_rd.name, theme.text, 1);
    x += shown + 14;

    vline(c, x, ty - 2, 12, theme.border);
    x += 12;
    format_size(buf, (int)sizeof buf, g_rd.size);
    text(c, x, ty, buf, theme.text_dim, 1);
    x += text_w(buf, 1) + 14;

    vline(c, x, ty - 2, 12, theme.border);
    x += 12;
    {
        char num[16];
        snprintf(num, (size_t)sizeof num, "%d", g_rd.lines);
        text(c, x, ty, num, theme.text_dim, 1);
        x += text_w(num, 1) + 6;
    }
    text(c, x, ty, tr("Lines"), theme.text_dim, 1);
    x += text_w(tr("Lines"), 1) + 14;

    /* middle: link address or key help */
    {
        int avail = right - x - 12;
        if (g_rd.hover_link > 0 && g_rd.hover_link <= g_nlink) {
            const Link *L = &gm_link[g_rd.hover_link - 1];
            char url[256];
            int n = L->url_len;
            if (n > (int)sizeof url - 1) n = (int)sizeof url - 1;
            memcpy(url, gm_url + L->url_off, (size_t)n);
            url[n] = 0;
            if (avail > 60) {
                text(c, x, ty, "URL", theme.text_dim, 1);
                draw_ellipsis(c, x + 34, ty, avail - 34, url, theme.accent2, 1);
            }
        } else if (avail > 80) {
            const char *hint = "wheel scroll - +/- zoom - o documents";
            int hw = text_w(hint, 1);
            if (hw <= avail)
                text(c, x + (avail - hw) / 2, ty, hint, theme.text_dim, 1);
        }
    }
}

/* ---------------------------------------------------------------- */
/* app callbacks                                                     */
/* ---------------------------------------------------------------- */
static void draw(App *a, Canvas *c)
{
    View v;

    (void)a;
    if (!a->state) return;
    g_rd.hover_link = 0;
    view_layout(&v);
    if (v.w != g_rd.last_w || v.h != g_rd.last_h) {
        reflow();
        view_layout(&v);
    }

    draw_header(c, &v);
    draw_content(c, &v);
    draw_scrollbar(c, &v);
    if (g_rd.picker) draw_picker(c, &v);
    draw_status(c, &v);
}

static void scroll_rows(int delta)
{
    g_rd.top = clampi(g_rd.top + delta, 0, g_rd.max_top);
}

static void sb_drag_to(const View *v, int my)
{
    Sb sb;
    int rel, space;

    sb_calc(v, &sb);
    if (!sb.has) return;
    rel = my - g_rd.drag_grab - sb.y;
    space = sb.h - sb.thumb_h;
    if (space <= 0) return;
    rel = clampi(rel, 0, space);
    scroll_to_px(sb.max_px > 0 ? rel * sb.max_px / space : 0);
}

static void event(App *a, const Event *e)
{
    View v;
    Pick p;

    if (!a->state) return;
    view_layout(&v);

    switch (e->type) {
    case EV_MOUSE_MOVE:
        g_rd.mx = e->x;
        g_rd.my = e->y;
        if (g_rd.picker) {
            int row;
            picker_calc(&v, &p);
            row = (e->y - p.rows_y) / p.row_h;
            if (e->x >= p.x && e->x < p.x + p.w &&
                e->y >= p.rows_y && e->y < p.rows_y + p.rows_h &&
                row >= 0 && row < p.visible &&
                g_rd.picker_scroll + row < g_rd.nfiles)
                g_rd.picker_hover = g_rd.picker_scroll + row;
            else
                g_rd.picker_hover = -1;
        } else {
            g_rd.picker_hover = -1;
        }
        if (g_rd.drag) sb_drag_to(&v, e->y);
        a->dirty = 1;
        break;

    case EV_MOUSE_DOWN: {
        int bx, by, bw, bh;

        g_rd.mx = e->x;
        g_rd.my = e->y;

        if (g_rd.picker) {
            picker_calc(&v, &p);
            if (e->x >= p.x && e->x < p.x + p.w &&
                e->y >= p.y && e->y < p.y + p.h) {
                int row = (e->y - p.rows_y) / p.row_h;
                if (e->y >= p.rows_y && e->y < p.rows_y + p.rows_h &&
                    row >= 0 && row < p.visible) {
                    int idx = g_rd.picker_scroll + row;
                    if (idx < g_rd.nfiles) {
                        g_rd.picker_sel = idx;
                        picker_open_selected();
                    }
                }
            } else {
                g_rd.picker = 0;
            }
            a->dirty = 1;
            break;
        }

        /* Only fill the editor. Following a link never starts a transfer. */
        if (g_rd.hover_link>0 && g_rd.hover_link<=g_nlink && e->button==1) {
            const Link *l=&gm_link[g_rd.hover_link-1];
            const char *url=gm_url+l->url_off;
            if(l->url_len<2048 && (!strncmp(url,"https://",8) || !strncmp(url,"http://",7))) {
                wm_open_arg("downloads",url);
                return;
            }
        }
        docs_button_rect(&v, &bx, &by, &bw, &bh);
        if (e->x >= bx && e->x < bx + bw && e->y >= by && e->y < by + bh) {
            open_picker();
            a->dirty = 1;
            break;
        }

        {
            Sb sb;
            sb_calc(&v, &sb);
            if (sb.has && e->x >= sb.x - 6 && e->x < sb.x + sb.w + 6 &&
                e->y >= sb.y && e->y < sb.y + sb.h) {
                if (e->y >= sb.thumb_y && e->y < sb.thumb_y + sb.thumb_h)
                    g_rd.drag_grab = e->y - sb.thumb_y;
                else
                    g_rd.drag_grab = sb.thumb_h / 2;
                g_rd.drag = 1;
                sb_drag_to(&v, e->y);
                a->dirty = 1;
            }
        }
        break;
    }

    case EV_MOUSE_UP:
        g_rd.drag = 0;
        a->dirty = 1;
        break;

    case EV_WHEEL:
        if (g_rd.picker) {
            if (e->delta > 0) g_rd.picker_sel++;
            else if (e->delta < 0) g_rd.picker_sel--;
            g_rd.picker_sel = clampi(g_rd.picker_sel, 0, g_rd.nfiles > 0 ? g_rd.nfiles - 1 : 0);
            picker_ensure_visible();
        } else {
            scroll_rows(e->delta > 0 ? 3 : (e->delta < 0 ? -3 : 0));
        }
        a->dirty = 1;
        break;

    case EV_KEY:
        if (g_rd.picker) {
            switch (e->key) {
            case K_ESC:
            case 'o':
            case 'O':
                g_rd.picker = 0;
                break;
            case K_UP:
                g_rd.picker_sel--;
                if (g_rd.picker_sel < 0) g_rd.picker_sel = 0;
                picker_ensure_visible();
                break;
            case K_DOWN:
                g_rd.picker_sel++;
                if (g_rd.picker_sel > g_rd.nfiles - 1) g_rd.picker_sel = g_rd.nfiles - 1;
                if (g_rd.picker_sel < 0) g_rd.picker_sel = 0;
                picker_ensure_visible();
                break;
            case K_HOME:
                g_rd.picker_sel = 0;
                picker_ensure_visible();
                break;
            case K_END:
                g_rd.picker_sel = g_rd.nfiles > 0 ? g_rd.nfiles - 1 : 0;
                picker_ensure_visible();
                break;
            case K_ENTER:
                picker_open_selected();
                break;
            default:
                return;
            }
            a->dirty = 1;
            break;
        }

        switch (e->key) {
        case K_UP:    scroll_rows(-1); break;
        case K_DOWN:  scroll_rows(1); break;
        case K_PGUP:  scroll_rows(-g_rd.vis_rows); break;
        case K_PGDN:  scroll_rows(g_rd.vis_rows); break;
        case K_HOME:  g_rd.top = 0; break;
        case K_END:   g_rd.top = g_rd.max_top; break;
        case '+':
        case '=':     set_zoom(g_rd.scale + 1); break;
        case '-':
        case '_':     set_zoom(g_rd.scale - 1); break;
        case 'o':
        case 'O':     open_picker(); break;
        default:      return;
        }
        a->dirty = 1;
        break;

    case EV_RESIZE:
        reflow();
        a->dirty = 1;
        break;

    default:
        break;
    }
}

static int init(App *a)
{
    const char *arg;

    memset(&g_rd, 0, sizeof g_rd);
    g_rd.scale = 1;
    g_rd.mx = -1;
    g_rd.my = -1;
    g_rd.picker_hover = -1;
    g_rd.picker_scroll = 0;

#ifndef HMH_HOST
    seed_docs();
#endif
    scan_docs();

    arg = wm_launch_arg();
    if (arg && arg[0] && load_file(arg)) {
        /* opened from Files / the desktop */
    } else {
        load_demo();
        if (arg && arg[0]) g_rd.error = 1;
    }

    a->state = &g_rd;
    a->dirty = 1;
    return 0;
}

static void tick(App *a, unsigned now_ms)
{
    (void)a;
    (void)now_ms;
}

static void close_app(App *a)
{
    (void)a;
}

App app_reader = { "reader", "Reader", RGB(110, 170, 255),
                   init, draw, event, tick, close_app, NULL, 0 };
