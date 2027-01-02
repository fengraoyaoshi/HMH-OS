/* ============================================================
 *  gui-desktop.inc - desktop icons (included by gui.c)
 * ============================================================ */

static void disc(Canvas *c, int cx, int cy, int r, unsigned int col)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y <= r * r) px(c, cx + x, cy + y, col);
}

static void ring(Canvas *c, int cx, int cy, int r, int thick, unsigned int col)
{
    int ro = r + thick, ri = r - thick;
    if (ri < 0) ri = 0;
    for (int y = -ro; y <= ro; y++)
        for (int x = -ro; x <= ro; x++) {
            int d2 = x * x + y * y;
            if (d2 <= ro * ro && d2 >= ri * ri) px(c, cx + x, cy + y, col);
        }
}

enum DesktopIcon {
    TILE_CLOCK, TILE_CALENDAR,
#ifdef HMH_WAVE
    TILE_WEB,
#endif
    TILE_FILES,
    TILE_READER, TILE_MANUAL, TILE_SETTINGS, TILE_APPS, TILE_DOWNLOADS, TILE_README, TILE_COUNT,
    /* The H glyph belongs to the Dock, never to the desktop grid. */
    TILE_POWER=TILE_COUNT, ICON_COUNT
};

static const DesktopItem g_desk_items[TILE_COUNT] = {
    [TILE_CLOCK] = { "Clock",    "clock",    ICON_APP,    RGB(0, 190, 220) },
    [TILE_CALENDAR] = { "Calendar", "calendar", ICON_APP,    RGB(190, 120, 240) },
#ifdef HMH_WAVE
    [TILE_WEB] = { "Wave",     "wave",      ICON_APP,    RGB(70, 150, 240) },
#endif
    [TILE_FILES] = { "Files",    "files",    ICON_FOLDER, RGB(240, 200, 90) },
    [TILE_READER] = { "Reader",   "reader",   ICON_APP,    RGB(110, 170, 255) },
    [TILE_README] = { "readme.txt", "reader", ICON_DOC, RGB(60,178,193), "/usr/share/hmh/readme.txt" },
    [TILE_MANUAL] = { "Manual",   "reader",   ICON_DOC,    RGB(110, 170, 255), "/usr/share/hmh/manual.txt" },
    [TILE_SETTINGS] = { "Settings", "settings", ICON_APP,    RGB(240, 180, 60) },
    [TILE_DOWNLOADS] = { "Downloads", "downloads", ICON_APP, RGB(18,185,150) },
    [TILE_APPS] = { "Apps",     "apps",     ICON_APP, RGB(123,97,241) },
};
#define N_DESK ((int)(sizeof g_desk_items / sizeof g_desk_items[0]))

int desktop_item_count(void) { return N_DESK; }

const DesktopItem *desktop_item(int i)
{
    if (i < 0 || i >= N_DESK) return 0;
    return &g_desk_items[i];
}

void icon_draw(Canvas *c, int x, int y, int s, int kind, unsigned int color)
{
    unsigned int ink = RGB(14, 18, 26);

    if (kind == ICON_DOC) {
        /* a sheet of paper with a folded corner and a few text lines */
        int w = s * 64 / 100, h = s * 76 / 100;
        int x0 = x + (s - w) / 2, y0 = y + (s - h) / 2;
        int fold = w / 4;
        rect_round(c, x0, y0, w, h, 3, RGB(246, 248, 252));
        rect_round(c, x0 + w - fold, y0, fold, fold, 2, RGB(198, 206, 220));
        rect(c, x0 + 2, y0 + 2, w - 4, s / 10, color);
        for (int r = 0; r < 4; r++) {
            int lw = (r == 3) ? w / 2 : w - w / 5;
            rect(c, x0 + w / 10, y0 + h / 3 + r * (h / 9), lw, 2, RGB(132, 142, 158));
        }
        return;
    }

    if (kind == ICON_FOLDER) {
        int tabw = s * 44 / 100, tabh = s / 7;
        rect_round(c, x, y + s / 8, tabw, tabh + s / 8, 3, RGB(206, 152, 38));
        rect_round(c, x, y + tabh + s / 8, s, s - tabh - s / 8, s / 12, RGB(244, 196, 70));
        rect(c, x + 3, y + tabh + s / 8, s - 6, 3, RGB(252, 228, 152));
        return;
    }

    rect_round(c, x, y, s, s, s / 5, color);
    int cx = x + s / 2, cy = y + s / 2;

    if (color == RGB(0, 190, 220)) {                 /* clock */
        int r = s * 27 / 100;
        ring(c, cx, cy, r, s / 26 > 0 ? s / 26 : 1, ink);
        line(c, cx, cy, cx, cy - r + 2, ink);
        line(c, cx, cy, cx + r / 2, cy + r / 3, ink);
        disc(c, cx, cy, (s / 26) + 1, ink);
    } else if (color == RGB(190, 120, 240)) {        /* calendar */
        int w = s * 62 / 100, h = s * 56 / 100;
        rect_round(c, cx - w / 2, cy - h / 2 + s / 12, w, h, 3, RGB(250, 250, 252));
        rect(c, cx - w / 2, cy - h / 2 + s / 12, w, h / 5, color);
        for (int r = 0; r < 2; r++)
            for (int q = 0; q < 3; q++)
                rect(c, cx - w / 2 + 5 + q * (w - 10) / 3, cy - h / 2 + s / 12 + h / 3 + r * (h / 4),
                     3, 3, ink);
        rect(c, cx - w / 6, cy - h / 2 + s / 24, 2, s / 10, ink);
        rect(c, cx + w / 6, cy - h / 2 + s / 24, 2, s / 10, ink);
    } else if (color == RGB(240, 180, 60)) {         /* settings: gear */
        int r = s * 22 / 100;
        for (int a = 0; a < 8; a++) {
            int ang = a * 45;
            int dx = (int)((r + s / 7) * ((ang == 0 || ang == 315 || ang == 45) ? 1.0 :
                          (ang == 135 || ang == 180 || ang == 225) ? -1.0 : 0.0));
            int dy = (int)((r + s / 7) * ((ang == 45 || ang == 90 || ang == 135) ? 1.0 :
                          (ang == 225 || ang == 270 || ang == 315) ? -1.0 : 0.0));
            if (a == 45 || a == 135) { dx = (r + s / 8); dy = (r + s / 8) * (a == 45 ? 1 : -1); }
            if (a == 225 || a == 315) { dx = -(r + s / 8); dy = (r + s / 8) * (a == 225 ? 1 : -1); }
            if (a == 0) { dx = r + s / 8; dy = 0; }
            if (a == 90) { dx = 0; dy = r + s / 8; }
            if (a == 180) { dx = -(r + s / 8); dy = 0; }
            if (a == 270) { dx = 0; dy = -(r + s / 8); }
            rect_round(c, cx + dx - s / 18, cy + dy - s / 18, s / 9, s / 9, 2, ink);
        }
        ring(c, cx, cy, r, s / 14, ink);
    } else {                                          /* generic */
        ring(c, cx, cy, s / 5, s / 16, ink);
        disc(c, cx, cy, s / 14, ink);
    }
}

/* ---------------------------------------------------------------- */
/* desktop drawing + hit testing                                     */
/* ---------------------------------------------------------------- */
static int g_desk_sel = -1, g_desk_hover = -1;
static unsigned g_desk_last_click;
static int g_desk_last_idx = -1;

#include "liquid.inc"
#include "motion.inc"

static int grid_step(void)
{
    int h=(g_screen.h-TASKBAR_H-36)/3;
    int w=g_screen.w/(g_screen.w>=760?8:5);
    if(h>w) h=w;
    /* Keep the hover spring within the 112 px tile cache. */
    return h>184?184:h;
}
static void desk_cell(int idx, int *cx, int *cy, int *cw, int *ch)
{
    int step=grid_step();
    int mid=g_screen.w>=760?g_screen.w*28/100:g_screen.w/2;
    *cw=*ch=step;
    int columns=N_DESK==9?3:4, rows=(N_DESK+columns-1)/columns;
    *cx=mid-columns*step/2+(idx%columns)*step;
    *cy=(g_screen.h-TASKBAR_H-rows*step)/2+(idx/columns)*step;
}

static void draw_desktop_icons(void)
{
    static const char *zh[TILE_COUNT]={
        [TILE_CLOCK]="时钟", [TILE_CALENDAR]="日历",
#ifdef HMH_WAVE
        [TILE_WEB]="网页",
#endif
        [TILE_FILES]="文件",
        [TILE_READER]="阅读", [TILE_README]="readme.txt", [TILE_MANUAL]="手册", [TILE_SETTINGS]="设置", [TILE_APPS]="应用"
    };
    for(int i=0;i<N_DESK;i++){
        int x,y,w,h;
        desk_cell(i,&x,&y,&w,&h);
        if(x+w+28<=g_screen.cx0 || x-28>=g_screen.cx1 ||
           y+h+32<=g_screen.cy0 || y-20>=g_screen.cy1) continue;
        int hot=i==g_desk_hover || i==g_desk_sel;
        float lift=desk_lift[i].x, show=intro_running?reveal[i]:1;
        if(show<=0) continue;
        float opacity=show;
        if(opacity<=0) continue;
        int size=roundf((w*.55f+lift*7)*(.72f+.28f*show)), label=w>=170?20:w>=130?17:w>=86?15:12;
        int top=y+(h-size-label-9)/2+roundf(28*(1-show)-lift*3);
        if(hot) {
            float t=unit(lift);
            float power=4*t*(1-t);
            GlassFlow sweep={w*(t-.1f),w*.34f,power,5*power};
            lens_flow(x+w/10,y+2,w-w/5,h-4,w*.16f,0,sweep);
        }
        int left=x+(w-size)/2;
        tile(i,left,top,size,hot?1:0);
        if(show>.15f && lang()==LANG_ZH && (i==TILE_DOWNLOADS || i==TILE_APPS))
            ui_label(&g_screen,x+w/2-label,top+size+5,label*3,i==TILE_APPS?"应用":"下载",C_WHITE,label,W_BOLD);
        else if(show>.15f) shell_text(x+w/2,top+size+label+6,lang()==LANG_ZH?zh[i]:g_desk_items[i].label,label,0);
        if(opacity<1 && g_wall) {
            int bottom=y+h+30<g_screen.h?y+h+30:g_screen.h;
            for(int j=y;j<bottom;j++) for(int k=x;k<x+w;k++) {
                size_t pos=(size_t)j*g_screen.w+k;
                g_screen.px[pos]=mix_rgb(wall_color(k,j),g_screen.px[pos],opacity);
            }
        }
    }
    if(g_screen.w>=760 && g_screen.cx1>g_screen.w*72/100-grid_step()*2-32) {
        int yy,mo,dd,hh,mm,ss,wd;
        sys_now(&yy,&mo,&dd,&hh,&mm,&ss,&wd);
        static const char *days[]={"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
        static const char *months[]={"January","February","March","April","May","June","July","August","September","October","November","December"};
        static const char *week[]={"日","一","二","三","四","五","六"};
        int cx=g_screen.w*72/100, cy=(g_screen.h-TASKBAR_H)/2;
        int size=grid_step();
        char buf[96];
        snprintf(buf,sizeof buf,"%02d:%02d",hh,mm);
        shell_text(cx,cy+size/4,buf,size,1);
        if(lang()==LANG_ZH) snprintf(buf,sizeof buf,"%d月%d日  星期%s",mo,dd,week[wd%7]);
        else snprintf(buf,sizeof buf,"%s, %s %d",days[wd%7],months[(mo+11)%12],dd);
        shell_text(cx,cy+size/4+size/4+4,buf,size>=130?23:17,0);
    }
}

static int desk_hit(int x, int y, int *idx_out)
{
    for (int i = 0; i < N_DESK; i++) {
        int cx, cy, cw, ch;
        desk_cell(i, &cx, &cy, &cw, &ch);
        if (x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
            if (idx_out) *idx_out = i;
            return 1;
        }
    }
    return 0;
}

static void desk_open(int idx)
{
    const DesktopItem *it = &g_desk_items[idx];
    if (it->arg && it->arg[0]) {
        wm_open_arg(it->app_id, it->arg);      /* e.g. Reader opening the manual */
        return;
    }
    if (!strcmp(it->app_id, "files"))
        wm_open_arg("files", "/data/Documents");
    else
        wm_open(it->app_id);
}
