/* ============================================================
 *  HMH OS - apps.c : application registry
 *  Each app lives in its own file and exports one App struct.
 * ============================================================ */
#include "gui.h"

extern App app_wave;
extern App app_settings;
extern App app_calendar;
extern App app_clock;
extern App app_files;
extern App app_reader;

App *g_apps[MAX_APPS];
int g_napps;

void apps_register_all(void)
{
    g_napps = 0;
    g_apps[g_napps++] = &app_clock;
    g_apps[g_napps++] = &app_calendar;
    g_apps[g_napps++] = &app_wave;
    g_apps[g_napps++] = &app_files;
    g_apps[g_napps++] = &app_reader;
    g_apps[g_napps++] = &app_settings;
}

App *app_find(const char *id)
{
    for (int i = 0; i < g_napps; i++)
        if (strcmp(g_apps[i]->id, id) == 0) return g_apps[i];
    if (!strcmp(id,"web")) return &app_wave;
    return NULL;
}
