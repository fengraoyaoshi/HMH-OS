/* ============================================================
 *  HMH OS - gui.h : the small graphics toolkit every app uses
 *
 *  Everything is drawn into a Canvas (32-bit 0x00RRGGBB pixels).
 *  Apps implement the App interface and are registered in apps.c.
 *  The window manager (gui.c) owns the desktop, the task bar and
 *  the stack of visible windows; it forwards events to the active app.
 * ============================================================ */
#ifndef HMH_GUI_H
#define HMH_GUI_H

#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

/* ---------------------------------------------------------------- */
/* colours: 0x00RRGGBB                                              */
/* ---------------------------------------------------------------- */
#define RGB(r, g, b) ((((unsigned)(r)) << 16) | (((unsigned)(g)) << 8) | ((unsigned)(b)))
#define C_BLACK   0x00000000u
#define C_WHITE   0x00ffffffu
#define HMH_X11_BACKGROUND 0x10243bu

typedef struct Theme {
    unsigned int bg;        /* desktop background (top of gradient)   */
    unsigned int bg2;       /* desktop background (bottom)            */
    unsigned int panel;     /* window / taskbar surface               */
    unsigned int panel2;    /* secondary surface (headers, rows)      */
    unsigned int border;    /* 1px separators                         */
    unsigned int text;      /* primary text                           */
    unsigned int text_dim;  /* secondary text                         */
    unsigned int accent;    /* highlight / selection                  */
    unsigned int accent2;   /* hover / lighter accent                 */
    unsigned int danger;
    unsigned int success;
} Theme;

extern Theme theme;
void theme_dark(void);
void theme_light(void);
void theme_accent(unsigned int color);

/* ---------------------------------------------------------------- */
/* canvas                                                           */
/* ---------------------------------------------------------------- */
typedef struct Canvas {
    unsigned int *px;
    int w, h;           /* backing store size / stride in pixels */
    int ox, oy;         /* origin offset: app (0,0) -> screen (ox,oy) */
    /* clip rectangle in screen coordinates, inclusive-exclusive */
    int cx0, cy0, cx1, cy1;
} Canvas;

void canvas_init(Canvas *c, unsigned int *px, int w, int h);
void canvas_clip(Canvas *c, int x, int y, int w, int h);
void canvas_clip_reset(Canvas *c);
void canvas_clear(Canvas *c, unsigned int color);
void canvas_blit(Canvas *c, int x, int y, int w, int h, const unsigned int *src);

void px(Canvas *c, int x, int y, unsigned int color);
void rect(Canvas *c, int x, int y, int w, int h, unsigned int color);
void rect_alpha(Canvas *c, int x, int y, int w, int h, unsigned int color, int alpha); /* 0..255 */
void rect_round(Canvas *c, int x, int y, int w, int h, int radius, unsigned int color);
void frame(Canvas *c, int x, int y, int w, int h, unsigned int color);
void hline(Canvas *c, int x, int y, int w, unsigned int color);
void vline(Canvas *c, int x, int y, int h, unsigned int color);
void line(Canvas *c, int x0, int y0, int x1, int y1, unsigned int color);
void gradient_v(Canvas *c, int x, int y, int w, int h, unsigned int top, unsigned int bottom);
/* liquid glass: blur the backdrop, tint it, add rim light. (x,y,w,h) are
   screen coordinates, rad is the corner radius, tint_alpha 0..255. */
void glass_panel(Canvas *c, int x, int y, int w, int h, int rad, int tint_alpha, int blur_r);
void soft_shadow(Canvas *c, int x, int y, int w, int h, int spread, int strength);
void glass_sheen(Canvas *c, int x, int y, int w, int h, int strength);

/* ---------------------------------------------------------------- */
/* text (8x16 bitmap font, integer scaling)                         */
/* ---------------------------------------------------------------- */
const unsigned char *wm_font_bitmap(unsigned cp);
int  text_w(const char *s, int scale);
int  text_h(int scale);
void text(Canvas *c, int x, int y, const char *s, unsigned int color, int scale);
void text_center(Canvas *c, int cx, int y, const char *s, unsigned int color, int scale);
void text_right(Canvas *c, int rx, int y, const char *s, unsigned int color, int scale);
void textf(Canvas *c, int x, int y, unsigned int color, int scale, const char *fmt, ...);

/* ellipsised single line that fits into maxw pixels */
void text_ellipsis(Canvas *c, int x, int y, int maxw, const char *s, unsigned int color, int scale);

/* ---------------------------------------------------------------- */
/* events                                                           */
/* ---------------------------------------------------------------- */
enum {
    EV_NONE = 0,
    EV_KEY,
    EV_MOUSE_MOVE,
    EV_MOUSE_DOWN,
    EV_MOUSE_UP,
    EV_WHEEL,
    EV_TICK,
    EV_RESIZE
};

enum {
    K_NONE = 0,
    K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT,
    K_ENTER, K_ESC, K_TAB, K_BACKSPACE, K_DELETE,
    K_HOME, K_END, K_PGUP, K_PGDN,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12
};

enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4 };

typedef struct Event {
    int type;
    int key;        /* EV_KEY: ASCII or K_*            */
    int mods;
    int x, y;       /* EV_MOUSE_*: client coordinates  */
    int button;     /* 1 = left, 2 = middle, 3 = right */
    int delta;      /* EV_WHEEL: +1 down, -1 up        */
    unsigned now_ms;
} Event;

/* ---------------------------------------------------------------- */
/* application interface                                            */
/* ---------------------------------------------------------------- */
typedef struct App App;

struct App {
    const char *id;      /* stable id, e.g. "web"          */
    const char *title;   /* shown in the title bar / task bar  */
    unsigned   icon;     /* accent colour used for its icon    */

    int  (*init)(App *a);                 /* return 0 on success       */
    void (*draw)(App *a, Canvas *c);      /* client area, origin (0,0) */
    void (*event)(App *a, const Event *e);
    void (*tick)(App *a, unsigned now_ms);
    void (*close)(App *a);

    void *state;         /* private data                        */
    int   dirty;         /* set to request a redraw             */
};

/* app registry --------------------------------------------------- */
#define MAX_APPS 9
int command_fd(void);
void command_pump(void);
extern App *g_apps[MAX_APPS];
extern int g_napps;
void software_pump(unsigned now);
int software_interactive(void);
void downloads_pump(unsigned now);
unsigned downloads_generation(void);
void apps_register_all(void);      /* implemented in apps.c */
App *app_find(const char *id);

/* window manager, for apps --------------------------------------- */
int  wm_client_width(void);
int  wm_screen_width(void);        /* physical panel size (for info) */
int  wm_screen_height(void);
int  wm_client_height(void);
void wm_set_title(const char *title);
void wm_minimize(void);
int  wm_minimized(const char *app_id);
const char *wm_active_id(void);
int  wm_dock_visible(void);
void wm_close_window(void);        /* ask the WM to close this app  */
void wm_open_arg(const char *app_id, const char *arg); /* open with a hint (e.g. a path) */
void wm_set_fullscreen(int on);    /* borderless, taskbar hidden */
int  wm_fullscreen(void);
const char *wm_launch_arg(void);   /* the hint passed to wm_open_arg, or "" */
enum { GLASS_BASE, GLASS_SHELL, GLASS_CARD, GLASS_ACTION };
void wm_glass(Canvas *c,int x,int y,int w,int h,int radius,unsigned tone,int opacity,int style);
typedef struct {float center,width,power,lift;} GlassFlow;
void wm_flow_glass(Canvas *c,int x,int y,int w,int h,int radius,unsigned tone,
                   int opacity,int style,GlassFlow flow);
unsigned wm_wall_sample(int u,int v,int soft);
unsigned wm_frame_ms(void);
void wm_next_frame(void);
void wm_invalidate(void);          /* request a redraw              */
void wm_open(const char *app_id);  /* switch to another app         */

/* clipboard-ish shared state (optional nicety) */
const char *sys_hostname(void);
int  sys_uptime_seconds(void);
int  sys_input_ready(void);        /* keyboard/mouse devices found */
void gui_set_input(int keyboards, int pointers);
int gui_keyboards(void);
int gui_pointers(void);
#define ACCENT_COUNT 6
extern const unsigned desktop_accents[ACCENT_COUNT];
typedef struct { int light,accent,speed,scale,reverse; } DesktopPrefs;
DesktopPrefs desktop_preferences(void);
void desktop_apply(DesktopPrefs preferences);
int preferences_failed(void);
void gui_mouse_keys(int enabled);
void gui_pointer_report(void);
void sys_now(int *year, int *mon, int *day, int *hour, int *min, int *sec, int *wday);

/* ---------------------------------------------------------------- */
/* reusable widgets                                                 */
/* ---------------------------------------------------------------- */
typedef struct Button {
    int x, y, w, h;
    const char *label;
    int hot;        /* mouse over   */
    int pressed;    /* mouse button down */
    int primary;    /* filled with accent */
    int enabled;
} Button;

void ui_button(Canvas *c, const Button *b);
int  ui_button_hit(const Button *b, int x, int y);

void ui_card(Canvas *c, int x, int y, int w, int h);           /* rounded panel */
void ui_title(Canvas *c, int x, int y, const char *s);
void ui_separator(Canvas *c, int x, int y, int w);
void ui_scrollbar(Canvas *c, int x, int y, int h, int total, int visible, int top);
void ui_row(Canvas *c, int x, int y, int w, int h, const char *label, const char *value,
            int selected, int hover);
void ui_badge(Canvas *c, int x, int y, const char *s, unsigned int color);
void ui_progress(Canvas *c, int x, int y, int w, int h, int percent);

/* ---------------------------------------------------------------- */
/* desktop icons                                                    */
/* ---------------------------------------------------------------- */
#define ICON_APP    0
#define ICON_FOLDER 1
#define ICON_DOC    2

typedef struct DesktopItem {
    const char *label;
    const char *app_id;
    int         kind;      /* ICON_APP, ICON_FOLDER or ICON_DOC */
    unsigned    color;     /* accent for app icons    */
    const char *arg;       /* optional launch hint (path) */
} DesktopItem;

void icon_draw(Canvas *c, int x, int y, int size, int kind, unsigned color);
int  desktop_item_count(void);
const DesktopItem *desktop_item(int index);

/* ---------------------------------------------------------------- */
/* text / language                                                   */
/* ---------------------------------------------------------------- */
/* text() understands UTF-8: ASCII uses the built-in 8x16 font, CJK and
   other ranges use the 16x16 font loaded from /usr/share/hmh/cjk16.bin.
   When a translation exists for the whole string it is used automatically. */
#define LANG_EN 0
#define LANG_ZH 1
int  lang(void);
void set_lang(int l);
const char *tr(const char *s);     /* translate a whole string (NULL-safe) */
void lang_save(void);              /* persist the choice to /data/hmh/lang */

/* ---------------------------------------------------------------- */
/* display: render resolution and frame rate                        */
/* ---------------------------------------------------------------- */
/* The physical panel mode is fixed by the firmware/bootloader; these settings
   choose the size the whole desktop is rendered at and the maximum redraw
   rate.  The result is scaled to the physical framebuffer. */
#define DISP_480P   0
#define DISP_768P   1
#define DISP_1080P  2
#define DISP_1440P  3
#define DISP_NATIVE 4
#define DISP_AUTO   5
#define DISP_PRESETS 6
void disp_geometry(int mode,int pw,int ph,int *w,int *h);

int  disp_mode(void);
void disp_set_mode(int m);
int  disp_hz(void);
void disp_set_hz(int hz);
int  disp_generation(void);            /* bumped when the render size changes */
void disp_resolve(int fb_w, int fb_h, int *w, int *h);
const char *disp_name(int idx);        /* "480p", "768p", ... "Native" */
int  disp_preset_w(int idx);
int  disp_preset_h(int idx);
unsigned disp_preset_color(int idx);
void disp_save(void);

/* ---------------------------------------------------------------- */
/* keyboard helpers                                                 */
/* ---------------------------------------------------------------- */
int  key_is_printable(int key);
const char *key_name(int key);     /* for debug / help overlay */

/* ---------------------------------------------------------------- */
/* main loop glue (implemented in gui.c, called by the platform)    */
/* ---------------------------------------------------------------- */
void gui_init(Canvas *screen);
void gui_resize(Canvas *screen);
void gui_event(const Event *e);        /* keyboard / mouse / tick   */
int  gui_web_active(void);
int  gui_fast_tick(void);
unsigned gui_tick_period(unsigned frame_ms);
int  gui_dragging(void);
#ifdef HMH_WAVE
int  wave_notification_fd(void);
#endif
int gui_animating(void);
typedef struct { int x,y,w,h; } GuiDamage;
/* One media region, two cursor regions, or a Dock/window region and cursor. Zero requests a full present. */
void wm_media_changed(void);
int gui_damage_rects(GuiDamage out[2]);
/* Native fbdev can keep the immutable rows outside an active media strip.
 * lo and hi are byte offsets bracketing the rows kept in the scratch map. */
void gui_shadow_trimmed(const unsigned *front,size_t lo,size_t hi);
void gui_shadow_restore(void);
int gui_cursor_damage(GuiDamage out[2]);
void gui_intro(void);
/* Return -1 to request normal compositing, 0 for idle, 1 for a complete
 * opaque render in a packed XRGB back buffer of the current logical size. */
int gui_video_scanout(unsigned now_ms,unsigned *target);
/* A packed, coherent visible surface can receive a cached drag directly.
 * Keep using that surface until release. 2 means only that surface changed. */
int  gui_frame_to(unsigned now_ms,unsigned *drag_target);
int  gui_frame(unsigned now_ms);   /* returns 1 when it redrew */
int  gui_should_quit(void);

#endif /* HMH_GUI_H */
