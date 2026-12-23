/* ============================================================
 *  HMH OS - main_host.c : preview harness
 *
 *  Builds the GUI for the host (Windows / Linux console) so that
 *  apps can be developed and inspected without booting the OS.
 *  Renders frames into PPM files.
 *
 *    gui-host --app calendar --w 1024 --h 768 --out preview \
 *             --script "k:110;s:month2;m:300,400;s:hover"
 * ============================================================ */
#define _GNU_SOURCE
#include "gui.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static Canvas g_screen;
static unsigned int *g_buf;
static const char *g_outdir = ".";

static void write_ppm(const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", g_outdir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
    fprintf(f, "P6\n%d %d\n255\n", g_screen.w, g_screen.h);
    for (int i = 0; i < g_screen.w * g_screen.h; i++) {
        unsigned int v = g_screen.px[i];
        unsigned char rgb[3] = { (unsigned char)((v >> 16) & 0xff),
                                 (unsigned char)((v >> 8) & 0xff),
                                 (unsigned char)(v & 0xff) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("wrote %s (%dx%d)\n", path, g_screen.w, g_screen.h);
}

static unsigned g_ms = 0;

int main(int argc, char **argv)
{
    int w = 1024, h = 768;
    const char *app = "clock";
    const char *script = NULL;
    const char *snap = "frame";

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--app") && i + 1 < argc) app = argv[++i];
        else if (!strcmp(argv[i], "--w") && i + 1 < argc) w = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--h") && i + 1 < argc) h = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) g_outdir = argv[++i];
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script = argv[++i];
        else if (!strcmp(argv[i], "--snap") && i + 1 < argc) snap = argv[++i];
        else if (!strcmp(argv[i], "--lang") && i + 1 < argc) set_lang(!strcmp(argv[i + 1], "zh") ? LANG_ZH : LANG_EN), i++;
    }

    g_buf = calloc((size_t)w * h, sizeof(unsigned int));
    if (!g_buf) return 1;

    canvas_init(&g_screen, g_buf, w, h);
    apps_register_all();
    gui_set_input(1, 1);
    gui_init(&g_screen);
    if (strcmp(app, "none") != 0) wm_open(app);

    gui_frame(g_ms);
    write_ppm(snap);

    if (script && *script) {
        char *copy = strdup(script);
        char *save = NULL;
        int idx = 0;
        for (char *tok = strtok_r(copy, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
            Event e;
            memset(&e, 0, sizeof e);
            g_ms += 40;
            e.now_ms = g_ms;

            if (tok[0] == 'k' && tok[1] == ':') {
                e.type = EV_KEY;
                e.key = atoi(tok + 2);
                gui_event(&e);
            } else if (tok[0] == 'm' && tok[1] == ':') {
                int x = 0, y = 0;
                if (sscanf(tok + 2, "%d,%d", &x, &y) == 2) {
                    e.type = EV_MOUSE_MOVE; e.x = x; e.y = y;
                    gui_event(&e);
                }
            } else if (tok[0] == 'd' && tok[1] == ':') {
                int x = 0, y = 0;
                if (sscanf(tok + 2, "%d,%d", &x, &y) == 2) {
                    e.type = EV_MOUSE_DOWN; e.x = x; e.y = y; e.button = 1;
                    gui_event(&e);
                }
            } else if (tok[0] == 'u' && tok[1] == ':') {
                int x = 0, y = 0;
                if (sscanf(tok + 2, "%d,%d", &x, &y) == 2) {
                    e.type = EV_MOUSE_UP; e.x = x; e.y = y; e.button = 1;
                    gui_event(&e);
                }
            } else if (tok[0] == 'w' && tok[1] == ':') {
                e.type = EV_WHEEL; e.delta = atoi(tok + 2);
                gui_event(&e);
            } else if (tok[0] == 't' && tok[1] == ':') {
                e.type = EV_TICK; e.now_ms = (unsigned)atoi(tok + 2);
                gui_event(&e);
            } else if (tok[0] == 's' && tok[1] == ':') {
                char name[128];
                snprintf(name, sizeof name, "%s", tok + 2);
                gui_frame(g_ms);
                write_ppm(name);
                idx++;
                continue;
            }
            gui_frame(g_ms);
        }
        free(copy);
    }

    gui_frame(g_ms);
    {
        char name[160];
        snprintf(name, sizeof name, "%s-final", snap);
        write_ppm(name);
    }
    return 0;
}
