/* ============================================================
 *  HMH OS - main_linux.c : DRM/KMS + framebuffer + evdev backend
 *
 *  Prefers the DRM/KMS device (/dev/dri/card*) with two dumb
 *  buffers and a page flip per frame, so that a real GPU refreshes
 *  at the panel rate instead of the fbdev deferred-IO timer.  Falls
 *  back to /dev/fb0 (simplefb / efifb / DRM fbdev emulation) and
 *  reads keyboards and mice straight from /dev/input/event*.  Falls
 *  back to a text message when there is no display at all (e.g.
 *  BIOS VGA text mode).
 * ============================================================ */
#define _GNU_SOURCE
#include "gui.h"
#include "pixels.h"
#include "scanout.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <math.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* KMS ioctls come straight from the kernel uapi headers (no libdrm).
   The device build is the only one that needs them: the preview harness
   compiles main_host.c instead of this file.

   The build VM installs Alpine's linux-headers package, which does not
   ship /usr/include/drm (the kernel tree exports those files only through
   `make headers_install` on a full source tree), so when the DRM uapi
   headers are missing we carry the stable Linux 6.12 uapi definitions
   below.  A system that does have them is always preferred. */
#ifndef HMH_HOST
#if defined(__has_include)
# if __has_include(<drm/drm.h>) && __has_include(<drm/drm_mode.h>)
#  define HMH_HAVE_DRM_UAPI 1
# endif
#endif

#ifdef HMH_HAVE_DRM_UAPI

#include <drm/drm.h>
#include <drm/drm_mode.h>

#else  /* ---- DRM uapi subset (Linux 6.12, stable userspace ABI) ------ */

#include <linux/types.h>

#define DRM_DISPLAY_MODE_LEN 32

struct drm_mode_modeinfo {
    __u32 clock;
    __u16 hdisplay;
    __u16 hsync_start;
    __u16 hsync_end;
    __u16 htotal;
    __u16 hskew;
    __u16 vdisplay;
    __u16 vsync_start;
    __u16 vsync_end;
    __u16 vtotal;
    __u16 vscan;
    __u32 vrefresh;
    __u32 flags;
    __u32 type;
    char name[DRM_DISPLAY_MODE_LEN];
};

struct drm_mode_card_res {
    __u64 fb_id_ptr;
    __u64 crtc_id_ptr;
    __u64 connector_id_ptr;
    __u64 encoder_id_ptr;
    __u32 count_fbs;
    __u32 count_crtcs;
    __u32 count_connectors;
    __u32 count_encoders;
    __u32 min_width;
    __u32 max_width;
    __u32 min_height;
    __u32 max_height;
};

struct drm_mode_crtc {
    __u64 set_connectors_ptr;
    __u32 count_connectors;
    __u32 crtc_id;
    __u32 fb_id;
    __u32 x;
    __u32 y;
    __u32 gamma_size;
    __u32 mode_valid;
    struct drm_mode_modeinfo mode;
};

struct drm_mode_get_encoder {
    __u32 encoder_id;
    __u32 encoder_type;
    __u32 crtc_id;
    __u32 possible_crtcs;
    __u32 possible_clones;
};

struct drm_mode_get_connector {
    __u64 encoders_ptr;
    __u64 modes_ptr;
    __u64 props_ptr;
    __u64 prop_values_ptr;
    __u32 count_modes;
    __u32 count_props;
    __u32 count_encoders;
    __u32 encoder_id;
    __u32 connector_id;
    __u32 connector_type;
    __u32 connector_type_id;
    __u32 connection;
    __u32 mm_width;
    __u32 mm_height;
    __u32 subpixel;
    __u32 pad;
};

struct drm_mode_create_dumb {
    __u32 height;
    __u32 width;
    __u32 bpp;
    __u32 flags;
    __u32 handle;
    __u32 pitch;
    __u64 size;
};

struct drm_mode_map_dumb {
    __u32 handle;
    __u32 pad;
    __u64 offset;
};

struct drm_mode_destroy_dumb {
    __u32 handle;
};

struct drm_mode_fb_cmd {
    __u32 fb_id;
    __u32 width;
    __u32 height;
    __u32 pitch;
    __u32 bpp;
    __u32 depth;
    __u32 handle;
};

struct drm_mode_crtc_page_flip {
    __u32 crtc_id;
    __u32 fb_id;
    __u32 flags;
    __u32 reserved;
    __u64 user_data;
};

struct drm_event {
    __u32 type;
    __u32 length;
};

struct drm_event_vblank {
    struct drm_event base;
    __u64 user_data;
    __u32 tv_sec;
    __u32 tv_usec;
    __u32 sequence;
    __u32 crtc_id;
};

#define DRM_IOCTL_BASE 'd'
#define DRM_IO(nr) _IO(DRM_IOCTL_BASE, nr)
#define DRM_IOWR(nr, type) _IOWR(DRM_IOCTL_BASE, nr, type)

struct drm_get_cap { __u64 capability, value; };
#define DRM_CAP_DUMB_PREFER_SHADOW 0x4
#define DRM_IOCTL_GET_CAP DRM_IOWR(0x0c, struct drm_get_cap)
#define DRM_IOCTL_SET_MASTER        DRM_IO(0x1e)
#define DRM_IOCTL_MODE_GETRESOURCES DRM_IOWR(0xA0, struct drm_mode_card_res)
#define DRM_IOCTL_MODE_GETCRTC      DRM_IOWR(0xA1, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_SETCRTC      DRM_IOWR(0xA2, struct drm_mode_crtc)
#define DRM_IOCTL_MODE_GETENCODER   DRM_IOWR(0xA6, struct drm_mode_get_encoder)
#define DRM_IOCTL_MODE_GETCONNECTOR DRM_IOWR(0xA7, struct drm_mode_get_connector)
#define DRM_IOCTL_MODE_ADDFB        DRM_IOWR(0xAE, struct drm_mode_fb_cmd)
#define DRM_IOCTL_MODE_RMFB         DRM_IOWR(0xAF, unsigned int)
#define DRM_IOCTL_MODE_PAGE_FLIP    DRM_IOWR(0xB0, struct drm_mode_crtc_page_flip)
#define DRM_IOCTL_MODE_CREATE_DUMB  DRM_IOWR(0xB2, struct drm_mode_create_dumb)
#define DRM_IOCTL_MODE_MAP_DUMB     DRM_IOWR(0xB3, struct drm_mode_map_dumb)
#define DRM_IOCTL_MODE_DESTROY_DUMB DRM_IOWR(0xB4, struct drm_mode_destroy_dumb)

#define DRM_MODE_TYPE_PREFERRED (1 << 3)
#define DRM_MODE_PAGE_FLIP_EVENT 0x01
#define DRM_EVENT_FLIP_COMPLETE 0x02

/* The ioctl request numbers encode sizeof(struct ...), so a layout change
   would silently break the ABI: check the sizes at compile time. */
typedef char drm_abi_check_modeinfo[(sizeof(struct drm_mode_modeinfo) == 68) ? 1 : -1];
typedef char drm_abi_check_card_res[(sizeof(struct drm_mode_card_res) == 64) ? 1 : -1];
typedef char drm_abi_check_crtc[(sizeof(struct drm_mode_crtc) == 104) ? 1 : -1];
typedef char drm_abi_check_encoder[(sizeof(struct drm_mode_get_encoder) == 20) ? 1 : -1];
typedef char drm_abi_check_connector[(sizeof(struct drm_mode_get_connector) == 80) ? 1 : -1];
typedef char drm_abi_check_create_dumb[(sizeof(struct drm_mode_create_dumb) == 32) ? 1 : -1];
typedef char drm_abi_check_map_dumb[(sizeof(struct drm_mode_map_dumb) == 16) ? 1 : -1];
typedef char drm_abi_check_fb_cmd[(sizeof(struct drm_mode_fb_cmd) == 28) ? 1 : -1];
typedef char drm_abi_check_page_flip[(sizeof(struct drm_mode_crtc_page_flip) == 24) ? 1 : -1];
typedef char drm_abi_check_event[(sizeof(struct drm_event) == 8) ? 1 : -1];
typedef char drm_abi_check_vblank[(sizeof(struct drm_event_vblank) == 32) ? 1 : -1];

#endif /* HMH_HAVE_DRM_UAPI */

#include <stdint.h>
#endif /* !HMH_HOST */

#define MAX_FDS 8

static int g_kbd = -1, g_mouse = -1;

/* ---------------------------------------------------------------- */
/* key map (US layout)                                               */
/* ---------------------------------------------------------------- */
struct keymap { int code; int normal; int shifted; };
static const struct keymap g_keys[] = {
    { KEY_ESC, K_ESC, K_ESC },
    { KEY_ENTER, K_ENTER, K_ENTER }, { KEY_KPENTER, K_ENTER, K_ENTER },
    { KEY_TAB, K_TAB, K_TAB },
    { KEY_BACKSPACE, K_BACKSPACE, K_BACKSPACE },
    { KEY_DELETE, K_DELETE, K_DELETE },
    { KEY_UP, K_UP, K_UP }, { KEY_DOWN, K_DOWN, K_DOWN },
    { KEY_LEFT, K_LEFT, K_LEFT }, { KEY_RIGHT, K_RIGHT, K_RIGHT },
    { KEY_HOME, K_HOME, K_HOME }, { KEY_END, K_END, K_END },
    { KEY_PAGEUP, K_PGUP, K_PGUP }, { KEY_PAGEDOWN, K_PGDN, K_PGDN },
    { KEY_F1, K_F1, K_F1 }, { KEY_F2, K_F2, K_F2 }, { KEY_F3, K_F3, K_F3 },
    { KEY_F4, K_F4, K_F4 }, { KEY_F5, K_F5, K_F5 }, { KEY_F6, K_F6, K_F6 },
    { KEY_F7, K_F7, K_F7 }, { KEY_F8, K_F8, K_F8 }, { KEY_F9, K_F9, K_F9 },
    { KEY_F10, K_F10, K_F10 }, { KEY_F11, K_F11, K_F11 }, { KEY_F12, K_F12, K_F12 },
    { KEY_SPACE, ' ', ' ' },
    { KEY_1, '1', '!' }, { KEY_2, '2', '@' }, { KEY_3, '3', '#' }, { KEY_4, '4', '$' },
    { KEY_5, '5', '%' }, { KEY_6, '6', '^' }, { KEY_7, '7', '&' }, { KEY_8, '8', '*' },
    { KEY_9, '9', '(' }, { KEY_0, '0', ')' },
    { KEY_MINUS, '-', '_' }, { KEY_EQUAL, '=', '+' },
    { KEY_LEFTBRACE, '[', '{' }, { KEY_RIGHTBRACE, ']', '}' },
    { KEY_BACKSLASH, '\\', '|' }, { KEY_SEMICOLON, ';', ':' },
    { KEY_APOSTROPHE, '\'', '"' }, { KEY_GRAVE, '`', '~' },
    { KEY_COMMA, ',', '<' }, { KEY_DOT, '.', '>' }, { KEY_SLASH, '/', '?' },
    { KEY_A, 'a', 'A' }, { KEY_B, 'b', 'B' }, { KEY_C, 'c', 'C' }, { KEY_D, 'd', 'D' },
    { KEY_E, 'e', 'E' }, { KEY_F, 'f', 'F' }, { KEY_G, 'g', 'G' }, { KEY_H, 'h', 'H' },
    { KEY_I, 'i', 'I' }, { KEY_J, 'j', 'J' }, { KEY_K, 'k', 'K' }, { KEY_L, 'l', 'L' },
    { KEY_M, 'm', 'M' }, { KEY_N, 'n', 'N' }, { KEY_O, 'o', 'O' }, { KEY_P, 'p', 'P' },
    { KEY_Q, 'q', 'Q' }, { KEY_R, 'r', 'R' }, { KEY_S, 's', 'S' }, { KEY_T, 't', 'T' },
    { KEY_U, 'u', 'U' }, { KEY_V, 'v', 'V' }, { KEY_W, 'w', 'W' }, { KEY_X, 'x', 'X' },
    { KEY_Y, 'y', 'Y' }, { KEY_Z, 'z', 'Z' },
    { 0, 0, 0 }
};

static int translate_key(int code, int shift)
{
    for (int i = 0; g_keys[i].code; i++)
        if (g_keys[i].code == code) return shift ? g_keys[i].shifted : g_keys[i].normal;
    return 0;
}

/* ---------------------------------------------------------------- */
/* device discovery                                                  */
/* ---------------------------------------------------------------- */
static int g_abs_x, g_abs_y;
static int g_abs_max_x = 32767, g_abs_max_y = 32767;
static int g_mouse_abs;

/* capability check on an open evdev fd */
static int has_cap(int fd, unsigned long ev_type, int code)
{
    unsigned long bits[(KEY_MAX / (8 * sizeof(unsigned long))) + 2];
    memset(bits, 0, sizeof bits);
    if (ioctl(fd, EVIOCGBIT(ev_type, sizeof bits), bits) < 0) return 0;
    return (bits[code / (int)(8 * sizeof(unsigned long))] >>
            (code % (int)(8 * sizeof(unsigned long)))) & 1UL;
}

/* open a pointer and remember whether it reports absolute coordinates */
static int open_pointer(const char *path, int *is_abs)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return -1;
    struct input_absinfo ai;
    *is_abs = 0;
    if (ioctl(fd, EVIOCGABS(ABS_X), &ai) == 0 && ai.maximum > ai.minimum) {
        *is_abs = 1;
        g_abs_max_x = ai.maximum;
        if (ioctl(fd, EVIOCGABS(ABS_Y), &ai) == 0 && ai.maximum > ai.minimum)
            g_abs_max_y = ai.maximum;
    }
    return fd;
}

/* Scan /dev/input and fill in whatever is still missing.  Called again from
   the main loop, because USB devices (tablets) enumerate later than the PS/2
   keyboard and would otherwise be missed at startup. */
static void find_inputs(void)
{
    int kbd = -1, abs_fd = -1, rel_fd = -1;
    DIR *d = opendir("/dev/input");
    struct dirent *de;

    if (!d) return;
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        char path[128];
        snprintf(path, sizeof path, "/dev/input/%s", de->d_name);

        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        int is_keyboard = has_cap(fd, EV_KEY, KEY_A) && has_cap(fd, EV_KEY, KEY_SPACE);
        int is_pointer  = has_cap(fd, EV_KEY, BTN_LEFT);
        close(fd);

        if (is_keyboard && kbd == -1) {
            kbd = open(path, O_RDONLY | O_NONBLOCK);
        } else if (is_pointer) {
            int is_abs = 0;
            int p = open_pointer(path, &is_abs);
            if (p < 0) continue;
            if (is_abs) {
                if (abs_fd < 0) abs_fd = p; else close(p);
            } else {
                if (rel_fd < 0) rel_fd = p; else close(p);
            }
        }
    }
    closedir(d);

    if (kbd >= 0) {
        if (g_kbd < 0) g_kbd = kbd; else close(kbd);
    }
    if (abs_fd >= 0) {
        if (g_mouse < 0 || !g_mouse_abs) {
            if (g_mouse >= 0) close(g_mouse);
            g_mouse = abs_fd;
            g_mouse_abs = 1;
        } else {
            close(abs_fd);
        }
    } else if (rel_fd >= 0) {
        if (g_mouse < 0) { g_mouse = rel_fd; g_mouse_abs = 0; }
        else close(rel_fd);
    }
}
/* ---------------------------------------------------------------- */
/* drawing straight into the framebuffer                             */
/* ---------------------------------------------------------------- */
static unsigned int *g_fb;
static int g_fb_w, g_fb_h, g_fb_stride;
static int g_fb_bpp;
static size_t g_fb_line;

/* native panel size: preferred DRM mode, or the fbdev resolution */
static int g_panel_w, g_panel_h;

static unsigned now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

/* one status line on the serial console (best effort: the GUI normally
   has no terminal attached) */
static void gui_log(const char *fmt, ...)
{
    va_list ap;
    FILE *d = fopen("/dev/ttyS0", "w");
    if (!d) return;
    va_start(ap, fmt);
    vfprintf(d, fmt, ap);
    va_end(ap);
    fclose(d);
}

/* ---------------------------------------------------------------- */
/* render surface -> physical framebuffer                           */
/* ---------------------------------------------------------------- */
static unsigned int *g_render;          /* logical render buffer (32 bpp) */
static size_t render_bytes;
static int trim_rows,rows_trimmed;
static int g_lw, g_lh;                  /* logical size                   */
static int g_direct;                    /* drawing straight into g_fb     */
static int g_dst_x, g_dst_y, g_dst_w, g_dst_h;
static int *g_xmap;
static ScanHistory scan_history;
static int allow_video_scanout;
static int g_disp_gen;

/* ---------------------------------------------------------------- */
/* DRM/KMS page-flip backend                                        */
/*                                                                   */
/* On a real GPU /dev/fb0 is the DRM fbdev emulation: its writes are */
/* noticed by deferred IO and only flushed by a timer (about 50 ms   */
/* on nouveau), so the desktop crawls along at ~20 fps however fast  */
/* the CPU is.  Talking to KMS directly, with two dumb buffers and a */
/* page flip for every frame, gets each frame on screen at the panel */
/* refresh rate.  Raw ioctls only; no libdrm.                        */
/* ---------------------------------------------------------------- */
#ifndef HMH_HOST
#define DRM_MAX_CARDS 4
#define DRM_MAX_MODES 64

/* the uapi header leaves the connector status values to libdrm */
#ifndef DRM_MODE_CONNECTED
#define DRM_MODE_CONNECTED 1
#endif

struct drm_buf {
    unsigned int *map;      /* mmap'ed pixel memory            */
    size_t        size;     /* length passed to munmap         */
    unsigned int  handle;   /* dumb buffer handle              */
    unsigned int  fb_id;    /* KMS framebuffer id              */
    unsigned int  pitch;    /* bytes per scanline              */
};

static struct {
    int fd;                        /* /dev/dri/cardN                  */
    unsigned int conn_id;          /* connector in use                */
    unsigned int crtc_id;          /* CRTC driving it                 */
    unsigned int enc_id;           /* encoder in use                  */
    struct drm_mode_modeinfo modes[DRM_MAX_MODES];
    int nmodes;                    /* entries saved in modes[]        */
    struct drm_mode_modeinfo mode; /* mode currently programmed       */
    int mode_w, mode_h;            /* its size                        */
    int panel_w, panel_h;          /* preferred (native) mode size    */
    struct drm_buf buf[2];         /* double buffer                   */
    int cur;                       /* buffer the next frame goes into */
    int flip_broken;               /* page flips fail: present by SETCRTC */
} g_drm;
static int g_drm_active;

static void drm_unavailable(const char *what)
{
    gui_log("gui: drm backend unavailable: %s\n", what);
}

/* one dumb buffer, its mmap and its KMS framebuffer */
static int drm_new_buffer(int w, int h, struct drm_buf *b, const char **err)
{
    struct drm_mode_create_dumb create;
    struct drm_mode_map_dumb map;
    struct drm_mode_fb_cmd fb;
    void *p;

    memset(&create, 0, sizeof create);
    create.width = (unsigned int)w;
    create.height = (unsigned int)h;
    create.bpp = 32;
    if (ioctl(g_drm.fd, DRM_IOCTL_MODE_CREATE_DUMB, &create) < 0) {
        *err = "cannot create a dumb buffer";
        return 0;
    }
    b->handle = create.handle;
    b->pitch = create.pitch;
    b->size = (size_t)create.size;

    memset(&map, 0, sizeof map);
    map.handle = create.handle;
    if (ioctl(g_drm.fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) {
        *err = "cannot map a dumb buffer";
        return 0;
    }
    p = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED,
             g_drm.fd, (off_t)map.offset);
    if (p == MAP_FAILED) {
        *err = "cannot mmap a dumb buffer";
        return 0;
    }
    b->map = (unsigned int *)p;

    memset(&fb, 0, sizeof fb);
    fb.width = (unsigned int)w;
    fb.height = (unsigned int)h;
    fb.pitch = create.pitch;
    fb.bpp = 32;
    fb.depth = 24;
    fb.handle = create.handle;
    if (ioctl(g_drm.fd, DRM_IOCTL_MODE_ADDFB, &fb) < 0) {
        *err = "cannot add a KMS framebuffer";
        return 0;
    }
    b->fb_id = fb.fb_id;

    /* letterbox bars have to be black from the first flip on */
    memset(b->map, 0, (size_t)create.pitch * (size_t)h);
    return 1;
}

static void drm_del_buffer(struct drm_buf *b)
{
    if (b->map) {
        munmap(b->map, b->size);
        b->map = NULL;
    }
    if (b->fb_id) {
        unsigned int id = b->fb_id;
        ioctl(g_drm.fd, DRM_IOCTL_MODE_RMFB, &id);
        b->fb_id = 0;
    }
    if (b->handle) {
        struct drm_mode_destroy_dumb d;
        memset(&d, 0, sizeof d);
        d.handle = b->handle;
        ioctl(g_drm.fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
        b->handle = 0;
    }
}

static int drm_new_buffers(int w, int h, struct drm_buf pair[2], const char **err)
{
    memset(pair, 0, 2 * sizeof pair[0]);
    if (!drm_new_buffer(w, h, &pair[0], err)) {
        drm_del_buffer(&pair[0]);
        return 0;
    }
    if (!drm_new_buffer(w, h, &pair[1], err)) {
        drm_del_buffer(&pair[0]);
        drm_del_buffer(&pair[1]);
        return 0;
    }
    return 1;
}

static int drm_setcrtc(unsigned int fb_id, const struct drm_mode_modeinfo *mode)
{
    struct drm_mode_crtc set;
    unsigned int connector = g_drm.conn_id;

    memset(&set, 0, sizeof set);
    set.set_connectors_ptr = (uint64_t)(uintptr_t)&connector;
    set.count_connectors = 1;
    set.crtc_id = g_drm.crtc_id;
    set.fb_id = fb_id;
    set.mode = *mode;
    set.mode_valid = 1;
    return ioctl(g_drm.fd, DRM_IOCTL_MODE_SETCRTC, &set) == 0;
}

/* a connector mode that is exactly w x h, preferred one first; -1 if none */
static int drm_pick_mode(int w, int h)
{
    int best = -1;

    for (int i = 0; i < g_drm.nmodes; i++) {
        const struct drm_mode_modeinfo *m = &g_drm.modes[i];
        if ((int)m->hdisplay != w || (int)m->vdisplay != h) continue;
        if (m->type & DRM_MODE_TYPE_PREFERRED) return i;
        if (best < 0) best = i;
    }
    return best;
}

static void drm_swap(void)
{
    g_drm.cur ^= 1;
    g_fb = g_drm.buf[g_drm.cur].map;
    g_fb_line = (size_t)g_drm.buf[g_drm.cur].pitch;
    g_fb_stride = (int)(g_fb_line / 4);
}

/* allocate a new buffer pair, program it and make it the current pair */
static int drm_apply_mode(int idx, const char **err)
{
    const struct drm_mode_modeinfo *m = &g_drm.modes[idx];
    int w = (int)m->hdisplay;
    int h = (int)m->vdisplay;
    struct drm_buf pair[2];

    if (!drm_new_buffers(w, h, pair, err))
        return 0;
    if (!drm_setcrtc(pair[0].fb_id, m)) {
        *err = "cannot set the mode (SETCRTC)";
        drm_del_buffer(&pair[0]);
        drm_del_buffer(&pair[1]);
        return 0;
    }

    drm_del_buffer(&g_drm.buf[0]);
    drm_del_buffer(&g_drm.buf[1]);
    g_drm.buf[0] = pair[0];
    g_drm.buf[1] = pair[1];
    g_drm.mode = *m;
    g_drm.mode_w = w;
    g_drm.mode_h = h;
    g_drm.cur = 1;                 /* buffer 0 is on screen, draw into 1 */
    g_drm.flip_broken = 0;

    g_fb = g_drm.buf[1].map;
    g_fb_w = w;
    g_fb_h = h;
    g_fb_bpp = 32;
    g_fb_line = (size_t)g_drm.buf[1].pitch;
    g_fb_stride = (int)(g_fb_line / 4);
    return 1;
}

/* choose the DRM mode for the wanted render size; a 1:1 scanout is ideal,
   when the panel has no such mode the current one stays and we scale */
static int drm_configure(int want_w, int want_h)
{
    const char *err = NULL;
    int idx;

    if (!g_drm_active) return 0;

    if (want_w != g_drm.mode_w || want_h != g_drm.mode_h) {
        idx = drm_pick_mode(want_w, want_h);
        if (idx < 0) {
            /* not a mode of this panel: keep it and scale as before */
            g_fb = g_drm.buf[g_drm.cur].map;
            g_fb_line = (size_t)g_drm.buf[g_drm.cur].pitch;
            g_fb_stride = (int)(g_fb_line / 4);
            return 1;
        }
        if (!drm_apply_mode(idx, &err)) {
            gui_log("gui: drm mode %dx%d unavailable: %s\n",
                    want_w, want_h, err ? err : "unknown error");
            g_fb = g_drm.buf[g_drm.cur].map;
            g_fb_line = (size_t)g_drm.buf[g_drm.cur].pitch;
            g_fb_stride = (int)(g_fb_line / 4);
            return 0;
        }
        gui_log("gui: drm mode %dx%d pitch=%u\n",
                g_drm.mode_w, g_drm.mode_h, g_drm.buf[g_drm.cur].pitch);
    } else {
        g_fb = g_drm.buf[g_drm.cur].map;
        g_fb_line = (size_t)g_drm.buf[g_drm.cur].pitch;
        g_fb_stride = (int)(g_fb_line / 4);
    }
    return 1;
}

/* wait for the flip-complete event of the page flip we just queued */
static int drm_wait_flip(void)
{
    for (int tries = 0; tries < 2; tries++) {
        struct pollfd pfd;
        struct {
            struct drm_event base;
            unsigned char payload[64];
        } ev;
        ssize_t n;

        pfd.fd = g_drm.fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        if (poll(&pfd, 1, 250) <= 0) return 0;

        memset(&ev, 0, sizeof ev);
        n = read(g_drm.fd, &ev, sizeof ev);
        if (n < (ssize_t)sizeof(struct drm_event)) return 0;
        if (ev.base.type == DRM_EVENT_FLIP_COMPLETE &&
            ev.base.length >= sizeof(struct drm_event_vblank))
            return 1;
        /* some other event (vblank and friends), keep waiting */
    }
    return 0;
}

/* put the buffer that was just filled on screen */
static void drm_flip(void)
{
    if (!g_drm_active) return;

    if (!g_drm.flip_broken) {
        struct drm_mode_crtc_page_flip flip;

        memset(&flip, 0, sizeof flip);
        flip.crtc_id = g_drm.crtc_id;
        flip.fb_id = g_drm.buf[g_drm.cur].fb_id;
        flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
        flip.user_data = (uint64_t)(uintptr_t)&g_drm;
        if (ioctl(g_drm.fd, DRM_IOCTL_MODE_PAGE_FLIP, &flip) == 0) {
            if (drm_wait_flip()) {
                if (!g_direct) drm_swap();
                return;
            }
            gui_log("gui: drm page flip did not complete, using setcrtc\n");
        } else {
            gui_log("gui: drm page flip failed (%d), using setcrtc\n", errno);
        }
        g_drm.flip_broken = 1;
    }

    /* no flip events on this driver: a blocking modeset still shows the frame */
    if (drm_setcrtc(g_drm.buf[g_drm.cur].fb_id, &g_drm.mode) && !g_direct)
        drm_swap();
}

/* black out the letterbox bars in both buffers (settings changed) */
static void drm_clear_bars(void)
{
    if (!g_drm_active) return;

    for (int i = 0; i < 2; i++) {
        struct drm_buf *b = &g_drm.buf[i];
        unsigned char *base = (unsigned char *)b->map;
        if (!base) continue;
        for (int y = 0; y < g_drm.mode_h; y++) {
            unsigned char *row = base + (size_t)y * b->pitch;
            int in_band = (y >= g_dst_y && y < g_dst_y + g_dst_h);
            if (in_band) {
                if (g_dst_x > 0)
                    memset(row, 0, (size_t)g_dst_x * 4);
                if (g_dst_x + g_dst_w < g_drm.mode_w)
                    memset(row + (size_t)(g_dst_x + g_dst_w) * 4, 0,
                           (size_t)(g_drm.mode_w - g_dst_x - g_dst_w) * 4);
            } else {
                memset(row, 0, (size_t)g_drm.mode_w * 4);
            }
        }
    }
}

/* open the first usable DRM card, program the preferred mode, and map the
   two buffers.  Returns 1 on success, 0 after logging why it failed. */
static int drm_open(void)
{
    char path[32];
    struct drm_mode_card_res res;
    unsigned int *crtcs = NULL, *conn_ids = NULL, *enc_ids = NULL;
    unsigned int ncrtcs = 0, nconns = 0, nencs = 0;
    struct drm_mode_modeinfo modes[DRM_MAX_MODES];
    unsigned int chosen_conn = 0, chosen_enc = 0;
    int nmodes = 0, pref = -1;
    const char *err = NULL;
    int fd = -1;
    int i;

    for (i = 0; i < DRM_MAX_CARDS; i++) {
        snprintf(path, sizeof path, "/dev/dri/card%d", i);
        fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd >= 0) break;
    }
    if (fd < 0) {
        drm_unavailable("no /dev/dri/card device");
        return 0;
    }
    g_drm.fd = fd;

    /* the first open is normally master already; ask anyway (best effort) */
    ioctl(fd, DRM_IOCTL_SET_MASTER, NULL);

    /* two-call ioctl: first learn the counts, then fetch the id arrays */
    memset(&res, 0, sizeof res);
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        err = "mode resources unavailable";
        goto fail;
    }
    if (res.count_crtcs == 0 || res.count_connectors == 0) {
        err = "no CRTC or connector";
        goto fail;
    }
    crtcs = calloc(res.count_crtcs, sizeof *crtcs);
    conn_ids = calloc(res.count_connectors, sizeof *conn_ids);
    enc_ids = calloc(res.count_encoders ? res.count_encoders : 1, sizeof *enc_ids);
    if (!crtcs || !conn_ids || !enc_ids) {
        err = "out of memory";
        goto fail;
    }
    {
        struct drm_mode_card_res got;
        memset(&got, 0, sizeof got);
        got.crtc_id_ptr = (uint64_t)(uintptr_t)crtcs;
        got.count_crtcs = res.count_crtcs;
        got.connector_id_ptr = (uint64_t)(uintptr_t)conn_ids;
        got.count_connectors = res.count_connectors;
        got.encoder_id_ptr = (uint64_t)(uintptr_t)enc_ids;
        got.count_encoders = res.count_encoders;
        if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &got) < 0) {
            err = "mode resources unavailable";
            goto fail;
        }
        ncrtcs = got.count_crtcs < res.count_crtcs ? got.count_crtcs : res.count_crtcs;
        nconns = got.count_connectors < res.count_connectors
               ? got.count_connectors : res.count_connectors;
        nencs = got.count_encoders < res.count_encoders
              ? got.count_encoders : res.count_encoders;
    }

    /* find a connected connector with modes; its preferred mode is the
       panel's native resolution */
    for (i = 0; i < (int)nconns && pref < 0; i++) {
        struct drm_mode_get_connector conn;
        struct drm_mode_modeinfo *cmodes = NULL;
        unsigned int *cencs = NULL;
        unsigned int mcount, ecount, j;
        int first = -1, pick = -1;

        memset(&conn, 0, sizeof conn);
        conn.connector_id = conn_ids[i];
        if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0) continue;
        if (conn.connection != DRM_MODE_CONNECTED || conn.count_modes == 0)
            continue;

        mcount = conn.count_modes < 256 ? conn.count_modes : 256;
        ecount = conn.count_encoders < 16 ? conn.count_encoders : 16;
        cmodes = calloc(mcount, sizeof *cmodes);
        if (!cmodes) continue;
        if (ecount && !(cencs = calloc(ecount, sizeof *cencs))) {
            free(cmodes);
            continue;
        }

        memset(&conn, 0, sizeof conn);
        conn.connector_id = conn_ids[i];
        conn.modes_ptr = (uint64_t)(uintptr_t)cmodes;
        conn.count_modes = mcount;
        conn.encoders_ptr = (uint64_t)(uintptr_t)cencs;
        conn.count_encoders = ecount;
        if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &conn) < 0 ||
            conn.connection != DRM_MODE_CONNECTED) {
            free(cmodes);
            free(cencs);
            continue;
        }

        for (j = 0; j < conn.count_modes && j < mcount; j++) {
            if (cmodes[j].hdisplay < 320 || cmodes[j].vdisplay < 240) continue;
            if (first < 0) first = (int)j;
            if (cmodes[j].type & DRM_MODE_TYPE_PREFERRED) {
                pick = (int)j;
                break;
            }
        }
        if (pick < 0 || pick >= DRM_MAX_MODES)
            pick = (first >= 0 && first < DRM_MAX_MODES) ? first : -1;
        if (pick >= 0) {
            nmodes = (int)(conn.count_modes < DRM_MAX_MODES
                         ? conn.count_modes : DRM_MAX_MODES);
            memcpy(modes, cmodes, (size_t)nmodes * sizeof modes[0]);
            pref = pick;
            chosen_conn = conn_ids[i];
            chosen_enc = conn.encoder_id;
            if (!chosen_enc && cencs) {
                for (j = 0; j < conn.count_encoders && j < ecount; j++) {
                    struct drm_mode_get_encoder enc;
                    memset(&enc, 0, sizeof enc);
                    enc.encoder_id = cencs[j];
                    if (ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0 &&
                        enc.possible_crtcs) {
                        chosen_enc = cencs[j];
                        break;
                    }
                }
            }
        }
        free(cmodes);
        free(cencs);
    }
    if (pref < 0) {
        err = "no connected display with modes";
        goto fail;
    }
    memcpy(g_drm.modes, modes, (size_t)nmodes * sizeof modes[0]);
    g_drm.nmodes = nmodes;
    g_drm.conn_id = chosen_conn;
    g_drm.enc_id = chosen_enc;

    /* encoder -> CRTC: use the ids the connector already has, otherwise
       look for a CRTC in the encoder's possible_crtcs mask */
    {
        int crtc_id = 0;

        if (chosen_enc) {
            struct drm_mode_get_encoder enc;
            memset(&enc, 0, sizeof enc);
            enc.encoder_id = chosen_enc;
            if (ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) == 0) {
                crtc_id = (int)enc.crtc_id;
                if (!crtc_id) {
                    for (i = 0; i < (int)ncrtcs && i < 32; i++)
                        if (enc.possible_crtcs & (1u << i)) {
                            crtc_id = (int)crtcs[i];
                            break;
                        }
                }
            }
        }
        if (!crtc_id) {
            for (i = 0; i < (int)nencs; i++) {
                struct drm_mode_get_encoder enc;
                unsigned int mask;
                int bit = 0;

                memset(&enc, 0, sizeof enc);
                enc.encoder_id = enc_ids[i];
                if (ioctl(fd, DRM_IOCTL_MODE_GETENCODER, &enc) < 0)
                    continue;
                mask = enc.possible_crtcs;
                if (!mask) continue;
                while (bit < 32 && !(mask & 1u)) {
                    mask >>= 1;
                    bit++;
                }
                if (bit >= (int)ncrtcs) continue;
                crtc_id = enc.crtc_id ? (int)enc.crtc_id : (int)crtcs[bit];
                break;
            }
        }
        if (!crtc_id) {
            err = "no usable CRTC";
            goto fail;
        }
        g_drm.crtc_id = (unsigned int)crtc_id;

        /* make sure the kernel knows this CRTC before we use it */
        {
            struct drm_mode_crtc get;
            memset(&get, 0, sizeof get);
            get.crtc_id = g_drm.crtc_id;
            if (ioctl(fd, DRM_IOCTL_MODE_GETCRTC, &get) < 0) {
                err = "cannot read the CRTC state";
                goto fail;
            }
        }
    }

    g_drm.panel_w = (int)modes[pref].hdisplay;
    g_drm.panel_h = (int)modes[pref].vdisplay;
    if (!drm_apply_mode(pref, &err))
        goto fail;

    g_panel_w = g_drm.panel_w;
    g_panel_h = g_drm.panel_h;
    g_drm_active = 1;
    struct drm_get_cap pref_shadow={.capability=DRM_CAP_DUMB_PREFER_SHADOW};
    allow_video_scanout=ioctl(g_drm.fd,DRM_IOCTL_GET_CAP,&pref_shadow)==0 &&
                         pref_shadow.value==0 && !getenv("HMH_SHADOW");
    gui_log("gui: KMS video path=%s\n",allow_video_scanout?"native eligible":"shadow");
    gui_log("gui: backend=drm %dx%d pitch=%u\n",
            g_fb_w, g_fb_h, g_drm.buf[1].pitch);
    err = NULL;

fail:
    if (err) {
        drm_unavailable(err);
        if (g_drm.fd >= 0) close(g_drm.fd);
        g_drm.fd = -1;
    }
    free(crtcs);
    free(conn_ids);
    free(enc_ids);
    return g_drm_active;
}

#else  /* HMH_HOST: the preview harness has no KMS */
static int g_drm_active;
static int drm_open(void) { return 0; }
static int drm_configure(int want_w, int want_h) { (void)want_w; (void)want_h; return 0; }
static void drm_flip(void) { }
static void drm_clear_bars(void) { }
#endif

static void display_free(void)
{
    if(g_render) munmap(g_render,render_bytes);
    render_bytes=0;trim_rows=rows_trimmed=0;
    free(g_xmap);
    g_render = 0;
    g_xmap = 0;
}

static void fb_clear(void);

/* (re)create the render surface for the current display settings */
static int display_setup(void)
{
    int lw, lh;
    scan_history=(ScanHistory){0};

    /* the render presets are relative to the native panel size: for DRM that
       is the preferred mode of the connector, not the mode we happen to have
       programmed (a preset may switch the panel to a smaller mode) */
    disp_resolve(g_panel_w > 0 ? g_panel_w : g_fb_w,
                 g_panel_h > 0 ? g_panel_h : g_fb_h, &lw, &lh);
    if (lw < 320) lw = 320;
    if (lh < 240) lh = 240;

    display_free();
    g_disp_gen = disp_generation();
    g_lw = lw;
    g_lh = lh;

    /* with DRM, program a mode that matches the render size when the panel
       has one (then present is a straight copy); otherwise scale as before */
    if (g_drm_active) drm_configure(lw, lh);

    /* Compose in RAM even for native fbdev. A race between scanout and
       clearing the desktop used to expose the wallpaper between Web frames. */
    g_direct = 0;
    {
        /* contain: dst_w = min(panel_w, panel_h * lw / lh), dst_h = dst_w * lh / lw */
        {
            int by_width_h = (int)((long)g_fb_w * lh / lw);
            if (by_width_h <= g_fb_h) {
                g_dst_w = g_fb_w;
                g_dst_h = by_width_h;
            } else {
                g_dst_h = g_fb_h;
                g_dst_w = (int)((long)g_fb_h * lw / lh);
            }
        }
        if (g_dst_w > g_fb_w) g_dst_w = g_fb_w;
        if (g_dst_h > g_fb_h) g_dst_h = g_fb_h;
        g_dst_x = (g_fb_w - g_dst_w) / 2;
        g_dst_y = (g_fb_h - g_dst_h) / 2;

        render_bytes=(size_t)lw*lh*sizeof(unsigned int);
        g_render=mmap(NULL,render_bytes,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
        if(g_render==MAP_FAILED) g_render=NULL;
        g_xmap = malloc((size_t)g_dst_w * sizeof(int));
        if (!g_render || !g_xmap) {
            fprintf(stderr, "hmh-gui: out of memory for %dx%d\n", lw, lh);
            display_free();
            /* A direct canvas requires packed XRGB. A 16/24-bit or padded
             * framebuffer cannot safely stand in for an array of uint32_t. */
            if(g_drm_active || g_fb_bpp!=32 || g_fb_line!=(size_t)g_fb_w*4) return 0;
            g_direct = 1;
            g_dst_x=g_dst_y=0;
            g_dst_w = g_fb_w;
            g_dst_h = g_fb_h;
            g_lw = g_fb_w;
            g_lh = g_fb_h;
            return 1;
        }
        for (int x = 0; x < g_dst_w; x++)
            g_xmap[x] = (int)((long)x * lw / g_dst_w);
    }

    trim_rows=getenv("HMH_ECO") && !g_drm_active && g_fb_bpp==32 &&
              g_fb_w==lw && g_fb_h==lh && g_fb_line==(size_t)lw*4;
    if (g_drm_active) drm_clear_bars();
    else if (!g_direct) fb_clear();

    {
        FILE *d = fopen("/dev/ttyS0", "w");
        if (d) {
            fprintf(d, "gui: render %dx%d -> %dx%d at %d,%d (bpp %d)\n",
                    g_lw, g_lh, g_dst_w, g_dst_h, g_dst_x, g_dst_y, g_fb_bpp);
            fclose(d);
        }
    }
    return 1;
}

/* black out the letterbox bars; only needed when the rect is not full screen */
static void fb_clear(void)
{
    if (g_direct) return;
    for (int y = 0; y < g_fb_h; y++) {
        unsigned char *row = (unsigned char *)g_fb + (size_t)y * g_fb_line;
        int in_band = (y >= g_dst_y && y < g_dst_y + g_dst_h);
        if (in_band) {
            /* left and right bars */
            if (g_dst_x > 0)
                memset(row, 0, (size_t)g_dst_x * (size_t)(g_fb_bpp / 8));
            int right = g_dst_x + g_dst_w;
            if (right < g_fb_w)
                memset(row + (size_t)right * (size_t)(g_fb_bpp / 8), 0,
                       (size_t)(g_fb_w - right) * (size_t)(g_fb_bpp / 8));
        } else {
            memset(row, 0, (size_t)g_fb_w * (size_t)(g_fb_bpp / 8));
        }
    }
}

static Canvas *display_canvas(Canvas *c)
{
    canvas_init(c, g_direct ? g_fb : g_render, g_lw, g_lh);
    return c;
}

/* physical pointer position -> logical canvas coordinates */
static void ptr_map(int *x, int *y)
{
    int px = *x, py = *y;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    if (px > g_fb_w - 1) px = g_fb_w - 1;
    if (py > g_fb_h - 1) py = g_fb_h - 1;

    int lx = 0, ly = 0;
    if (g_dst_w > 0) lx = (int)((long)(px - g_dst_x) * g_lw / g_dst_w);
    if (g_dst_h > 0) ly = (int)((long)(py - g_dst_y) * g_lh / g_dst_h);
    if (lx < 0) lx = 0;
    if (ly < 0) ly = 0;
    if (lx > g_lw - 1) lx = g_lw - 1;
    if (ly > g_lh - 1) ly = g_lh - 1;
    *x = lx;
    *y = ly;
}

/* copy (+ scale / colour convert) the logical surface onto the framebuffer
   (or the current DRM buffer), then show it */
static void fb_present(void)
{
    if (!g_direct) {
        GuiDamage changes[2];
        int count=gui_damage_rects(changes);
        ScanSurface dst={(uint8_t *)g_fb,g_fb_line,g_dst_x,g_dst_y,g_dst_w,g_dst_h,
                         g_fb_bpp,g_xmap};
        scan_present(&scan_history,dst,g_render,g_lw,g_lh,changes,count);
        /* Only the native single-buffer fbdev path has one coherent,
         * readable front image. Keep animation and scaled/DRM buffers
         * intact. Discard whole, anonymous pages once per media sequence. */
        if(count!=1) rows_trimmed=0;
        else if(trim_rows && !rows_trimmed) {
            long page=sysconf(_SC_PAGESIZE);
            int y=changes[0].y,h=changes[0].h;
            if(page>0 && y>=0 && h>0 && y<=g_lh-h) {
                size_t lo=(size_t)y*g_fb_line/page*page;
                size_t hi=((size_t)(y+h)*g_fb_line+page-1)/page*page;
                if(hi>render_bytes) hi=render_bytes;
                gui_shadow_trimmed(g_fb,lo,hi);
                if(lo) madvise(g_render,lo,MADV_DONTNEED);
                if(hi<render_bytes) madvise((char *)g_render+hi,render_bytes-hi,MADV_DONTNEED);
                rows_trimmed=1;
            }
        }
    }

    /* DRM: put the buffer that was just filled on screen */
    if (g_drm_active) drm_flip();
}

/* ---------------------------------------------------------------- */
/* video self test: draw something whose geometry is obvious, so a   */
/* photo taken with a phone tells us what the hardware is doing.     */
/* ---------------------------------------------------------------- */
static void run_selftest(Canvas *cv)
{
    static const unsigned int bars[8] = {
        RGB(255, 255, 255), RGB(255, 255, 0), RGB(0, 255, 255), RGB(0, 255, 0),
        RGB(255, 0, 255), RGB(255, 0, 0), RGB(0, 0, 255), RGB(24, 24, 24)
    };
    int w = cv->w, h = cv->h;

    canvas_clear(cv, RGB(0, 0, 0));

    /* vertical colour bars in the top third */
    for (int i = 0; i < 8; i++)
        rect(cv, i * w / 8, 0, w / 8 + 1, h / 3, bars[i]);

    /* corner markers: they must sit in the four corners on screen */
    rect(cv, 0, 0, w / 20, h / 20, RGB(255, 255, 255));
    rect(cv, w - w / 20, 0, w / 20, h / 20, RGB(255, 255, 255));
    rect(cv, 0, h - h / 20, w / 20, h / 20, RGB(255, 255, 255));
    rect(cv, w - w / 20, h - h / 20, w / 20, h / 20, RGB(255, 255, 255));

    /* a circle and a diagonal: any pitch/format mistake shows up at once */
    {
        int cx = w / 2, cy = h / 2 + h / 8, r = h / 5;
        for (int a = 0; a < 720; a++) {
            double ang = a * 3.14159265358979 / 360.0;
            px(cv, cx + (int)(r * cos(ang)), cy + (int)(r * sin(ang)), RGB(255, 255, 255));
        }
        line(cv, 0, h - 1, w - 1, h / 2, RGB(0, 200, 255));
        line(cv, 0, h / 2, w - 1, h - 1, RGB(255, 120, 0));
    }

    /* text with the real numbers */
    int y = h / 3 + 12;
    textf(cv, 12, y, RGB(255, 255, 255), 2, "HMH OS video test");
    y += 40;
    textf(cv, 12, y, RGB(200, 220, 255), 1, "framebuffer %dx%d  %d bpp  stride %d",
          g_fb_w, g_fb_h, g_fb_bpp, (int)g_fb_line);
    y += 22;
    textf(cv, 12, y, RGB(200, 220, 255), 1, "render      %dx%d  (%s)",
          g_lw, g_lh, disp_name(disp_mode()));
    y += 22;
    textf(cv, 12, y, RGB(180, 200, 230), 1, "bpp must be 16/24/32, corners must be square,");
    y += 18;
    textf(cv, 12, y, RGB(180, 200, 230), 1, "the circle round and the lines straight.");
    y += 30;
    textf(cv, 12, y, RGB(120, 220, 140), 1, "If this screen is streaky, try the other");
    y += 18;
    textf(cv, 12, y, RGB(120, 220, 140), 1, "video modes in the boot menu, or boot UEFI.");

    fb_present();
}

/* Optional memory profile. Prefer the driver's existing fbdev buffer only
 * after it has reported a usable packed framebuffer. Keep the KMS fallback
 * on machines without fbdev emulation. */
static int boot_options(char wave[256])
{
    FILE *file=fopen("/proc/cmdline","r");
    if(!file) return 0;
    char word[256];
    int eco=0;
    while(fscanf(file,"%255s",word)==1) {
        if(!strcmp(word,"hmh.eco=1")) eco=1;
        /* Offline VM preview. Accept only home or a single local /data
         * filename. Do not turn boot arguments into network requests. */
        if(!strcmp(word,"hmh.wave=home")) strcpy(wave,"wave:home");
        if(!strncmp(word,"hmh.wave=/data/",15)) {
            const char *name=word+15;
            if(*name && *name!='.' && !name[strspn(name,
                "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")])
                strcpy(wave,word+9);
        }
    }
    fclose(file);
    return eco;
}
static int fb_available(void)
{
    int fd=open("/dev/fb0",O_RDWR|O_CLOEXEC);
    if(fd<0) return 0;
    struct fb_var_screeninfo vi;
    struct fb_fix_screeninfo fi;
    int ok=ioctl(fd,FBIOGET_VSCREENINFO,&vi)>=0 &&
           ioctl(fd,FBIOGET_FSCREENINFO,&fi)>=0 && vi.xres>=320 && vi.yres>=240 &&
           (vi.bits_per_pixel==16 || vi.bits_per_pixel==24 || vi.bits_per_pixel==32) &&
           fi.line_length>=vi.xres*(vi.bits_per_pixel/8);
    close(fd);
    return ok;
}
int main(int argc, char **argv)
{
    int selftest = 0, no_drm = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--selftest")) selftest = 1;
        else if (!strcmp(argv[i], "--no-drm")) no_drm = 1;
    }

    /* stop fbcon from drawing over us (best effort) */
    int tty = open("/dev/tty0", O_RDWR);
    if (tty >= 0) ioctl(tty, KDSETMODE, KD_GRAPHICS);

    /* Prefer KMS page flips; the fbdev path stays as the fallback. */
    char wave[256]={0};
    if(boot_options(wave)) {
        setenv("HMH_ECO","1",1);
        if(fb_available()) no_drm=1;
        gui_log("gui: low memory profile, preferred backend=%s\n",no_drm?"fbdev":"drm");
    }
    if (!no_drm) drm_open();

    int fbfd = -1;
    if (!g_drm_active) {
        fbfd = open("/dev/fb0", O_RDWR);
        if (fbfd < 0) {
            fprintf(stderr, "hmh-gui: no /dev/fb0 (boot with UEFI or a framebuffer console)\n");
            if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);
            return 1;
        }

        struct fb_var_screeninfo vi;
        struct fb_fix_screeninfo fi;
        if (ioctl(fbfd, FBIOGET_VSCREENINFO, &vi) < 0 ||
            ioctl(fbfd, FBIOGET_FSCREENINFO, &fi) < 0) {
            fprintf(stderr, "hmh-gui: cannot read framebuffer info\n");
            if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);
            return 1;
        }

        gui_log("gui: fb %ux%u-%u bpp=%u line=%u  accel=%s\n",
                vi.xres, vi.yres, vi.yres_virtual, vi.bits_per_pixel,
                fi.line_length, fi.id);

        if (vi.xres < 320 || vi.yres < 240) {
            fprintf(stderr, "hmh-gui: framebuffer too small (%ux%u)\n", vi.xres, vi.yres);
            if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);
            return 2;
        }
        if (vi.bits_per_pixel != 16 && vi.bits_per_pixel != 24 &&
            vi.bits_per_pixel != 32) {
            fprintf(stderr, "hmh-gui: %d bpp framebuffer unsupported (need 16/24/32 bpp)\n",
                    vi.bits_per_pixel);
            if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);
            return 1;
        }

        g_fb_w = (int)vi.xres;
        g_fb_h = (int)vi.yres;
        g_fb_bpp = (int)vi.bits_per_pixel;
        g_fb_line = (size_t)fi.line_length;
        g_fb_stride = (int)(fi.line_length / 4);
        size_t bytes = (size_t)fi.line_length * (size_t)vi.yres;
        g_fb = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fbfd, 0);
        if (g_fb == MAP_FAILED) {
            fprintf(stderr, "hmh-gui: mmap failed\n");
            if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);
            return 1;
        }

        /* render presets are relative to the real screen mode */
        g_panel_w = g_fb_w;
        g_panel_h = g_fb_h;
        gui_log("gui: backend=fbdev\n");
    }

    find_inputs();
    if (g_kbd < 0) fprintf(stderr, "hmh-gui: no keyboard found, continuing\n");
    if (g_mouse < 0) fprintf(stderr, "hmh-gui: no pointer found yet, will retry\n");
    gui_set_input(g_kbd >= 0, g_mouse >= 0);
    {
        FILE *dbg = fopen("/dev/ttyS0", "w");
        if (dbg) {
            fprintf(dbg, "gui: kbd=%d mouse=%d abs=%d\n", g_kbd, g_mouse, g_mouse_abs);
            fclose(dbg);
        }
    }

    /* the display settings are loaded by gui_init(), so build the real render
       surface afterwards and hand it to the window manager */
    Canvas screen;
    canvas_init(&screen, g_fb, g_fb_w, g_fb_h);
    gui_init(&screen);

    if(!display_setup()) {
        if(tty>=0) ioctl(tty,KDSETMODE,KD_TEXT);
        return 1;
    }
    display_canvas(&screen);
    gui_resize(&screen);
    if(!selftest && wave[0]) {
        wm_open_arg("wave",wave);
        gui_log("gui: Wave preview ready\n");
    } else gui_intro();

    if (selftest) {
        FILE *d = fopen("/dev/ttyS0", "w");
        if (d) { fprintf(d, "gui: SELFTEST fb=%dx%d bpp=%d line=%d render=%dx%d\n",
                          g_fb_w, g_fb_h, g_fb_bpp, (int)g_fb_line, g_lw, g_lh); fclose(d); }
        run_selftest(&screen);
        for (;;) sleep(3600);
    }

    int mx = g_fb_w / 2, my = g_fb_h / 2;
    int shift = 0, ctrl = 0, alt = 0;
    unsigned last_tick = 0;
    unsigned last_scan = 0;
    unsigned last_draw = 0;
    int scans = 0;

    for (;;) {
        struct pollfd pfd[MAX_FDS];
        int n = 0, kbd_i = -1, mouse_i = -1;
        if (g_kbd >= 0)   { pfd[n].fd = g_kbd;   pfd[n].events = POLLIN; kbd_i = n++; }
        if (g_mouse >= 0) { pfd[n].fd = g_mouse; pfd[n].events = POLLIN; mouse_i = n++; }

        /* A completed video frame wakes the WM even between timer ticks. */
        int media_fd=wave_notification_fd();
        if(media_fd>=0) {
            pfd[n].fd=media_fd;
            pfd[n++].events=POLLIN;
        }

        /* WebSocket progress must not depend on keyboard/mouse activity.
           Subtract rendering and KMS flip time from the next deadline. */
        int web = gui_fast_tick();
        unsigned period = 1000u / (disp_hz() > 0 ? disp_hz() : 60);
        unsigned elapsed = now_ms() - last_tick;
        int wait = web ? (elapsed >= period ? 0 : (int)(period - elapsed)) : 120;
        if(gui_animating()) {
            unsigned age=now_ms()-last_draw;
            int next=age>=period?0:(int)(period-age);
            if(next<wait) wait=next;
        }
        int r = poll(pfd, (nfds_t)n, wait);
        unsigned t = now_ms();
        int frame_ready=r>0 && media_fd>=0 && (pfd[n-1].revents&POLLIN);
        if(media_fd>=0) --n;  /* The input loop only consumes evdev records. */

        /* USB devices enumerate after the GUI starts: keep looking for a while */
        if (!g_mouse_abs && scans < 15 && (t - last_scan) > 700) {
            last_scan = t;
            scans++;
            find_inputs();
            if (g_mouse >= 0 && g_mouse_abs) {
                gui_set_input(g_kbd >= 0, 1);
                FILE *dbg = fopen("/dev/ttyS0", "w");
                if (dbg) { fprintf(dbg, "gui: pointer attached (%d)\n", g_mouse); fclose(dbg); }
            }
        }

        if (r > 0) {
            struct input_event ev;
            for (int i = 0; i < n; i++) {
                if (!(pfd[i].revents & POLLIN)) continue;
                while (read(pfd[i].fd, &ev, sizeof ev) == (ssize_t)sizeof ev) {
                    Event e;
                    memset(&e, 0, sizeof e);
                    e.now_ms = t;

                    if (i == kbd_i) {
                        if (ev.type == EV_KEY) {
                            if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) {
                                shift = ev.value ? 1 : 0;
                                continue;
                            }
                            if (ev.code == KEY_LEFTCTRL || ev.code == KEY_RIGHTCTRL) {
                                ctrl = ev.value ? 1 : 0;
                                continue;
                            }
                            if (ev.code == KEY_LEFTALT || ev.code == KEY_RIGHTALT) {
                                alt = ev.value ? 1 : 0;
                                continue;
                            }
                            if (ev.code == KEY_F11 && ev.value == 2) continue;
                            /* 0 = release, 1 = press, 2 = kernel autorepeat */
                            if (ev.value == 0) continue;
                            int k = translate_key(ev.code, shift);
                            if (!k) continue;
                            e.type = EV_KEY;
                            e.key = k;
                            e.mods = (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) | (alt ? MOD_ALT : 0);
                            gui_event(&e);
                        }
                    } else if (i == mouse_i) {
                        if (ev.type == EV_ABS) {
                            if (ev.code == ABS_X) g_abs_x = ev.value;
                            else if (ev.code == ABS_Y) g_abs_y = ev.value;
                            mx = g_abs_max_x > 0 ? (int)((long)g_abs_x * (g_fb_w - 1) / g_abs_max_x) : 0;
                            my = g_abs_max_y > 0 ? (int)((long)g_abs_y * (g_fb_h - 1) / g_abs_max_y) : 0;
                        } else if (ev.type == EV_REL) {
                            if (ev.code == REL_X) { mx += ev.value; }
                            else if (ev.code == REL_Y) { my += ev.value; }
                            else if (ev.code == REL_WHEEL) {
                                int wx = mx, wy = my;
                                ptr_map(&wx, &wy);
                                e.type = EV_WHEEL;
                                e.x = wx; e.y = wy; e.delta = -ev.value;
                                gui_event(&e);
                            }
                        } else if (ev.type == EV_KEY && ev.code == BTN_LEFT) {
                            int bx = mx, by = my;
                            ptr_map(&bx, &by);
                            e.type = ev.value ? EV_MOUSE_DOWN : EV_MOUSE_UP;
                            e.x = bx; e.y = by; e.button = 1;
                            e.mods = (shift ? MOD_SHIFT : 0) | (ctrl ? MOD_CTRL : 0) | (alt ? MOD_ALT : 0);
                            gui_event(&e);
                        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                            if (mx < 0) mx = 0;
                            if (my < 0) my = 0;
                            if (mx >= g_fb_w) mx = g_fb_w - 1;
                            if (my >= g_fb_h) my = g_fb_h - 1;
                            {
                                int px = mx, py = my;
                                ptr_map(&px, &py);
                                e.type = EV_MOUSE_MOVE;
                                e.x = px; e.y = py;
                            }
                            gui_event(&e);
                        }
                    }
                }
            }
        }

        if (frame_ready || t - last_tick >= (web ? period : 250u)) {
            last_tick = t;
            Event e;
            memset(&e, 0, sizeof e);
            e.type = EV_TICK;
            e.now_ms = t;
            gui_event(&e);
        }

        /* the Settings app can change the render resolution at runtime */
        if (disp_generation() != g_disp_gen) {
            if(!display_setup()) {
                if(tty>=0) ioctl(tty,KDSETMODE,KD_TEXT);
                return 1;
            }
            display_canvas(&screen);
            gui_resize(&screen);
        }

        /* frame rate cap, so that a high refresh setting actually redraws faster */
        {
            unsigned interval = (unsigned)(1000 / (disp_hz() > 0 ? disp_hz() : 60));
            if (frame_ready || (unsigned)(t - last_draw) >= interval || (web && last_tick == t && last_draw != t)) {
                last_draw = t;
                unsigned *back=NULL;
#ifndef HMH_HOST
                if(allow_video_scanout && g_drm_active && !g_drm.flip_broken &&
                   g_fb_bpp==32 && g_fb_w==g_lw && g_fb_h==g_lh &&
                   g_fb_line==(size_t)g_lw*4) back=g_fb;
#endif
                int direct=gui_video_scanout(t,back);
                if(direct>0) {
                    static int reported;
                    if(!reported) {
                        gui_log("gui: first native fullscreen video frame %dx%d\n",g_lw,g_lh);
                        reported=1;
                    }
                    /* Neither back buffer matches the RAM shadow any more. */
                    scan_history=(ScanHistory){0};
                    drm_flip();
                } else if(direct<0 && gui_frame(t)) fb_present();
            }
        }
        if (gui_should_quit()) break;
    }

    if (tty >= 0) ioctl(tty, KDSETMODE, KD_TEXT);
    return 0;
}
