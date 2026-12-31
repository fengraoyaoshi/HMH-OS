/* ============================================================
 *  HMH OS - gui.c : desktop shell, drawing primitives, widgets
 * ============================================================ */
#define _GNU_SOURCE
#include "gui.h"
#include "pixels.h"
#include "text_metrics.h"


#include <stdlib.h>
#include <math.h>
#include <sys/stat.h>
#ifndef HMH_HOST
#include <sys/mman.h>
#endif
#include <time.h>
#include <unistd.h>

Theme theme;

/* ---------------------------------------------------------------- */
/* theme                                                             */
/* ---------------------------------------------------------------- */
void theme_dark(void)
{
    theme.bg       = RGB(18, 20, 28);
    theme.bg2      = RGB(9, 10, 16);
    theme.panel    = RGB(30, 33, 44);
    theme.panel2   = RGB(41, 45, 59);
    theme.border   = RGB(58, 63, 80);
    theme.text     = RGB(232, 236, 244);
    theme.text_dim = RGB(140, 148, 166);
    theme.accent   = RGB(0, 190, 220);
    theme.accent2  = RGB(70, 220, 245);
    theme.danger   = RGB(230, 80, 90);
    theme.success  = RGB(90, 210, 130);
}

void theme_light(void)
{
    theme.bg       = RGB(232, 236, 243);
    theme.bg2      = RGB(208, 214, 224);
    theme.panel    = RGB(250, 251, 253);
    theme.panel2   = RGB(233, 237, 243);
    theme.border   = RGB(196, 203, 214);
    theme.text     = RGB(24, 28, 36);
    theme.text_dim = RGB(96, 104, 118);
    theme.accent   = RGB(0, 140, 190);
    theme.accent2  = RGB(0, 108, 150);
    theme.danger   = RGB(200, 50, 60);
    theme.success  = RGB(40, 150, 90);
}

void theme_accent(unsigned int c)
{
    theme.accent = c;
    /* derive a lighter companion */
    unsigned r = (c >> 16) & 0xff, g = (c >> 8) & 0xff, b = c & 0xff;
    if (r < 200) r += 50;
    if (g < 200) g += 50;
    if (b < 200) b += 50;
    theme.accent2 = RGB(r, g, b);
}

/* ---------------------------------------------------------------- */
/* canvas                                                            */
/* ---------------------------------------------------------------- */
void canvas_init(Canvas *c, unsigned int *p, int w, int h)
{
    c->px = p; c->w = w; c->h = h;
    c->ox = 0; c->oy = 0;
    c->cx0 = 0; c->cy0 = 0; c->cx1 = w; c->cy1 = h;
}

void canvas_clip(Canvas *c, int x, int y, int w, int h)
{
    if (x > c->cx0) c->cx0 = x;
    if (y > c->cy0) c->cy0 = y;
    if (x + w < c->cx1) c->cx1 = x + w;
    if (y + h < c->cy1) c->cy1 = y + h;
    if (c->cx1 < c->cx0) c->cx1 = c->cx0;
    if (c->cy1 < c->cy0) c->cy1 = c->cy0;
}

void canvas_clip_reset(Canvas *c) { c->cx0 = c->ox; c->cy0 = c->oy; c->cx1 = c->ox + (c->w - c->ox); c->cy1 = c->oy + (c->h - c->oy); }

void px(Canvas *c, int x, int y, unsigned int col)
{
    int ax = x + c->ox, ay = y + c->oy;
    if (ax < c->cx0 || ax >= c->cx1 || ay < c->cy0 || ay >= c->cy1) return;
    c->px[(size_t)ay * c->w + ax] = col;
}

void canvas_clear(Canvas *c, unsigned int col)
{
    for (int ay = c->cy0; ay < c->cy1; ay++) {
        unsigned int *row = c->px + (size_t)ay * c->w;
        for (int ax = c->cx0; ax < c->cx1; ax++) row[ax] = col;
    }
}

void rect(Canvas *c, int x, int y, int w, int h, unsigned int col)
{
    int ax = x + c->ox, ay = y + c->oy;
    int x0 = ax < c->cx0 ? c->cx0 : ax;
    int y0 = ay < c->cy0 ? c->cy0 : ay;
    int x1 = ax + w > c->cx1 ? c->cx1 : ax + w;
    int y1 = ay + h > c->cy1 ? c->cy1 : ay + h;
    for (int yy = y0; yy < y1; yy++) {
        unsigned int *row = c->px + (size_t)yy * c->w;
        for (int xx = x0; xx < x1; xx++) row[xx] = col;
    }
}

static unsigned int blend(unsigned int dst, unsigned int src, int a)
{
    unsigned int dr = (dst >> 16) & 0xff, dg = (dst >> 8) & 0xff, db = dst & 0xff;
    unsigned int sr = (src >> 16) & 0xff, sg = (src >> 8) & 0xff, sb = src & 0xff;
    unsigned int r = (sr * a + dr * (255 - a)) / 255;
    unsigned int g = (sg * a + dg * (255 - a)) / 255;
    unsigned int b = (sb * a + db * (255 - a)) / 255;
    return RGB(r, g, b);
}

void rect_alpha(Canvas *c, int x, int y, int w, int h, unsigned int col, int alpha)
{
    int ax = x + c->ox, ay = y + c->oy;
    int left = ax < c->cx0 ? c->cx0 : ax;
    int right = ax+w > c->cx1 ? c->cx1 : ax+w;
    int end = ay+h > c->cy1 ? c->cy1 : ay+h;
    if (left>=right) return;
    for (int yy=ay<c->cy0 ? c->cy0 : ay; yy<end; ++yy)
        pix_tint(c->px+(size_t)yy*c->w+left, right-left, col, alpha);

}

void rect_round(Canvas *c, int x, int y, int w, int h, int r, unsigned int col)
{
    if (r < 1) { rect(c, x, y, w, h, col); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    rect(c, x + r, y, w - 2 * r, h, col);
    rect(c, x, y + r, r, h - 2 * r, col);
    rect(c, x + w - r, y + r, r, h - 2 * r, col);
    /* corners */
    for (int dy = 0; dy < r; dy++) {
        for (int dx = 0; dx < r; dx++) {
            int ddx = r - dx - 1, ddy = r - dy - 1;
            if (ddx * ddx + ddy * ddy <= r * r) {
                px(c, x + dx, y + dy, col);
                px(c, x + w - 1 - dx, y + dy, col);
                px(c, x + dx, y + h - 1 - dy, col);
                px(c, x + w - 1 - dx, y + h - 1 - dy, col);
            }
        }
    }
}

void frame(Canvas *c, int x, int y, int w, int h, unsigned int col)
{
    hline(c, x, y, w, col);
    hline(c, x, y + h - 1, w, col);
    vline(c, x, y, h, col);
    vline(c, x + w - 1, y, h, col);
}

void hline(Canvas *c, int x, int y, int w, unsigned int col) { rect(c, x, y, w, 1, col); }
void vline(Canvas *c, int x, int y, int h, unsigned int col) { rect(c, x, y, 1, h, col); }

void line(Canvas *c, int x0, int y0, int x1, int y1, unsigned int col)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        px(c, x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}


/* ================================================================
 *  Liquid Glass
 *
 *  Frosted, translucent surfaces: the backdrop is blurred in place,
 *  tinted, given a soft top-light gradient, a specular rim and a
 *  subtle highlight that follows the pointer, then the rounded
 *  corners are restored from a snapshot.
 * ================================================================ */

/* current pointer position (maintained by gui_event, used by the glass too) */
static int g_mouse_x = -1, g_mouse_y = -1, g_mouse_down;

/* wallpaper caches: the glass samples the pre-blurred copy when the area
 * behind a panel is just the desktop wallpaper */
static unsigned int *g_wall;
static unsigned int *g_wall_blur;
static int g_wall_w, g_wall_h;
/* Interpolate the smooth background from a half-resolution grid. */
static inline unsigned half_rgb(unsigned a,unsigned b)
{
    return (a&b)+(((a^b)&0xfefefe)>>1);
}
static inline unsigned wall_color(int x,int y)
{
    int stride=g_wall_w/2+1;
    const unsigned *p=g_wall+(size_t)(y/2)*stride+x/2;
    unsigned top=(x&1)?half_rgb(p[0],p[1]):p[0];
    if(!(y&1)) return top;
    p+=stride;
    return half_rgb(top,(x&1)?half_rgb(p[0],p[1]):p[0]);
}
static void wall_row(unsigned *row,int y,int start,int end)
{
    if(start>=end) return;
    if(start&1){ row[start]=wall_color(start,y); ++start; }
    int stride=g_wall_w/2+1;
    const unsigned *p=g_wall+(size_t)(y/2)*stride+start/2;
    pix_expand(row+start,p,(y&1)?p+stride:NULL,end-start);
}
static unsigned wall_soft(int x,int y)
{
    return g_wall_blur[(size_t)(y/4)*((g_wall_w+3)/4)+x/4];
}

/* window manager state (defined further down, needed by the glass) */
static struct App *g_active;
static int g_win_x, g_win_y, g_win_w, g_win_h;
static int g_fullscreen;

static unsigned int *g_glass_snap;
static size_t        g_glass_cap;

static void glass_ensure(size_t n)
{
    if (g_glass_cap >= n) return;
    free(g_glass_snap);
    g_glass_snap = malloc(n * sizeof(unsigned int));
    g_glass_cap = g_glass_snap ? n : 0;
}

/* one horizontal box blur pass over a w*h buffer (in place) */
static void box_blur_h(unsigned int *b, int w, int h, int r)
{
    if (r < 1) return;
    unsigned int *line = malloc((size_t)w * sizeof(unsigned int));
    if (!line) return;
    int div = 2 * r + 1;
    for (int y = 0; y < h; y++) {
        unsigned int *row = b + (size_t)y * w;
        memcpy(line, row, (size_t)w * sizeof(unsigned int));
        int sr = 0, sg = 0, sb = 0;
        for (int i = -r; i <= r; i++) {
            int x = i < 0 ? 0 : (i >= w ? w - 1 : i);
            unsigned int p = line[x];
            sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255;
        }
        for (int x = 0; x < w; x++) {
            unsigned int o = ((unsigned)(sr / div) << 16) | ((unsigned)(sg / div) << 8) | (unsigned)(sb / div);
            row[x] = o;
            int xa = x + r + 1; if (xa >= w) xa = w - 1;
            int xr = x - r;     if (xr < 0) xr = 0;
            unsigned int pa = line[xa], pr = line[xr];
            sr += (int)((pa >> 16) & 255) - (int)((pr >> 16) & 255);
            sg += (int)((pa >> 8) & 255) - (int)((pr >> 8) & 255);
            sb += (int)(pa & 255) - (int)(pr & 255);
        }
    }
    free(line);
}

static void box_blur_v(unsigned int *b, int w, int h, int r)
{
    if (r < 1) return;
    unsigned int *col = malloc((size_t)h * sizeof(unsigned int));
    if (!col) return;
    int div = 2 * r + 1;
    for (int x = 0; x < w; x++) {
        for (int y = 0; y < h; y++) col[y] = b[(size_t)y * w + x];
        int sr = 0, sg = 0, sb = 0;
        for (int i = -r; i <= r; i++) {
            int y = i < 0 ? 0 : (i >= h ? h - 1 : i);
            unsigned int p = col[y];
            sr += (p >> 16) & 255; sg += (p >> 8) & 255; sb += p & 255;
        }
        for (int y = 0; y < h; y++) {
            b[(size_t)y * w + x] = ((unsigned)(sr / div) << 16) | ((unsigned)(sg / div) << 8) | (unsigned)(sb / div);
            int ya = y + r + 1; if (ya >= h) ya = h - 1;
            int yr = y - r;     if (yr < 0) yr = 0;
            unsigned int pa = col[ya], pr = col[yr];
            sr += (int)((pa >> 16) & 255) - (int)((pr >> 16) & 255);
            sg += (int)((pa >> 8) & 255) - (int)((pr >> 8) & 255);
            sb += (int)(pa & 255) - (int)(pr & 255);
        }
    }
    free(col);
}

/* blur + tint + rim; (x,y,w,h) are screen coordinates, radius in pixels */
void glass_panel(Canvas *c, int x, int y, int w, int h, int rad, int tint_alpha, int blur_r)
{
    if (w <= 0 || h <= 0) return;

    /* clamp to the canvas and its clip window */
    int x0 = x < c->cx0 ? c->cx0 : x;
    int y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + w; if (x1 > c->cx1) x1 = c->cx1;
    int y1 = y + h; if (y1 > c->cy1) y1 = c->cy1;
    if (x0 >= x1 || y0 >= y1) return;
    int bw = x1 - x0, bh = y1 - y0;

    size_t n = (size_t)bw * bh;
    glass_ensure(n);
    if (!g_glass_snap) return;

    /* snapshot so the rounded corners can be restored untouched */
    for (int j = 0; j < bh; j++)
        memcpy(g_glass_snap + (size_t)j * bw, c->px + (size_t)(y0 + j) * c->w + x0,
               (size_t)bw * sizeof(unsigned int));

    /* Fast path: nothing but the wallpaper is behind this panel, so sample the
     * pre-blurred wallpaper instead of blurring in place every frame. */
    int wall_ok = g_wall_blur && g_wall_w == c->w && g_wall_h == c->h;
    if (wall_ok && g_active && !g_fullscreen) {
        /* the window is drawn on top of the wallpaper - that is fine, but a
         * panel overlapping the window must blur live pixels instead */
        if (x0 < g_win_x + g_win_w && x1 > g_win_x &&
            y0 < g_win_y + g_win_h && y1 > g_win_y)
            wall_ok = 0;
    }
    if (wall_ok) {
        for(int j=0;j<bh;j++) for(int i=0;i<bw;i++)
            c->px[(size_t)(y0+j)*c->w+x0+i]=wall_soft(x0+i,y0+j);
    } else {
    /* blur the live pixels */
    for (int j = 0; j < bh; j++)
        memcpy(c->px + (size_t)(y0 + j) * c->w + x0, g_glass_snap + (size_t)j * bw,
               (size_t)bw * sizeof(unsigned int));
    unsigned int *region = malloc(n * sizeof(unsigned int));
    if (region) {
        for (int j = 0; j < bh; j++)
            memcpy(region + (size_t)j * bw, c->px + (size_t)(y0 + j) * c->w + x0,
                   (size_t)bw * sizeof(unsigned int));
        box_blur_h(region, bw, bh, blur_r);
        box_blur_v(region, bw, bh, blur_r);
        box_blur_h(region, bw, bh, blur_r > 2 ? blur_r - 2 : blur_r);
        for (int j = 0; j < bh; j++)
            memcpy(c->px + (size_t)(y0 + j) * c->w + x0, region + (size_t)j * bw,
                   (size_t)bw * sizeof(unsigned int));
        free(region);
    }
    }

    /* tint, vertical sheen and a pointer-following highlight */
    int cx = g_mouse_x, cy = g_mouse_y;
    for (int j = 0; j < bh; j++) {
        int sy = y0 + j;
        int top = h > 0 ? (j * 255 / h) : 0;
        for (int i = 0; i < bw; i++) {
            unsigned int *p = c->px + (size_t)sy * c->w + (x0 + i);
            unsigned int col = blend(*p, theme.panel, tint_alpha);
            /* gentle top light, slightly stronger in the middle */
            int sheen = 26 - top * 30 / 255;
            if (sheen > 0) col = blend(col, C_WHITE, sheen);
            else col = blend(col, theme.bg2, -sheen / 2);
            /* liquid highlight around the pointer */
            if (cx >= 0) {
                int dx = x0 + i - cx, dy = sy - cy;
                int d2 = dx * dx + dy * dy;
                if (d2 < 120 * 120) {
                    int a = (120 - (int)sqrt((double)d2)) * 32 / 120;
                    if (a > 0) col = blend(col, theme.accent2, a);
                }
            }
            *p = col;
        }
    }

    /* specular rim: light on the top/left edges, shadow at the bottom */
    for (int i = 0; i < bw; i++) {
        c->px[(size_t)y0 * c->w + (x0 + i)] = blend(c->px[(size_t)y0 * c->w + (x0 + i)], C_WHITE, 90);
        c->px[(size_t)(y1 - 1) * c->w + (x0 + i)] = blend(c->px[(size_t)(y1 - 1) * c->w + (x0 + i)], RGB(0, 0, 0), 70);
    }
    for (int j = 0; j < bh; j++) {
        c->px[(size_t)(y0 + j) * c->w + x0] = blend(c->px[(size_t)(y0 + j) * c->w + x0], C_WHITE, 60);
        c->px[(size_t)(y0 + j) * c->w + (x1 - 1)] = blend(c->px[(size_t)(y0 + j) * c->w + (x1 - 1)], RGB(0, 0, 0), 50);
    }

    /* restore everything outside the rounded rectangle */
    if (rad > 0) {
        int r2 = rad * rad;
        for (int j = 0; j < bh; j++) {
            int sy = y0 + j;
            int dy = 0;
            if (sy < y + rad) dy = (y + rad) - sy;
            else if (sy >= y + h - rad) dy = sy - (y + h - rad - 1);
            if (dy <= 0) continue;
            for (int i = 0; i < bw; i++) {
                int sx = x0 + i;
                int dx = 0;
                if (sx < x + rad) dx = (x + rad) - sx;
                else if (sx >= x + w - rad) dx = sx - (x + w - rad - 1);
                if (dx * dx + dy * dy > r2)
                    c->px[(size_t)sy * c->w + sx] = g_glass_snap[(size_t)j * bw + i];
            }
        }
    }
}
/* soft drop shadow around a rounded rectangle (drawn under the glass) */
void soft_shadow(Canvas *c, int x, int y, int w, int h, int spread, int strength)
{
    for (int j = -spread; j < h + spread; j++) {
        int sy = y + j;
        if (sy < c->cy0 || sy >= c->cy1) continue;
        int dy = j < 0 ? -j : (j >= h ? j - h + 1 : 0);
        for (int i = -spread; i < w + spread; i++) {
            int sx = x + i;
            if (sx < c->cx0 || sx >= c->cx1) continue;
            int dx = i < 0 ? -i : (i >= w ? i - w + 1 : 0);
            if (dx == 0 && dy == 0) continue;          /* inside: no shadow */
            int d = dx > dy ? dx : dy;
            if (d >= spread) continue;
            int a = strength * (spread - d) / spread;
            unsigned int *p = c->px + (size_t)sy * c->w + sx;
            *p = blend(*p, RGB(0, 0, 0), a);
        }
    }
}

/* a soft light gradient across a rect: glass looks lit from above */
void glass_sheen(Canvas *c, int x, int y, int w, int h, int strength)
{
    if (h <= 0 || strength <= 0) return;
    for (int j = 0; j < h; j++) {
        int sy = y + j;
        if (sy < c->cy0 || sy >= c->cy1) continue;
        int a = strength * (h - j) / h;
        if (a <= 0) continue;
        int x0 = x < c->cx0 ? c->cx0 : x;
        int x1 = x + w > c->cx1 ? c->cx1 : x + w;
        unsigned int *row = c->px + (size_t)sy * c->w;
        if (x1>x0) pix_tint(row+x0,x1-x0,C_WHITE,a);
    }
}
/* snapshot/restore helpers so window content can be masked to rounded corners */
/* Only the four corner cutouts need to be restored. */
static unsigned corner[4][15][15];
static void window_corners(Canvas *c,int x,int y,int w,int h,int restore)
{
    for(int q=0;q<4;q++) for(int j=0;j<15;j++) for(int i=0;i<15;i++){
        if((15-i)*(15-i)+(15-j)*(15-j)<=225) continue;
        int sx=x+((q&1)?w-1-i:i),sy=y+((q&2)?h-1-j:j);
        if(sx<c->cx0||sx>=c->cx1||sy<c->cy0||sy>=c->cy1) continue;
        unsigned *p=c->px+(size_t)sy*c->w+sx;
        if(restore) *p=corner[q][j][i]; else corner[q][j][i]=*p;
    }
}
void gradient_v(Canvas *c, int x, int y, int w, int h, unsigned int top, unsigned int bottom)
{
    for (int i = 0; i < h; i++) {
        int t = h > 1 ? (i * 255) / (h - 1) : 0;
        unsigned int col = blend(bottom, top, t);
        rect(c, x, y + i, w, 1, col);
    }
}

void canvas_blit(Canvas *c, int x, int y, int w, int h, const unsigned int *src)
{
    for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < w; xx++) {
            unsigned int v = src[(size_t)yy * w + xx];
            if (v >> 24) px(c, x + xx, y + yy, v & 0xffffff);
        }
}

/* ---------------------------------------------------------------- */
/* text: 8x16 ASCII + 16x16 CJK, UTF-8 aware, auto-translated       */
/* ---------------------------------------------------------------- */
int g_lang_current = LANG_EN;

void set_lang(int l) { g_lang_current = (l == LANG_ZH) ? LANG_ZH : LANG_EN; }

void lang_save(void)
{
#ifndef HMH_HOST
    const char *paths[] = { "/data/hmh/lang", "/etc/lang", 0 };
#else
    const char *paths[] = { "lang.txt", 0 };
#endif
    for (int i = 0; paths[i]; i++) {
        FILE *f = fopen(paths[i], "w");
        if (f) { fputs(g_lang_current == LANG_ZH ? "zh\n" : "en\n", f); fclose(f); return; }
#ifndef HMH_HOST
        if (i == 0) {
            /* create the directory once, then retry */
            mkdir("/data/hmh", 0755);
            f = fopen(paths[i], "w");
            if (f) { fputs(g_lang_current == LANG_ZH ? "zh\n" : "en\n", f); fclose(f); return; }
        }
#endif
    }
}

static void lang_load(void)
{
#ifndef HMH_HOST
    const char *paths[] = { "/data/hmh/lang", "/etc/lang", 0 };
#else
    const char *paths[] = { "lang.txt", 0 };
#endif
    for (int i = 0; paths[i]; i++) {
        FILE *f = fopen(paths[i], "r");
        if (!f) continue;
        char buf[8] = "";
        if (fgets(buf, sizeof buf, f)) {
            if (buf[0] == 'z') set_lang(LANG_ZH);
            else set_lang(LANG_EN);
        }
        fclose(f);
        return;
    }
}

/* ---- 16x16 font ---- */
static unsigned char *g_font;
static int g_font_n;
static int g_font_tried;

static void font_load(void)
{
    if (g_font_tried) return;
    g_font_tried = 1;
#ifndef HMH_HOST
    const char *paths[] = { "/usr/share/hmh/cjk16.bin", "gui/cjk16.bin",
                            "cjk16.bin", "share/files/gui/cjk16.bin", 0 };
#else
    const char *paths[] = { "gui/cjk16.bin", "cjk16.bin", "share/files/gui/cjk16.bin", 0 };
#endif
    for (int i = 0; paths[i]; i++) {
        FILE *f = fopen(paths[i], "rb");
        if (!f) continue;
        char magic[4];
        unsigned int n = 0;
        if (fread(magic, 1, 4, f) == 4 && !memcmp(magic, "CJK1", 4) &&
            fread(&n, 4, 1, f) == 1 && n > 0 && n < 70000) {
#ifndef HMH_HOST
            struct stat st;
            size_t length=8+(size_t)n*36;
            if(!fstat(fileno(f),&st) && st.st_size==(off_t)length) {
                void *map=mmap(NULL,length,PROT_READ,MAP_PRIVATE,fileno(f),0);
                if(map!=MAP_FAILED) {
                    g_font=(unsigned char*)map+8;
                    g_font_n=(int)n;
                    fclose(f);
                    return;
                }
            }
#endif
            unsigned char *buf = malloc((size_t)n * 36);
            if (buf && fread(buf, 36, n, f) == n) {
                g_font = buf;
                g_font_n = (int)n;
            } else {
                free(buf);
            }
        }
        fclose(f);
        if (g_font) return;
    }
}

static const unsigned char *font_lookup(unsigned int cp)
{
    if (!g_font) return 0;
    int lo = 0, hi = g_font_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        const unsigned char *e = g_font + (size_t)mid * 36;
        unsigned int v = (unsigned int)e[0] | ((unsigned int)e[1] << 8) |
                         ((unsigned int)e[2] << 16) | ((unsigned int)e[3] << 24);
        if (v == cp) return e + 4;
        if (v < cp) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

const unsigned char *wm_font_bitmap(unsigned cp)
{
    font_load();
    return font_lookup(cp);
}

static int utf8_decode(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    int n = 1;
    unsigned int cp;
    if (p[0] < 0x80) { *pp = p + 1; return p[0]; }
    if ((p[0] & 0xE0) == 0xC0) { n = 2; cp = p[0] & 0x1F; }
    else if ((p[0] & 0xF0) == 0xE0) { n = 3; cp = p[0] & 0x0F; }
    else if ((p[0] & 0xF8) == 0xF0) { n = 4; cp = p[0] & 0x07; }
    else { *pp = p + 1; return 0xFFFD; }
    for (int i = 1; i < n; i++) {
        if (p[i] == 0 || (p[i] & 0xC0) != 0x80) { *pp = p + 1; return 0xFFFD; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *pp = p + n;
    return (int)cp;
}

static void glyph16(Canvas *c, int x, int y, const unsigned char *bits, unsigned int col, int scale)
{
    for (int row = 0; row < 16; row++) {
        unsigned int v = ((unsigned int)bits[row * 2] << 8) | bits[row * 2 + 1];
        if (!v) continue;
        for (int col_i = 0; col_i < 16; col_i++) {
            if (!(v & (0x8000u >> col_i))) continue;
            if (scale == 1) {
                px(c, x + col_i, y + row, col);
            } else {
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++)
                        px(c, x + col_i * scale + sx, y + row * scale + sy, col);
            }
        }
    }
}

int text_h(int scale) { return 16 * scale; }

int text_w(const char *s, int scale)
{
    s = tr(s);
    font_load();
    int w = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int cp = utf8_decode(&p);
        if (cp < 0x80) w += 8 * scale;
        else w += font_lookup((unsigned int)cp) ? 16 * scale : 8 * scale;
    }
    return w;
}

#include "ui_type.inc"
/* 4-bit coverage. Average source samples at small sizes to keep thin strokes. */
static int smooth_text(Canvas *c,int x,int y,int cp,unsigned color,int scale)
{
    const unsigned char *mask;
    int w=8*scale, k=3;
    if(cp>=32 && cp<127) mask=ui_latin+(cp-32)*576;
    else {
        int l=0,r=(int)(sizeof ui_ids/sizeof *ui_ids)-1;
        while(l<=r){
            int m=(l+r)/2;
            if(ui_ids[m]==cp){l=m;break;}
            if(ui_ids[m]<cp) l=m+1; else r=m-1;
        }
        if(l>r) return 0;
        mask=ui_han+l*512;
        w*=2; k=2;
    }
    x+=c->ox; y+=c->oy;
    int stride=k*(k==2?16:8);
    /* Common 1x and 2x UI glyphs reuse their downsampled coverage. The
     * cache is independent of text color, theme and destination position. */
    if(scale==1 || scale==2) {
        typedef struct { int code,scale; unsigned char alpha[1024]; } GlyphMask;
        static GlyphMask table[96];
        GlyphMask *slot=table+(((unsigned)cp*31u+(unsigned)scale*73u)%96);
        if(slot->code!=cp || slot->scale!=scale) {
            slot->code=cp;slot->scale=scale;
            for(int j=0;j<16*scale;j++) {
                int a=j*k/scale,b=(j*k+k+scale-1)/scale;
                for(int i=0;i<w;i++) {
                    int u=i*k/scale,v=(i*k+k+scale-1)/scale,sum=0;
                    for(int row=a;row<b;row++) for(int t=u;t<v;t++) {
                        int n=row*stride+t;
                        sum+=(mask[n/2]>>(n%2?0:4))&15;
                    }
                    slot->alpha[j*w+i]=(unsigned char)(sum*17/((b-a)*(v-u)));
                }
            }
        }
        int left=x<c->cx0?c->cx0-x:0;
        int right=x+w>c->cx1?c->cx1-x:w;
        if(left>=right) return 1;
        for(int j=0;j<16*scale;j++) {
            if(y+j<c->cy0 || y+j>=c->cy1) continue;
            unsigned *dst=c->px+(size_t)(y+j)*c->w+(x+left);
            pix_glyph(dst,slot->alpha+j*w+left,(size_t)(right-left),color);
        }
        return 1;
    }
    for(int j=0;j<16*scale;j++){
        if(y+j<c->cy0 || y+j>=c->cy1) continue;
        int a=j*k/scale,b=(j*k+k+scale-1)/scale;
        for(int i=0;i<w;i++){
            if(x+i<c->cx0 || x+i>=c->cx1) continue;
            int u=i*k/scale,v=(i*k+k+scale-1)/scale,sum=0;
            for(int row=a;row<b;row++) for(int t=u;t<v;t++){
                int n=row*stride+t;
                sum+=(mask[n/2]>>(n%2?0:4))&15;
            }
            if(sum){
                unsigned *p=c->px+(size_t)(y+j)*c->w+x+i;
                *p=blend(*p,color,sum*17/((b-a)*(v-u)));
            }
        }
    }
    return 1;
}

static void glyph(Canvas *c, int x, int y, unsigned char ch, unsigned int col, int scale)
{
    if(smooth_text(c,x,y,ch,col,scale)) return;
    smooth_text(c,x,y,'?',col,scale);
}

void text(Canvas *c, int x, int y, const char *s, unsigned int col, int scale)
{
    if (scale < 1) scale = 1;
    s = tr(s);
    font_load();
    int cx = x;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int cp = utf8_decode(&p);
        if (cp < 0x80) {
            glyph(c, cx, y, (unsigned char)cp, col, scale);
            cx += 8 * scale;
        } else {
            const unsigned char *g = font_lookup((unsigned int)cp);
            if (g) {
                if(!smooth_text(c,cx,y,cp,col,scale)) glyph16(c, cx, y, g, col, scale);
                cx += 16 * scale;
            } else {
                glyph(c, cx, y, '?', col, scale);
                cx += 8 * scale;
            }
        }
    }
}

void text_center(Canvas *c, int cx, int y, const char *s, unsigned int col, int scale)
{
    text(c, cx - text_w(s, scale) / 2, y, s, col, scale);
}

void text_right(Canvas *c, int rx, int y, const char *s, unsigned int col, int scale)
{
    text(c, rx - text_w(s, scale), y, s, col, scale);
}

void textf(Canvas *c, int x, int y, unsigned int col, int scale, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    text(c, x, y, buf, col, scale);
}

void text_ellipsis(Canvas *c, int x, int y, int maxw, const char *s, unsigned int col, int scale)
{
    s = tr(s);
    int fit = maxw / (8 * scale);
    if (fit <= 0) return;
    int len = (int)strlen(s);
    if (len <= fit) { text(c, x, y, s, col, scale); return; }
    char *tmp = malloc((size_t)fit + 1);
    memcpy(tmp, s, (size_t)(fit - 2));
    tmp[fit - 2] = '.'; tmp[fit - 1] = '.'; tmp[fit] = 0;
    text(c, x, y, tmp, col, scale);
    free(tmp);
}

/* ---------------------------------------------------------------- */
/* widgets                                                           */
/* ---------------------------------------------------------------- */
void ui_button(Canvas *c, const Button *b)
{
    unsigned int bg = b->primary ? (b->hot ? theme.accent2 : theme.accent) : theme.panel2;
    if (!b->enabled) bg = theme.panel2;
    if (b->pressed) bg = b->primary ? theme.accent : theme.border;
    rect_round(c, b->x, b->y, b->w, b->h, 8, bg);
    if (!b->primary && b->hot) rect_round(c,b->x,b->y,b->w,b->h,8,blend(bg,theme.accent,70));
    unsigned int fg = b->primary ? C_BLACK : (b->enabled ? theme.text : theme.text_dim);
    if (!b->enabled) fg = theme.text_dim;
    text_center(c, b->x + b->w / 2, b->y + (b->h - 16) / 2, b->label, fg, 1);
}

int ui_button_hit(const Button *b, int x, int y)
{
    return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h;
}

void ui_card(Canvas *c, int x, int y, int w, int h)
{
    wm_glass(c,x,y,w,h,16,theme.panel,201,GLASS_CARD);
}

void ui_title(Canvas *c, int x, int y, const char *s)
{
    text(c, x, y, s, theme.accent, 2);
}

void ui_separator(Canvas *c, int x, int y, int w) { hline(c, x, y, w, theme.border); }

void ui_scrollbar(Canvas *c, int x, int y, int h, int total, int visible, int top)
{
    if (total <= 0 || h <= 0) return;
    rect_round(c, x, y, 6, h, 3, theme.panel2);
    if (visible >= total) return;
    int th = h * visible / total;
    if (th < 20) th = 20;
    int tmax = total - visible;
    int pos = tmax > 0 ? (h - th) * top / tmax : 0;
    if (pos < 0) pos = 0;
    if (pos > h - th) pos = h - th;
    rect_round(c, x, y + pos, 6, th, 3, theme.accent);
}

void ui_row(Canvas *c, int x, int y, int w, int h, const char *label, const char *value,
            int selected, int hover)
{
    if (selected) rect_round(c, x, y, w, h, 6, theme.accent);
    else if (hover) rect_round(c, x, y, w, h, 6, theme.panel2);
    unsigned int fg = selected ? C_BLACK : theme.text;
    unsigned int fg2 = selected ? RGB(20, 40, 45) : theme.text_dim;
    if (label) text(c, x + 12, y + (h - 16) / 2, label, fg, 1);
    if (value) text_right(c, x + w - 12, y + (h - 16) / 2, value, fg2, 1);
}

void ui_badge(Canvas *c, int x, int y, const char *s, unsigned int col)
{
    int w = text_w(s, 1) + 14;
    rect_round(c, x, y, w, 20, 10, col);
    text_center(c, x + w / 2, y + 2, s, C_BLACK, 1);
}

void ui_progress(Canvas *c, int x, int y, int w, int h, int percent)
{
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    rect_round(c, x, y, w, h, h / 2, theme.panel2);
    int fw = w * percent / 100;
    if (fw > 0) rect_round(c, x, y, fw, h, h / 2, theme.accent);
}

/* ---------------------------------------------------------------- */
/* keyboard helpers                                                  */
/* ---------------------------------------------------------------- */
int key_is_printable(int key) { return key >= 32 && key < 127; }

const char *key_name(int key)
{
    switch (key) {
    case K_UP: return "UP";
    case K_DOWN: return "DOWN";
    case K_LEFT: return "LEFT";
    case K_RIGHT: return "RIGHT";
    case K_ENTER: return "ENTER";
    case K_ESC: return "ESC";
    case K_TAB: return "TAB";
    case K_BACKSPACE: return "BACKSPACE";
    case K_DELETE: return "DELETE";
    case K_HOME: return "HOME";
    case K_END: return "END";
    case K_PGUP: return "PGUP";
    case K_PGDN: return "PGDN";
    default: return "?";
    }
}

/* ---------------------------------------------------------------- */
/* system helpers                                                    */
/* ---------------------------------------------------------------- */
static char g_hostname[64] = "hmh-os";
static int g_hostname_loaded;

const char *sys_hostname(void)
{
    if (!g_hostname_loaded) {
        g_hostname_loaded = 1;
        FILE *f = fopen("/etc/hostname", "r");
        if (f) {
            if (fgets(g_hostname, sizeof g_hostname, f)) {
                char *nl = strpbrk(g_hostname, "\r\n");
                if (nl) *nl = 0;
            }
            fclose(f);
        }
        if (!g_hostname[0]) strcpy(g_hostname, "hmh-os");
    }
    return g_hostname;
}

int sys_uptime_seconds(void)
{
#ifdef HMH_HOST
    static time_t start = 0;
    if (!start) start = time(NULL);
    return (int)(time(NULL) - start);
#else
    FILE *f = fopen("/proc/uptime", "r");
    if (!f) return 0;
    double up = 0;
    if (fscanf(f, "%lf", &up) != 1) up = 0;
    fclose(f);
    return (int)up;
#endif
}

void sys_now(int *year, int *mon, int *day, int *hour, int *min, int *sec, int *wday)
{
    time_t t = time(NULL);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    if (year) *year = tmv.tm_year + 1900;
    if (mon) *mon = tmv.tm_mon + 1;
    if (day) *day = tmv.tm_mday;
    if (hour) *hour = tmv.tm_hour;
    if (min) *min = tmv.tm_min;
    if (sec) *sec = tmv.tm_sec;
    if (wday) *wday = tmv.tm_wday;
}

/* ---------------------------------------------------------------- */
/* window manager                                                    */
/* ---------------------------------------------------------------- */
#define TASKBAR_H (g_screen.h>=640 ? 88 : 62)
#define TITLEBAR_H 30

static void disp_load(void);     /* defined with the display settings below */

static Canvas g_screen;
static App *g_active;
static int  g_win_x, g_win_y, g_win_w, g_win_h;

static int  g_quit;
static int  g_dirty = 1;
static int  g_fullscreen;
static int  g_input_kbd = 1, g_input_mouse = 1, g_mouse_keys;
static int  g_cursor_seen;
static unsigned g_now;
static time_t shown_minute;
static int panel_w,panel_h;

/* taskbar buttons */
static Button g_tb[MAX_APPS];
static int    g_ntb;

/* taskbar geometry: power button on the left, then one icon per app */
#define TB_POWER_W 44
#define TB_APP_W   (g_screen.w>=760 && g_screen.h>=640 ? 58 : g_screen.w>=480 ? 42 : 28)
#define TB_BTN_H   (g_screen.h>=640 ? 56 : 40)

static unsigned int *g_backbuf;

static int g_power_menu;
static int background_tick;
static void layout_taskbar(void);
static int dock_extra_width(void);
#include "gui_desktop.inc"

static int client_x(void) { return g_fullscreen ? g_win_x : g_win_x + 1; }
static int client_y(void) { return g_fullscreen ? g_win_y : g_win_y + TITLEBAR_H; }
int wm_screen_width(void) { return g_screen.w; }
int wm_screen_height(void) { return g_screen.h; }
int wm_client_width(void) { return g_fullscreen ? g_win_w : g_win_w - 2; }
int wm_client_height(void) { return g_fullscreen ? g_win_h : g_win_h - TITLEBAR_H - 1; }

static int next_frame;
unsigned wm_frame_ms(void) { return g_now; }
void wm_next_frame(void) { next_frame=1; }
void wm_invalidate(void) { g_dirty = 1; }

static char g_launch_arg[2048];
static void open_requested(const char *app_id);

const char *wm_launch_arg(void) { return background_tick?"":g_launch_arg; }

void wm_open_arg(const char *app_id, const char *arg)
{
    snprintf(g_launch_arg, sizeof g_launch_arg, "%s", arg ? arg : "");
    App *a = app_find(app_id);
    if (a && a == g_active) {          /* already open: re-initialise with the new hint */
        if (a->init) a->init(a);
        a->dirty = 1;
        g_dirty = 1;
        return;
    }
    open_requested(app_id);
}

void wm_set_title(const char *t)
{
    if (g_active && t) g_active->title = t;
    g_dirty = 1;
}

#ifdef HMH_WAVE
extern int wave_busy(void);
#else
#define wave_busy() 0
#endif
#include "windows.inc"

void wm_close_window(void)
{
    if(!g_active || !nwindows) return;
    int last=foreground()==0 || (nwindows>1 && windows[nwindows-2].minimized);
    if(last && !g_fullscreen) motion_window(0);
    if(g_active->close) g_active->close(g_active);
    g_active=NULL;
    nwindows--;
    if(!last || g_fullscreen) change_front();
    else {
        g_fullscreen=dragging=title_press=pending_media=0;
        dock_rows=0;
        dock_retract();
        if(!zoom) layout_window();
        g_dirty=1;
    }
}
void wm_open(const char *app_id)
{
    g_launch_arg[0]=0;
    open_requested(app_id);
}
static void open_requested(const char *app_id)
{
    App *a=app_find(app_id);
    if(!a || a==g_active) return;
    int i=window_index(a);
    if(i>=0) {
        focus_window(i);
        if(!g_launch_arg[0]) return;
        if(a->close) a->close(a);
    } else {
        if(nwindows>=MAX_APPS) return;
        Window *p=&windows[nwindows];
        *p=(Window){.app=a};
        window_geometry(p,nwindows);
        nwindows++;
        {
            change_front();
            g_active=NULL;
            g_desk_hover=-1;
            motion_window(1);
            g_active=a;
        }
    }
    a->dirty=g_dirty=1;
    if(a->init) a->init(a);
}

static void layout_window(void)
{
    if (g_fullscreen) {
        g_win_x = 0;
        g_win_y = 0;
        g_win_w = g_screen.w;
        g_win_h = g_screen.h;
        return;
    }
    g_win_x = g_screen.w<376?4:28;
    g_win_y = g_screen.h<TASKBAR_H+284?4:22;
    g_win_w = g_screen.w - 56;
    g_win_h = g_screen.h - TASKBAR_H - 44;
    if (g_win_w < 320) g_win_w = g_screen.w - 8;
    if (g_win_h < 240) g_win_h = g_screen.h - TASKBAR_H - 8;
}

void wm_set_fullscreen(int on)
{
    int i=window_index(g_active);
    if(i<0 || g_fullscreen==!!on) return;
    windows[i].fullscreen=!!on;
    if(background_tick) {bind_window(i);return;}
    motion_reset();
    bind_window(i);
    layout_taskbar();
    dragging=title_press=0;
    g_dirty = 1;
}

int wm_fullscreen(void) { return g_fullscreen; }

/* Cached aurora wallpaper. Each layer has a soft optical rim. */


static void wallpaper_build(int w, int h)
{
    if (g_wall && g_wall_w == w && g_wall_h == h) return;
    free(g_wall);
    free(g_wall_blur);
    g_wall_blur = NULL;
    g_wall = malloc((size_t)(w/2+1)*(h/2+1)*sizeof(unsigned));
    g_wall_w = w;
    g_wall_h = h;
    if (!g_wall) return;

    for (int x=0;x<=w;x+=2) {
        float u=(x+.5f)/w;
        float wave=.84f-.55f*u+.19f*sinf(5.5f*u-1.3f);
        float fold=1.04f-.32f*u+.14f*sinf(6.4f*u+.35f);
        float arc=.24f+.28f*sinf(4.2f*u-2.2f);
        for(int y=0;y<=h;y+=2) {
            float v=(y+.5f)/h;
            unsigned col=mix_rgb(0x19337b,0x757de9,u+.23f-v*.9f);
            col=mix_rgb(col,0xff98ae,1.22f*bell((u-.88f)*3)*bell((v+.02f)*4));
            col=mix_rgb(col,0x1ccfee,.78f*bell((u-.10f)*5)*bell(v*3));
            float d=v-arc;
            col=mix_rgb(col,0x58ccff,.50f*bell(d*5)*(1-u));
            col=mix_rgb(col,0xe9fcff,.55f*bell(d*170)*(1-u));
            col=mix_rgb(col,0x233785,.63f*unit(d*18)*bell(d*4));
            d=v-wave;
            col=mix_rgb(col,0xad9bff,.83f*bell(d*6));
            col=mix_rgb(col,0xffdbf4,.95f*bell(d*85));
            if(d>=0) {
                col=mix_rgb(col,0x3324aa,unit(d*15)*bell(d*2));
                col=mix_rgb(col,0x171951,unit(d*4));
            }
            d=v-fold;
            col=mix_rgb(col,0x078bfc,.88f*bell((d+.045f)*9));
            col=mix_rgb(col,0x69fcff,.92f*bell(d*23));
            col=mix_rgb(col,0xe2ffff,.8f*bell(d*210));
            if(d>=0) col=mix_rgb(col,0x0b2c82,unit(d*11));
            float edge=v-.93f+.17f*sinf(5*u+1.f);
            col=mix_rgb(col,0x08bedc,unit(edge*9)*bell((u-.15f)*4));
            col=mix_rgb(col,0xbdfaff,.54f*bell(edge*145)*(1-u));
            g_wall[(size_t)(y/2)*(w/2+1)+x/2]=col;
        }
    }
    /* Glass only needs the low frequencies of the wallpaper. */
    int bw=(w+3)/4,bh=(h+3)/4;
    g_wall_blur=malloc((size_t)bw*bh*4);
    if(g_wall_blur){
        for(int y=0;y<bh;y++) for(int x=0;x<bw;x++)
            g_wall_blur[y*bw+x]=wall_color(x*4,y*4);
        box_blur_h(g_wall_blur,bw,bh,2);
        box_blur_v(g_wall_blur,bw,bh,2);
    }

}

/* Normalized coordinates keep thumbnails independent of the output scale. */
unsigned wm_wall_sample(int u,int v,int soft)
{
    if(!g_wall || g_wall_w<=0 || g_wall_h<=0) return theme.bg;
    int x=(u<0?0:u>1023?1023:u)*g_wall_w/1024;
    int y=(v<0?0:v>1023?1023:v)*g_wall_h/1024;
    return soft && g_wall_blur ? wall_soft(x,y) : wall_color(x,y);
}

static void draw_desktop(void)
{
    wallpaper_build(g_screen.w, g_screen.h);
    if (g_wall) {
        if ((gui_web_active() || (g_active && !strcmp(g_active->id,"settings"))) && !zoom && !dragging) {
            /* Web always repaints its opaque viewport. Only restore the margins. */
            int w=g_screen.w;
            for(int y=0;y<g_screen.h;y++) {
                unsigned *p=g_screen.px+(size_t)y*w;
                if(y<client_y() || y>=client_y()+wm_client_height()) wall_row(p,y,0,w);
                else {
                    int edge=client_x()+wm_client_width();
                    wall_row(p,y,0,client_x());
                    wall_row(p,y,edge,w);
                }
            }
        } else for(int y=0;y<g_screen.h;y++) wall_row(g_screen.px+(size_t)y*g_screen.w,y,0,g_screen.w);
    } else {
        gradient_v(&g_screen, 0, 0, g_screen.w, g_screen.h, theme.bg, theme.bg2);
    }

    draw_desktop_icons();
}

#ifdef HMH_WAVE
extern int wave_hide_pointer(void);
extern int wave_full_video(void);
extern int wave_cursor_only(int x,int y);
extern int wave_paint_damage(Canvas *canvas,GuiDamage *bounds);
#else
#define wave_hide_pointer() 0
#define wave_full_video() 0
#define wave_cursor_only(x,y) 1
#define wave_paint_damage(canvas,bounds) 0
#endif
int gui_web_active(void)
{
    return g_active && (!strcmp(g_active->id,"web") || !strcmp(g_active->id,"chromium") ||
                        !strcmp(g_active->id,"wave"));
}
int gui_fast_tick(void)
{
    return g_active && (!strcmp(g_active->id,"web") || !strcmp(g_active->id,"chromium") ||
                        (!strcmp(g_active->id,"wave") && wave_busy()));
}

#include "taskbar.inc"

static int  g_power_sel;           /* hovered menu entry           */
static Button g_pm[3];             /* shutdown / reboot / cancel   */


static void do_power(int reboot)
{
#ifdef HMH_HOST
    (void)reboot;
    g_power_menu = 0;
#else
    g_power_menu = 0;
    system(reboot ? "sync; reboot &" : "sync; poweroff &");
#endif
}

static void draw_power_menu(void)
{
    if (!g_power_menu && menu_lift.x<.005f) return;
    float t=unit(menu_lift.x);
    int x=16,y=g_screen.h-TASKBAR_H-228+roundf((1-t)*18);
    if(g_screen.w<292 || y<4) return;
    static unsigned under[232][276];
    if(t<1) for(int j=0;j<232;j++)
        memcpy(under[j],g_screen.px+(size_t)(y-4+j)*g_screen.w+x-4,sizeof under[j]);
    lens(x,y,268,220,30,1);
    shell_text(x+134,y+32,tr("Power"),20,0);
    const char *titles[]={"Shut down","Reboot","Cancel"};
    for(int k=0;k<3;k++){
        int w=k==2?236:114,h=k==2?40:100;
        int left=x+16+(k==1?122:0),top=y+(k==2?164:48);
        int cx=left+w/2,cy=top+34;
        g_pm[k]=(Button){.x=left,.y=top,.w=w,.h=h,.enabled=1};
        unsigned accent=k==0?0xff737e:k==1?0x62dcff:0xffffff;
        int hot=g_power_sel==k;
        for(int j=0;j<h;j++) for(int i=0;i<w;i++){
            unsigned *p=g_screen.px+(size_t)(top+j)*g_screen.w+left+i;
            float d=box_dist(i+.5f-w*.5f,j+.5f-h*.5f,w*.5f,h*.5f,19);
            *p=mix_rgb(*p,hot?accent:C_WHITE,unit(.5f-d)*((hot?.25f:.085f)+.09f*unit(1+d)));
            if(k==2) continue;
            float a=i+left-cx,b=j+top-cy,r=sqrtf(a*a+b*b);
            *p=mix_rgb(*p,accent,unit(23-r)*.92f);
            float l=fabsf(r-10);
            if(!k){
                if(b<0 && fabsf(a)<5) l=40;
                l=fminf(l,stroke(a,b,0,-12,0,-1));
            }else{
                if(b<0 && a>0 && a<9) l=40;
                l=fminf(l,fminf(stroke(a,b,0,-10,-5,-14),stroke(a,b,0,-10,-4,-5)));
            }
            *p=mix_rgb(*p,0x11203a,unit(1.8f-l));
        }
        shell_text(cx,top+(k==2?26:83),tr(titles[k]),17,0);
    }
    if(t<1) for(int j=0;j<232;j++){
        unsigned *row=g_screen.px+(size_t)(y-4+j)*g_screen.w+x-4;
        for(int i=0;i<276;i++) row[i]=mix_rgb(under[j][i],row[i],t);
    }
}

static void draw_taskbar(void)
{
    if (!wm_dock_visible()) return;
    int y = dock_top();
    int dy=y+(TASKBAR_H-TB_BTN_H)/2;
    int left=dock_start()-10;
    float wave=unit(dock_wave.x);
    GlassFlow crest={dock_x.x*g_screen.w-left,TB_APP_W*1.5f,wave,
                     wave*(TB_BTN_H*.28f)};
    lens_flow(left,dy-5,g_screen.w-left*2,TB_BTN_H+10,TB_BTN_H*.46f,0,crest);
    int hot=g_mouse_x>=12 && g_mouse_x<12+TB_POWER_W && g_mouse_y>=dy && g_mouse_y<dy+TB_BTN_H;
    int cy=y+TASKBAR_H/2;
    lens(14,cy-20,40,40,20,hot || g_power_menu);
    if(g_fullscreen) {
        if(hot && dock_slide.x>.94f) {
            const char *label=lang()==LANG_ZH?"退出全屏":"Exit fullscreen";
            int tw=text_w(label,1)+20;
            glass_panel(&g_screen,12,dy-38,tw,24,8,164,5);
            text(&g_screen,22,dy-34,label,C_WHITE,1);
        }
        /* Windowed mode is always reachable with the pointer. */
        for(int j=-1;j<=1;j+=2) for(int i=-1;i<=1;i+=2) {
            int x=34+i*4,yy=cy+j*4;
            line(&g_screen,x,yy,x+i*6,yy,C_WHITE);
            line(&g_screen,x,yy,x,yy+j*6,C_WHITE);
            line(&g_screen,x,yy,x+i*6,yy+j*6,C_WHITE);
        }
    } else for(int j=-11;j<=11;j++) for(int i=-11;i<=11;i++) {
        if((unsigned)(cy+j)>=(unsigned)g_screen.h) continue;
        float r=sqrtf(i*i+j*j);
        float coverage=(j<0 && abs(i)<5)?0:unit(1.65f-fabsf(r-8.5f));
        if(abs(i)<=1 && j>=-11 && j<=0) coverage=1;
        unsigned *p=g_screen.px+(size_t)(cy+j)*g_screen.w+34+i;
        *p=mix_rgb(*p,C_WHITE,coverage);
    }

    /* app buttons: icon only, the title shows in a tooltip while hovering */
    layout_taskbar();
    for (int i = 0; i < g_ntb; i++) {
        Button b = g_tb[i];
        int active = g_active && g_active == g_apps[i];
        int hot = (g_mouse_x >= b.x && g_mouse_x < b.x + b.w &&
                   g_mouse_y >= b.y && g_mouse_y < b.y + b.h);
        int id=0;
        while(id<N_DESK && strcmp(g_desk_items[id].app_id,g_apps[i]->id)) id++;
        float lift=dock_lift[i].x;
        int size=(b.w<b.h?b.w:b.h)-10+roundf(12*lift);
        if(id<N_DESK) tile(id,b.x+(b.w-size)/2,b.y+(b.h-size)/2-roundf(10*lift),size,2);
        int index=window_index(g_apps[i]);
        if(index>=0) {
            int mini=windows[index].minimized;
            int len=active?14:mini?9:5;
            rect_round(&g_screen,b.x+(b.w-len)/2,b.y+b.h,len,3,1,active?C_WHITE:mini?0xffcd76:0x94edff);
        }
        /* tooltip with the window title */
        if (hot && lift>.88f) {
            int tw = text_w(g_apps[i]->title, 1) + 16;
            int tx = b.x + b.w / 2 - tw / 2;
            if (tx < 4) tx = 4;
            if (tx + tw > g_screen.w - 4) tx = g_screen.w - 4 - tw;
            glass_panel(&g_screen, tx, b.y - 38, tw, 22, 6, 160, 5);
            text(&g_screen, tx + 8, b.y - 33, g_apps[i]->title, theme.text, 1);
        }
    }

    draw_tasks();
    if(g_screen.w>=640) {
        char buf[32];
        int hh,mm,ss,yy,mo,dd,wd;
        sys_now(&yy,&mo,&dd,&hh,&mm,&ss,&wd);
        if(g_active || g_screen.w<760) snprintf(buf,sizeof buf,"%02d:%02d",hh,mm);
        else snprintf(buf,sizeof buf,"HMH OS");
        shell_text(g_screen.w-66,cy+6,buf,17,0);
    }
}

static void draw_client(int web,int prefs)
{
    /* Draw directly, tinting the client surface before painting text. */
    int cx = client_x(), cy = client_y();
    int cw = wm_client_width(), ch = wm_client_height();
    if (cw > 0 && ch > 0) {
        Canvas app_canvas;
        canvas_init(&app_canvas, g_screen.px, g_screen.w, g_screen.h);
        app_canvas.ox = cx;
        app_canvas.oy = cy;
        canvas_clip(&app_canvas, cx, cy, cw, ch);
        /* apps expect an opaque surface; paint a slightly translucent one so
         * the glass below keeps showing through after the blend */
        if (!web) rect_alpha(&app_canvas, 0, 0, cw, ch, theme.panel,228);
        if (g_active->draw) g_active->draw(g_active, &app_canvas);
        if(prefs && g_wall && g_wall_w==g_screen.w && g_wall_h==g_screen.h) {
            for(int j=0;j<16;j++) for(int i=0;i<16;i++) {
                int dd=(16-i)*(16-i)+(16-j)*(16-j);
                if(dd<=225) continue;
                int sy=cy+ch-1-j;
                for(int q=0;q<2;q++) {
                    int sx=q?cx+cw-1-i:cx+i;
                    if((unsigned)sy>=(unsigned)g_screen.h || (unsigned)sx>=(unsigned)g_screen.w) continue;
                    unsigned *p=g_screen.px+(size_t)sy*g_screen.w+sx;
                    *p=blend(*p,wall_color(sx,sy),dd>=256?255:(dd-225)*8);
                }
            }
        }
        if(web) return;
        glass_sheen(&g_screen, cx, cy, cw, ch, 20);
    }
}

static void draw_window(void)
{
    if (!g_active) return;

    if (g_fullscreen) {
        /* borderless: the app owns the whole screen */
        Canvas fs_canvas;
        canvas_init(&fs_canvas, g_screen.px, g_screen.w, g_screen.h);
        if (g_active && g_active->draw) g_active->draw(g_active, &fs_canvas);
        return;
    }

    /* The window occludes the wallpaper. Cache the blur, and only shade
       the visible perimeter for high throughput web content. */
    int prefs=!strcmp(g_active->id,"settings") || !strcmp(g_active->id,"downloads") || !strcmp(g_active->id,"apps");
    int web=gui_web_active() || prefs;
    if(web) {
        lens(g_win_x-2,g_win_y-2,g_win_w+4,TITLEBAR_H+8,15,1);
    } else {
        lens(g_win_x-3,g_win_y-3,g_win_w+6,g_win_h+6,17,1);
        window_corners(&g_screen,g_win_x,g_win_y,g_win_w,g_win_h,0);
    }

    /* title bar: a lighter sheet of glass with a hairline under it */
    rect_alpha(&g_screen, g_win_x + 1, g_win_y + 1, g_win_w - 2, TITLEBAR_H - 1, C_WHITE, 8);

    hline(&g_screen, g_win_x + 1, g_win_y + TITLEBAR_H - 1, g_win_w - 2, theme.border);

    /* icon dot */
    rect_round(&g_screen, g_win_x + 12, g_win_y + 11, 8, 8, 4, g_active->icon);

    text(&g_screen, g_win_x + 30, g_win_y + 7, prefs?"HMH OS":g_active->title, C_WHITE, 1);

    /* Minimize, enter fullscreen and close. */
    int bx = g_win_x + g_win_w - 26, by = g_win_y + 8;
    int hot = g_mouse_x >= bx - 4 && g_mouse_x < bx + 16 && g_mouse_y >= by - 4 && g_mouse_y < by + 18;
    disc(&g_screen,bx-45,by+7,9,0xe09926);
    rect_round(&g_screen,bx-50,by+6,11,2,1,C_WHITE);
    disc(&g_screen,bx-19,by+7,9,0x219e88);
    frame(&g_screen,bx-23,by+3,9,9,C_WHITE);
    disc(&g_screen,bx+7,by+7,9,hot?theme.danger:0xd55168);
    line(&g_screen,bx+4,by+4,bx+10,by+10,C_WHITE);
    line(&g_screen,bx+10,by+4,bx+4,by+10,C_WHITE);

    draw_client(web,prefs);
    if(web) return;
    window_corners(&g_screen,g_win_x,g_win_y,g_win_w,g_win_h,1);
}

void gui_resize(Canvas *screen)
{
    motion_reset();
    g_screen = *screen;
    canvas_clip_reset(&g_screen);
    for(int i=0;i<nwindows;i++) window_geometry(&windows[i],i);
    bind_front();
    dragging=title_press=0;
    layout_taskbar();
    g_dirty = 1;
}

void gui_init(Canvas *screen)
{
    theme_dark();
    theme_accent(RGB(0, 190, 220));
    lang_load();
    panel_w=screen->w;
    panel_h=screen->h;
    disp_load();
    g_active = NULL;
    g_quit = nwindows = g_fullscreen = g_mouse_down = g_power_menu = 0;
    apps_register_all();
    gui_resize(screen);
    g_active = NULL;          /* boot into the desktop, icons visible */
}

void gui_intro(void) { intro_pending=g_dirty=1; }

int gui_should_quit(void) { return g_quit; }

/* A direct video frame belongs to the display back buffer. The cursor
 * patch is reusable only when the compositor owns the underlying pixels. */
static int cursor_patch_ok(void)
{
    return !g_fullscreen || !g_active || strcmp(g_active->id,"wave") ||
           !wave_full_video() || dock_open || wm_dock_visible();
}
static unsigned drag_serial, title_mark;
static int lift_clean,lift_x,lift_y;
static int title_x,title_y;
static App *title_owner;
void gui_event(const Event *e)
{
    g_now = e->now_ms;
    if(e->type==EV_MOUSE_DOWN || e->type==EV_KEY) intro_pending=intro_running=0;
    if(e->type==EV_KEY || e->type==EV_WHEEL) zoom=capture_window=0;
    if(zoom && e->type==EV_MOUSE_DOWN && e->y<g_screen.h-TASKBAR_H) {
        /* Finish before dispatching a click to native window coordinates. */
        zoom=capture_window=0;
        g_dirty=1;
    }
    if(e->type==EV_MOUSE_UP && dock_press) {
        dock_press=g_mouse_down=0;
        edge_motion(e->y);
        g_dirty=1;return;
    }
    if(e->type==EV_MOUSE_UP && title_press) {
        place_drag(e->x,e->y);
        dragging=title_press=g_mouse_down=0;
        g_dirty=1;
        return;
    }
    switch (e->type) {
    case EV_MOUSE_MOVE: {
        int last_hover=g_desk_hover;
        int ox=g_mouse_x,oy=g_mouse_y;
        int bx=g_win_x+g_win_w-26,by=g_win_y+8;
        int old_close=ox>=bx-4 && ox<bx+16 && oy>=by-4 && oy<by+18;
        int new_close=e->x>=bx-4 && e->x<bx+16 && e->y>=by-4 && e->y<by+18;
        int from_client=g_mouse_y>=client_y() && g_mouse_y<client_y()+wm_client_height();
        int above_dock=g_mouse_y<g_screen.h-TASKBAR_H-8 &&
                       e->y<g_screen.h-TASKBAR_H-8;
        g_mouse_x = e->x;
        g_mouse_y = e->y;
        g_cursor_seen = 1;
        if(dragging) {place_drag(e->x,e->y);return;}
        edge_motion(e->y);
        if(g_fullscreen && dock_target(e->y) && !g_mouse_down) {
            pending_pointer=dock_pending=1;
            if(!dock_rows || !saved_h) g_dirty=1;
            return;
        }
        if (g_power_menu) {
            g_power_sel = -1;
            for (int i = 0; i < 3; i++)
                if (ui_button_hit(&g_pm[i], e->x, e->y)) g_power_sel = i;
            g_dirty = 1;
            return;
        }
        int idx=-1;
        g_desk_hover=(!g_fullscreen && window_at(e->x,e->y)<0 &&
                      desk_hit(e->x,e->y,&idx))?idx:-1;
        if(last_hover!=g_desk_hover) {
            if(last_hover>=0) desk_pending|=1u<<last_hover;
            if(g_desk_hover>=0) desk_pending|=1u<<g_desk_hover;
        }
        int simple=cursor_patch_ok() && saved_h &&
                   !g_mouse_down && !zoom && !capture_window && !intro_running &&
                   !intro_pending && (g_fullscreen || !g_active || old_close==new_close);
        if(g_active && g_active->event) {
            Event ce=*e;
            ce.x-=client_x(); ce.y-=client_y();
            if(!strcmp(g_active->id,"wave")) {
                if(!wave_cursor_only(ce.x,ce.y) && (g_fullscreen || above_dock) && from_client) simple=0;
            } else if(!strcmp(g_active->id,"reader")) {
                if(ce.y<90 || oy<client_y()+90 || ce.x>wm_client_width()-32 ||
                   ox>client_x()+wm_client_width()-32) simple=0;
            }
            g_active->event(g_active,&ce);
            if(g_active->dirty) simple=0;
        }
        if(simple && !g_dirty && !pending_media) {
            pending_pointer=1;
            if(!above_dock && wm_dock_visible()) dock_pending=1;
            return;
        }
        g_dirty = 1;
        break;

    }
    case EV_MOUSE_DOWN:
        /* Additional buttons go only to Linux clients and Wave links. Keep desktop controls,
         * the dock and other apps on their original left-button path. */
        if(e->button>=2) {
            if(g_fullscreen && dock_target(e->y)) return;
            if(!g_power_menu && g_active && (software_interactive() ||
               (e->button==2 && !strcmp(g_active->id,"wave"))) &&
               g_active->event && e->x>=client_x() && e->x<client_x()+wm_client_width() &&
               e->y>=client_y() && e->y<client_y()+wm_client_height()) {
                Event ce=*e;
                ce.x-=client_x();ce.y-=client_y();
                g_active->event(g_active,&ce);
                g_dirty=1;
            }
            return;
        }
        g_mouse_x = e->x;
        g_mouse_y = e->y;
        g_mouse_down = 1;

        /* the shutdown menu is modal */
        if (g_power_menu) {
            for (int i = 0; i < 3; i++) {
                if (ui_button_hit(&g_pm[i], e->x, e->y)) {
                    g_power_menu = 0;
                    g_power_sel = -1;
                    g_dirty = 1;
                    if (i == 0) do_power(0);
                    else if (i == 1) do_power(1);
                    return;
                }
            }
            /* click outside the menu closes it */
            g_power_menu = 0;
            g_power_sel = -1;
            g_dirty = 1;
            return;
        }

        /* power button */
        {
            int py = g_screen.h - TASKBAR_H;
            int bx = 12, by = py + (TASKBAR_H - TB_BTN_H) / 2;
            if (!g_fullscreen && e->x >= bx && e->x < bx + TB_POWER_W &&
                e->y >= by && e->y < by + TB_BTN_H) {
                g_power_menu = 1;
                g_power_sel = -1;
                g_dirty = 1;
                return;
            }
        }

        if (!g_active) {
            int idx = -1;
            if (desk_hit(e->x, e->y, &idx)) {
                int dbl = (idx == g_desk_last_idx && (e->now_ms - g_desk_last_click) < 600);
                g_desk_sel = idx;
                g_desk_last_idx = idx;
                g_desk_last_click = e->now_ms;
                g_dirty = 1;
                if (dbl) {
                    g_desk_sel = -1;
                    g_desk_last_idx = -1;
                    desk_open(idx);
                }
                return;
            }
            g_desk_sel = -1;
            g_dirty = 1;
        }
        if(taskbar_click(e->x,e->y)) {
            dock_press=1;g_dirty=1;
            return;
        }
        if(!g_fullscreen && g_active && e->y<g_screen.h-TASKBAR_H) {
            int i=window_at(e->x,e->y);
            if(i<0) {
                int icon;
                if(desk_hit(e->x,e->y,&icon)) {
                    if(g_desk_last_idx==icon && e->now_ms-g_desk_last_click<600) {
                        g_desk_last_idx=-1;
                        desk_open(icon);
                    } else {g_desk_last_idx=icon;g_desk_last_click=e->now_ms;}
                }
                title_press=1;
                return;
            }
            if(i<nwindows-1) focus_window(i);
            if(e->y<client_y()) {
                title_press=1;
                int right=g_win_x+g_win_w-e->x;
                if(right>=8 && right<=30) wm_close_window();
                else if(right>=34 && right<=56) wm_set_fullscreen(1);
                else if(right>=60 && right<=82) wm_minimize();
                else {
                    Window *p=&windows[nwindows-1];
                    if(title_owner==g_active && e->now_ms-title_mark<=380 &&
                       abs(e->x-title_x)<=5 && abs(e->y-title_y)<=5) {
                        p->large^=1;
                        title_owner=NULL;
                        bind_window(nwindows-1);
                        g_dirty=1;
                        return;
                    }
                    title_owner=g_active;title_mark=e->now_ms;title_x=e->x;title_y=e->y;
                    /* A settled foreground window already contains its finished
                     * glass and client. Keep the position at press time because
                     * the first motion event may be coalesced with this click. */
                    lift_clean=!p->large && !client_pending && !g_dirty && !g_active->dirty && !animating &&
                               !pending_media && !capture_window && !desk_pending &&
                               !dock_pending && saved_h && !g_mouse_keys &&
                               !(saved_x>=g_win_x+g_win_w-34 && saved_y<g_win_y+28);
                    lift_x=g_win_x;lift_y=g_win_y;
                    if(p->large) {
                        p->large=0;
                        p->x=bound_pos(e->x-(e->x-g_win_x)*p->w/g_win_w,g_screen.w-p->w-4);
                        p->y=bound_pos(e->y-15,g_screen.h-TASKBAR_H-p->h-4);
                        bind_window(nwindows-1);
                    }
                    grab_x=e->x-g_win_x; grab_y=e->y-g_win_y; dragging=1; drag_serial++;
                }
                /* The release still belongs to the title bar after a
                 * minimize/close changes the foreground client. */
                title_press=1;
                g_dirty=1;
                return;
            }
        }
        if (g_active) {
            /* inside client area? */
            if (e->x >= client_x() && e->x < client_x() + wm_client_width() &&
                e->y >= client_y() && e->y < client_y() + wm_client_height()) {
                Event ce = *e;
                ce.x = e->x - client_x();
                ce.y = e->y - client_y();
                if (g_active->event) g_active->event(g_active, &ce);
                g_dirty = 1;
            }
        }
        break;

    case EV_MOUSE_UP:
        if(e->button>=2 && !software_interactive()) return;
        g_mouse_down = 0;
        if (g_active) {
            Event ce = *e;
            ce.x = e->x - client_x();
            ce.y = e->y - client_y();
            if (g_active->event) g_active->event(g_active, &ce);
        }
        g_dirty = 1;
        break;

    case EV_WHEEL:
        if(g_fullscreen && dock_target(e->y)) return;
        if (g_active) {
            Event ce = *e;
            ce.x = e->x - client_x();
            ce.y = e->y - client_y();
            if (g_active->event) g_active->event(g_active, &ce);
            g_dirty = 1;
        }
        break;

    case EV_KEY:
        if (g_power_menu && (e->key == K_ESC || e->key == K_ENTER)) {
            g_power_menu = 0;
            g_power_sel = -1;
            g_dirty = 1;
            break;
        }
        if (e->key == K_F1 && (e->mods & MOD_ALT)) { g_quit = 1; break; }
        if(e->key==K_TAB && (e->mods&MOD_ALT) && nwindows && (!g_active || nwindows>1)) {
            focus_window(0);break;
        }
        if(g_active && (e->mods&MOD_ALT) && (e->key=='m' || e->key=='M' || e->key==K_F9)) {
            wm_minimize();break;
        }
        if(g_active && (e->mods&MOD_ALT) && e->key==K_F4) {wm_close_window();break;}
        if(e->key==K_ESC && g_fullscreen &&
           (strcmp(g_active->id,"wave") || !wave_full_video())) {wm_set_fullscreen(0);break;}
        if (e->key == K_F11 && g_active) { wm_set_fullscreen(!g_fullscreen); break; }
        if (g_active && g_active->event) g_active->event(g_active, e);
        g_dirty = 1;
        break;

    case EV_TICK:
        software_pump(e->now_ms);
        downloads_pump(e->now_ms);
        tick_background(e->now_ms);
        if (g_active && g_active->tick) g_active->tick(g_active, e->now_ms);
        /* Ticks advance app state. Redraw only when a visible value
         * changes, even during a continuous stream of pointer events. */
        if (g_active && g_active->dirty) g_dirty=1;
        if (!g_fullscreen && shown_minute!=time(NULL)/60) g_dirty=1;
        break;
    }
}

static unsigned g_pointer_reports;
void gui_set_input(int keyboards, int pointers)
{
    if(g_mouse_keys) g_dirty=1;
    g_input_kbd = keyboards;
    g_input_mouse = pointers;
}

void gui_mouse_keys(int enabled)
{
    g_mouse_keys=enabled;
    g_pointer_reports=0;
    g_dirty=1;
}

void gui_pointer_report(void)
{
    g_pointer_reports++;
    g_dirty=1;
}

static void draw_mouse_keys(void)
{
    if(!g_mouse_keys) return;
    char label[192];
    int small=g_screen.w<750,zh=lang()==LANG_ZH;
    const char *format=small?
        (zh?"F8  键盘 %d  指针 %d  事件 %u  方向键 / 回车 / Esc":
            "F8  Kbd %d  Ptr %d  Events %u   Arrows / Enter / Esc"):
        (zh?"F8  键盘 %d   指针 %d   鼠标事件 %u    方向键移动   Shift 微调   回车点击   Esc 退出":
            "F8  Kbd %d  Pointer %d  Events %u    Arrows move   Shift fine   Enter click   Esc exit");
    snprintf(label,sizeof label,format,g_input_kbd,g_input_mouse,g_pointer_reports);
    int w=small?500:736;
    if(w>g_screen.w-12) w=g_screen.w-12;
    int y=g_mouse_y<58?g_screen.h-48:10;
    rect_round(&g_screen,(g_screen.w-w)/2,y,w,34,14,RGB(17,41,67));
    text_center(&g_screen,g_screen.w/2,y+8,label,RGB(236,246,255),1);
}

int sys_input_ready(void) { return g_input_kbd ? 1 : 0; }

static const char *g_cursor_shape[] = {
    "K           ",
    "KK          ",
    "KWK         ",
    "KWWK        ",
    "KWWWK       ",
    "KWWWWK      ",
    "KWWWWWK     ",
    "KWWWWWWK    ",
    "KWWWWWWWK   ",
    "KWWWWWWWWK  ",
    "KWWWWWKKKKK ",
    "KWWKWWK     ",
    "KWKKWWK     ",
    "KK  KWWK    ",
    "K    KWWK   ",
    "      KWWK  ",
    "       KK   ",
};

static void draw_cursor(void)
{
    saved_h=0;
    if (!g_cursor_seen || (g_fullscreen && !wm_dock_visible() && g_active && !strcmp(g_active->id,"wave") && wave_hide_pointer())) return;
    int cx = g_mouse_x, cy = g_mouse_y;
    if(cursor_patch_ok() && (!zoom || transition_ready) && (unsigned)cx<(unsigned)g_screen.w && (unsigned)cy<(unsigned)g_screen.h){
        saved_x=cx; saved_y=cy;
        saved_w=g_screen.w-cx<12?g_screen.w-cx:12;
        saved_h=g_screen.h-cy<17?g_screen.h-cy:17;
        for(int i=0;i<saved_h;i++)
            memcpy(under_cursor[i],g_screen.px+(size_t)(cy+i)*g_screen.w+cx,saved_w*4);
    }
    for (int r = 0; r < 17; r++) {
        const char *row = g_cursor_shape[r];
        for (int i = 0; row[i]; i++) {
            if (row[i] == 'K') px(&g_screen, cx + i, cy + r, RGB(10, 12, 18));
            else if (row[i] == 'W') px(&g_screen, cx + i, cy + r, RGB(245, 248, 255));
        }
    }
}

/* ---------------------------------------------------------------- */
/* display settings: render resolution and frame rate                */
/* ---------------------------------------------------------------- */
static int g_disp_mode = DISP_AUTO;
static int g_disp_hz = 60;
static int g_disp_gen = 1;

static const struct { const char *name; int w, h; unsigned color; } g_disp_presets[DISP_PRESETS] = {
    { "480p",    854,  480, RGB(120, 200, 140) },
    { "768p",   1366,  768, RGB(110, 170, 255) },
    { "1080p",  1920, 1080, RGB(190, 120, 240) },
    { "2K",     2560, 1440, RGB(240, 160, 90)  },
    { "Native",    0,    0, RGB(150, 160, 175) },
    { "Auto",      0,    0, RGB(70, 210, 218) },
};

int disp_mode(void) { return g_disp_mode; }
int disp_hz(void)   { return g_disp_hz; }
int disp_generation(void) { return g_disp_gen; }

const char *disp_name(int idx)
{
    if (idx < 0 || idx >= DISP_PRESETS) idx = DISP_NATIVE;
    if(idx==DISP_NATIVE && panel_w==2560 && panel_h==1440) return "2K Native";
    if(idx==DISP_1440P && panel_w*9!=panel_h*16) return "1440p";
    return g_disp_presets[idx].name;
}

/* Keep the scanout at its preferred mode. Every logical preset follows
 * its aspect ratio, including 4:3, 16:10, portrait and ultrawide screens.
 * Never supersample a smaller output. Auto uses integer HiDPI scaling. */
void disp_geometry(int mode,int pw,int ph,int *w,int *h)
{
    if(pw<1 || ph<1) { *w=640; *h=480; return; }
    *w=pw; *h=ph;
    if(mode==DISP_AUTO) {
        int scale=pw/1920;
        if(scale>ph/1080) scale=ph/1080;
        /* Keep QHD at 1:1. Switch to 2x only if both dimensions
         * still provide at least a 1920x1080 desktop after scaling. */
        if(scale>1) { *w=(pw+scale/2)/scale; *h=(ph+scale/2)/scale; }
    } else if(mode>=0 && mode<DISP_NATIVE) {
        int target=g_disp_presets[mode].h;
        if(target>=ph) return;
        int width=(int)(((long long)pw*target+ph/2)/ph);
        if(width>=480) { *w=width; *h=target; }
    }
}
int disp_preset_w(int idx)
{
    int w,h;
    disp_geometry(idx,panel_w,panel_h,&w,&h);
    return w;
}
int disp_preset_h(int idx)
{
    int w,h;
    disp_geometry(idx,panel_w,panel_h,&w,&h);
    return h;
}

unsigned disp_preset_color(int idx)
{
    if (idx < 0 || idx >= DISP_PRESETS) idx = DISP_NATIVE;
    return g_disp_presets[idx].color;
}

void disp_resolve(int fb_w, int fb_h, int *w, int *h)
{
    disp_geometry(g_disp_mode,fb_w,fb_h,w,h);
}

void disp_save(void)
{
#ifndef HMH_HOST
    const char *path = "/data/hmh/display";
#else
    const char *path = "display.txt";
#endif
    FILE *f = fopen(path, "w");
    if (!f) {
#ifndef HMH_HOST
        mkdir("/data/hmh", 0755);
        f = fopen(path, "w");
#endif
    }
    if (!f) return;
    fprintf(f, "%d %d\n", g_disp_mode, g_disp_hz);
    fclose(f);
}

static void disp_load(void)
{
    if(getenv("HMH_VM_2K")) { g_disp_mode=DISP_NATIVE; g_disp_hz=120; return; }
#ifndef HMH_HOST
    const char *path = "/data/hmh/display";
#else
    const char *path = "display.txt";
#endif
    FILE *f = fopen(path, "r");
    if (!f) return;
    int m = DISP_NATIVE, hz = 60;
    if (fscanf(f, "%d %d", &m, &hz) == 2) {
        if (m >= 0 && m < DISP_PRESETS)
            g_disp_mode=m<DISP_NATIVE && disp_preset_h(m)==panel_h ? DISP_NATIVE : m;
        if (hz == 60 || hz == 90 || hz == 120) g_disp_hz = hz;
    }
    fclose(f);
}

void disp_set_mode(int m)
{
    if (m < 0 || m >= DISP_PRESETS || m == g_disp_mode) return;
    if(disp_preset_w(m)!=disp_preset_w(g_disp_mode) ||
       disp_preset_h(m)!=disp_preset_h(g_disp_mode)) g_disp_gen++;
    g_disp_mode = m;
    disp_save();
    g_dirty = 1;
}

void disp_set_hz(int hz)
{
    if (hz != 60 && hz != 90 && hz != 120) return;
    if (hz == g_disp_hz) return;
    g_disp_hz = hz;
    disp_save();
    g_dirty = 1;
}

#include "compose.inc"

int gui_video_scanout(unsigned now_ms,unsigned *target)
{
    /* The display owns both scanout buffers. Borrow only the back buffer
     * for a complete opaque frame, and restore the WM canvas immediately.
     * The first normal frame must rebuild any stale shadow pixels. */
    static int stale;
    if(!target || !g_fullscreen || dock_open || wm_dock_visible() || !g_active || strcmp(g_active->id,"wave") ||
       !wave_full_video() || g_power_menu || zoom || intro_pending ||
       intro_running || capture_window) {
        if(stale) {wm_invalidate();stale=0;}
        return -1;
    }
    unsigned *saved=g_screen.px;
    g_screen.px=target;
    int result=gui_frame(now_ms);
    g_screen.px=saved;
    if(result) stale=1;
    return result;
}

int gui_frame(unsigned now_ms)
{
    return gui_frame_to(now_ms,NULL);
}

int gui_frame_to(unsigned now_ms,unsigned *drag_target)
{
    g_now = now_ms;
    damaged=0;
    if(!gui_animating() && !intro_pending) return 0;
    /* Only a decoded frame or a changed playback clock is pending. All
     * scene transitions, input and geometry changes require a full render. */
    int media=pending_media;
    pending_media=0;
    if(media && !dragging && !g_mouse_keys && !pending_pointer && !g_dirty && !animating && !zoom && !intro_running &&
       !intro_pending && !g_power_menu && !g_fullscreen && !capture_window &&
       g_active && !strcmp(g_active->id,"wave")) {
        Canvas app=g_screen;
        app.ox=client_x();app.oy=client_y();
        canvas_clip(&app,app.ox,app.oy,wm_client_width(),wm_client_height());
        /* Restore even the part of the cursor outside the video before
         * taking the next cursor snapshot, including clipped corner pixels. */
        for(int i=0;i<saved_h;i++)
            memcpy(g_screen.px+(size_t)(saved_y+i)*g_screen.w+saved_x,under_cursor[i],saved_w*4);
        if(wave_paint_damage(&app,damage)) {
            dock_rows=0;
            damage[1]=(GuiDamage){0};
            damaged=1;
            draw_cursor();
            return 1;
        }
    }
    gui_shadow_restore();
    /* Settings draws its opaque base from the cached wallpaper. While a
     * page is sliding, the title bar and every lower window remain static. */
    if(client_pending) {
        client_pending=0;
        if(g_active && !strcmp(g_active->id,"settings") && !g_active->dirty &&
           !g_dirty && !dragging && !g_mouse_keys && !pending_pointer && !media &&
           !zoom && !animating && !g_fullscreen && !g_power_menu && !intro_running &&
           !intro_pending && !capture_window && !dock_pending && !desk_pending &&
           g_wall_blur && g_wall_w==g_screen.w && g_wall_h==g_screen.h) {
            erase_cursor();
            last_motion=now_ms;
            next_frame=0;
            draw_client(1,1);
            GuiDamage b={client_x(),client_y(),wm_client_width(),wm_client_height()};
            if(b.y+b.h>g_screen.h-dock_rows) dock_rows=0;
            draw_cursor();
            damage[0]=b;
            damaged=1;
            client_pending=next_frame;
            return 1;
        }
        g_dirty=1;
    }
    if((desk_pending || scene_spring) && !dragging && !g_mouse_keys && !g_dirty && !media &&
       !g_fullscreen && !g_power_menu && !zoom && !capture_window && !intro_running &&
       !intro_pending && !dock_pending && saved_h && composite_icons(now_ms)) return 1;
    if(desk_pending) {desk_pending=0;g_dirty=1;}
    /* Only Dock springs changed. The saved strip excludes the pointer. */
    if(!dragging && dock_base && dock_rows && (dock_pending || animating) && !scene_spring &&
       !g_dirty && !media && !g_mouse_keys && !g_power_menu &&
       !zoom && !capture_window && !intro_running && !intro_pending && saved_h) {
        GuiDamage before=cursor_bounds(),band=old_dock;
        erase_cursor();
        restore_dock();
        motion_step(now_ms);
        paint_dock();
        draw_cursor();
        if(g_fullscreen || before.x<160 || g_mouse_x<160)
            band=(GuiDamage){0,g_screen.h-dock_rows,g_screen.w,dock_rows};
        damage[0]=combine_damage(band,old_dock);
        damage[1]=combine_damage(before,cursor_bounds());
        damaged=3;
        pending_pointer=dock_pending=0;
        return 1;
    }
    dock_pending=0;
    if(!dragging && pending_pointer && !g_mouse_keys && !g_dirty && !animating && !zoom && !intro_running &&
       !intro_pending && !media && !g_power_menu && saved_h && cursor_patch_ok()) {
        damage[0]=(GuiDamage){saved_x,saved_y,saved_w,saved_h};
        for(int i=0;i<saved_h;i++)
            memcpy(g_screen.px+(size_t)(saved_y+i)*g_screen.w+saved_x,under_cursor[i],saved_w*4);
        draw_cursor();
        damage[1]=(GuiDamage){saved_x,saved_y,saved_w,saved_h};
        damaged=2;
        pending_pointer=0;
        return 1;
    }
    pending_pointer=0;
    next_frame=0;
    int was_scene=scene_spring;
    motion_step(now_ms);
    if(zoom && transition_ready && !capture_window && !scene_spring && !was_scene &&
       !dragging && !g_mouse_keys && !g_power_menu && !intro_running && !g_fullscreen)
        return composite_transition();
    if(capture_window) {
        GuiDamage b=transition_source;
        for(int y=b.y;y<b.y+b.h;y++)
            wall_row(g_screen.px+(size_t)y*g_screen.w,y,b.x,b.x+b.w);
        draw_window();
        grab_source(0);
        capture_window=0;
    }
    /* During a title drag reuse the composited scene and lifted window.
     * Release both snapshots on mouse-up or any geometry/focus change. */
    static unsigned *behind,*lifted;
    static int dw,dh,sw,sh,old_x,old_y;
    static App *owner;
    static unsigned cached_serial;
    int moving=dragging && !g_mouse_keys && !zoom && !g_fullscreen && !g_power_menu && g_active;
    if(!moving || cached_serial!=drag_serial || owner!=g_active || dw!=g_win_w || dh!=g_win_h ||
       sw!=g_screen.w || sh!=g_screen.h) {
        free(behind); free(lifted);
        behind=lifted=NULL;
    }
    if(moving && behind && lifted && saved_h) {
        /* After the initial composite the displayed image is coherent.
         * Translate directly into virtio's mapped surface until release.
         * Exiting this branch always rebuilds the ordinary RAM frame. */
        unsigned *shadow=g_screen.px;
        if(drag_target) g_screen.px=drag_target;
        /* Undo the last cursor, including when the pointer has moved beyond
         * a clamped title bar. The Dock stays still until button release. */
        int x=g_win_x,y=g_win_y;
        for(int i=0;i<saved_h;i++)
            memcpy(g_screen.px+(size_t)(saved_y+i)*sw+saved_x,under_cursor[i],saved_w*4);
        damage[1]=(GuiDamage){saved_x,saved_y,saved_w,saved_h};
        if(x==old_x && y==old_y) {
            draw_cursor();
            damage[0]=(GuiDamage){saved_x,saved_y,saved_w,saved_h};
            damaged=2;
        } else {
            /* Restore only old minus new. A horizontal move typically
             * uncovers a strip a few pixels wide, not an entire screen. */
            int delta=x-old_x;
            int span=abs(delta)<dw?abs(delta):dw;
            for(int j=old_y;j<old_y+dh;j++) {
                int overlap=j>=y && j<y+dh;
                int len=overlap?span:dw;
                if(!len) continue;
                size_t off=(size_t)j*sw+old_x+(overlap && delta<0?dw-len:0);
                memcpy(g_screen.px+off,behind+off,(size_t)len*4);
            }
            for(int j=0;j<dh;j++)
                memcpy(g_screen.px+(size_t)(y+j)*sw+x,lifted+(size_t)j*dw,(size_t)dw*4);
            int l=x<old_x?x:old_x,t=y<old_y?y:old_y;
            int r=x+old_x-l+dw,b=y+old_y-t+dh;
            draw_cursor();
            if(saved_x<l) l=saved_x;
            if(saved_y<t) t=saved_y;
            if(saved_x+saved_w>r) r=saved_x+saved_w;
            if(saved_y+saved_h>b) b=saved_y+saved_h;
            damage[0]=(GuiDamage){l,t,r-l,b-t};
            damaged=3;
            old_x=x;old_y=y;
        }
        g_screen.px=shadow;
        animating=g_dirty=0;
        return drag_target?2:1;
    }
    int reuse=0;
    if(moving && !behind) {
        cached_serial=drag_serial; old_x=g_win_x; old_y=g_win_y;
        sw=g_screen.w; sh=g_screen.h; dw=g_win_w; dh=g_win_h; owner=g_active;
        behind=malloc((size_t)sw*sh*4);
        lifted=malloc((size_t)dw*dh*4);
        if(!behind || !lifted) {free(behind);free(lifted);behind=lifted=NULL;}
        else if(lift_clean && !media && !g_active->dirty && saved_h &&
                lift_x>=0 && lift_y>=0 && lift_x+dw<=sw && lift_y+dh<=sh-TASKBAR_H) {
            erase_cursor();
            for(int j=0;j<dh;j++)
                memcpy(lifted+(size_t)j*dw,g_screen.px+(size_t)(lift_y+j)*sw+lift_x,(size_t)dw*4);
            reuse=1;
        }
    }
    lift_clean=0;
    if(!g_fullscreen) {
        draw_desktop();
        if(g_active && nwindows>1) {
            for(int i=0;i<nwindows-1;i++) {
                if(!visible_window(i)) continue;
                bind_window(i);
                draw_window();
                rect_alpha(&g_screen,g_win_x,g_win_y,g_win_w,g_win_h,0x06132d,46);
            }
            bind_window(nwindows-1);
        }
    }
    if(moving && behind) memcpy(behind,g_screen.px,(size_t)sw*sh*4);
    if(reuse) {
        for(int j=0;j<dh;j++)
            memcpy(g_screen.px+(size_t)(old_y+j)*sw+old_x,lifted+(size_t)j*dw,(size_t)dw*4);
    } else if(!zoom || minimizing) {
        /* Clip the whole outer shadow at pickup. The glass falloff extends
         * beyond the frame border and would stay behind on the desktop. */
        if(moving && lifted) canvas_clip(&g_screen,old_x,old_y,dw,dh);
        draw_window();
        if(moving && lifted) canvas_clip_reset(&g_screen);
    }
    if(zoom) {
        if(transition_under) capture_dock();
        transition_ready=transition_under && dock_rows && !g_power_menu && !g_mouse_keys;
        transition_prev=motion_blit();
    }
    if(moving && lifted && !reuse) {
        for(int y=0;y<dh;y++)
            memcpy(lifted+(size_t)y*dw,g_screen.px+(size_t)(g_win_y+y)*sw+g_win_x,dw*4);
    }
    if(!g_fullscreen) shown_minute=time(NULL)/60;
    if(!zoom) {
        dock_rows=0;
        if(!dragging && (!g_fullscreen || dock_open || wm_dock_visible()) &&
           !g_power_menu && !intro_running) capture_dock();
    }
    paint_dock();
    draw_power_menu();
    draw_mouse_keys();
    draw_cursor();
    client_pending=next_frame && g_active && !strcmp(g_active->id,"settings") &&
                   !dragging && !zoom && !g_fullscreen && !g_power_menu;
    g_dirty=next_frame && !client_pending;

    if (g_active) g_active->dirty = 0;
    return 1;
}

int gui_dragging(void) { return dragging; }
