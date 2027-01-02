/* One live client per registered application, ordered back to front.
 * No per-window framebuffers. The foreground owns keyboard and drag input. */
typedef struct {
    App *app;
    int x,y,w,h,large,minimized,fullscreen;
    unsigned tick_at;
} Window;
static Window windows[MAX_APPS];
static int nwindows,dragging,grab_x,grab_y,title_press;
static void layout_window(void);
static void dock_anchor(App *app);
static int foreground(void)
{
    return nwindows && !windows[nwindows-1].minimized ? nwindows-1 : -1;
}
static int visible_window(int i)
{
    return i>=0 && i<nwindows && !windows[i].minimized &&
           (!windows[i].fullscreen || i==nwindows-1);
}
static int window_index(App *app)
{
    for(int i=0;i<nwindows;i++) if(windows[i].app==app) return i;
    return -1;
}
static int bound_pos(int v,int max) {return v<4?4:v>max?max:v;}
static void window_geometry(Window *p,int i)
{
    int W=g_screen.w,H=g_screen.h-TASKBAR_H;
    int w=W-56,h=H-44;
    int small=!strcmp(p->app->id,"clock") || !strcmp(p->app->id,"calendar");
    if(W>=1100) w=small?W*55/100:W*76/100;
    if(H>=600) h=small?H*70/100:H*83/100;
    if(w>1440) w=1440;
    if(h>950) h=950;
    if(w<320) w=W-8;
    if(h<240) h=H-8;
    p->w=w;p->h=h;
    int dx=W-w-8,dy=H-h-8;
    p->x=4+dx*(i?((i*47+21)%97):32)/100;
    p->y=4+dy*(i?((i*49+21)%97):20)/100;
    if(!i && W<1100 && H<600) {p->x=(W-w)/2;p->y=(H-h)/2;}
}
static void bind_window(int i)
{
    Window *p=&windows[i];
    g_active=p->app;
    g_fullscreen=p->fullscreen;
    if(g_fullscreen || p->large) layout_window();
    else {g_win_x=p->x;g_win_y=p->y;g_win_w=p->w;g_win_h=p->h;}
}
static void bind_front(void)
{
    if(foreground()>=0) bind_window(nwindows-1);
    else {g_active=NULL;g_fullscreen=0;layout_window();}
}
static void change_front(void)
{
    zoom=capture_window=minimizing=pending_media=client_pending=dragging=title_press=0;
    pending_pointer=dock_rows=dock_pending=0;
    g_desk_hover=-1;
    dock_retract();
    bind_front();
    layout_taskbar();
    g_dirty=1;
}
static void focus_window(int i)
{
    if(i<0 || i>=nwindows) return;
    Window selected=windows[i];
    int restore=selected.minimized && !selected.fullscreen;
    selected.minimized=0;
    if(i<nwindows-1) memmove(&windows[i],&windows[i+1],(nwindows-1-i)*sizeof selected);
    windows[nwindows-1]=selected;
    change_front();
    if(restore) {
        g_active=NULL;
        motion_window(1);
        g_active=selected.app;
        if(!g_mouse_down || g_mouse_y<g_screen.h-TASKBAR_H) dock_anchor(g_active);
    }
}
static int window_at(int x,int y)
{
    for(int i=nwindows-1;i>=0;i--) {
        Window *p=&windows[i];
        if(!visible_window(i)) continue;
        int l=p->large?28:p->x,t=p->large?22:p->y;
        int w=p->large?g_screen.w-56:p->w,h=p->large?g_screen.h-TASKBAR_H-44:p->h;
        if(x>=l && y>=t && x<l+w && y<t+h) return i;
    }
    return -1;
}
static void place_drag(int x,int y)
{
    if(!nwindows || !dragging) return;
    Window *p=&windows[nwindows-1];
    p->x=g_win_x=bound_pos(x-grab_x,g_screen.w-p->w-4);
    p->y=g_win_y=bound_pos(y-grab_y,g_screen.h-TASKBAR_H-p->h-4);
    g_dirty=1;
}
/* Minimized entries form a prefix. No app is closed or re-initialized
 * when crossing this boundary, and hidden windows never take hit tests. */
int wm_minimized(const char *id)
{
    int i=id?window_index(app_find(id)):-1;
    return i>=0 && windows[i].minimized;
}
const char *wm_active_id(void) {return g_active?g_active->id:NULL;}
static void dock_anchor(App *app)
{
    layout_taskbar();
    for(int i=0;i<g_ntb;i++) if(g_apps[i]==app) {
        anchor_x=g_tb[i].x+g_tb[i].w/2;
        if(minimizing) anchor_x+=((int)roundf(dock_span.x)-dock_extra_width())/2;
        anchor_y=g_screen.h-TASKBAR_H/2;
        return;
    }
    anchor_x=g_screen.w/2;
    anchor_y=g_screen.h-TASKBAR_H/2;
}
void wm_minimize(void)
{
    if(!g_active || foreground()<0 || background_tick) return;
    Window selected=windows[nwindows-1];
    zoom=capture_window=0;
    if(!g_fullscreen) motion_window(0);
    int fold=zoom;
    selected.minimized=1;
    memmove(windows+1,windows,(nwindows-1)*sizeof selected);
    windows[0]=selected;
    change_front();
    if(fold && !g_fullscreen) {
        zoom=minimizing=1;
        dock_anchor(selected.app);
    }
}
static int browser_client(const App *a)
{
    return !strcmp(a->id,"chromium") || !strcmp(a->id,"web") || !strcmp(a->id,"wave");
}
unsigned gui_tick_period(unsigned frame_ms)
{
    if(gui_fast_tick()) return frame_ms;
    if(software_interactive()) return 33;
    for(int i=0;i<nwindows;i++) {
        App *a=windows[i].app;
        if(a!=g_active && browser_client(a) && (strcmp(a->id,"wave") || wave_busy()))
            return 40;
    }
    return 250;
}
static void tick_background(unsigned now)
{
    int top=foreground();
    if(!nwindows || (top==0 && nwindows==1)) return;
    int covered=g_fullscreen;
    for(int i=0;i<nwindows;i++) {
        Window *p=windows+i;
        App *a=p->app;
        if(i==top || !a->tick) continue;
        int hidden=covered || !visible_window(i);
        /* Frame notifications must always be drained, even while hidden.
         * Background settings and clocks do not need the video rate. */
        unsigned period=!strcmp(a->id,"wave")?0:browser_client(a)?(hidden?100:40):200;
        if(now-p->tick_at<period) continue;
        p->tick_at=now;
        int dirty=g_dirty,media=pending_media,next=next_frame;
        background_tick=1;
        bind_window(i);
        g_dirty=pending_media=next_frame=0;
        a->tick(a,now);
        int refresh=g_dirty || pending_media || a->dirty;
        a->dirty=0;
        g_dirty=dirty || (!hidden && refresh);
        pending_media=media;
        next_frame=next;
        background_tick=0;
    }
    if(top>=0 || !zoom || minimizing) bind_front();
    else {g_active=NULL;g_fullscreen=0;}
}
