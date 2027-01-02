/* Time-based motion. Keep the app's actual layout fixed while zooming. */
typedef struct { float x, v; } Spring;
static int animating,dock_pending;
static unsigned last_motion;
static Spring dock_x, dock_wave, dock_slide, dock_span;
static int dock_open, dock_press;
static int minimizing;
static void dock_retract(void)
{
    dock_open=0;
    dock_slide=(Spring){0};
}
int wm_dock_visible(void) {return !g_fullscreen || dock_slide.x>.001f;}
static int dock_shift(void)
{
    return g_fullscreen?(int)roundf((TASKBAR_H+12)*(1-unit(dock_slide.x))):0;
}
static int dock_top(void) {return g_screen.h-TASKBAR_H+dock_shift();}
static int dock_target(int y)
{
    return !g_fullscreen || (dock_open && y>=g_screen.h-TASKBAR_H) ||
           (wm_dock_visible() && y>=dock_top());
}
static void edge_motion(int y)
{
    if(!g_fullscreen || g_mouse_down || g_power_menu) return;
    int open=dock_open;
    if(y>=g_screen.h-1) open=1;
    else if(y<g_screen.h-TASKBAR_H-12) open=0;
    if(open!=dock_open) {
        /* Idle time is not animation time. Start at the actual edge event. */
        if(g_now-last_motion>12) last_motion=g_now-8;
        dock_open=open;
        animating=1;
        dock_pending=1;
    }
}
static Spring dock_lift[MAX_APPS], desk_lift[N_DESK], menu_lift, home_lift;
static int zoom, capture_window, anchor_x, anchor_y;
/* A compact source image plus the pixels covered on the previous frame.
 * Both allocations are transient and bounded by the window dimensions. */
static unsigned *transition_under;
static GuiDamage transition_source,transition_prev;
static int transition_ready;
static void transition_clear(void)
{
    free(transition_under);transition_under=NULL;
    free(g_backbuf);g_backbuf=NULL;
    transition_ready=0;
    transition_prev=(GuiDamage){0};
}
static unsigned zoom_start;
static float zoom_from, zoom_to, openness;
static int intro_pending, intro_running;
static unsigned intro_start;
static float reveal[N_DESK];
static unsigned under_cursor[34][24];
static int saved_x, saved_y, saved_w, saved_h;

/* Restore only the strip beneath Dock icons and their tooltips. */
static unsigned *dock_base;
static int dock_rows,scene_spring;
static int pending_pointer, pending_media, client_pending, damaged;
static unsigned desk_pending;
static GuiDamage damage[2];
static const unsigned *shadow_front;
static size_t shadow_lo,shadow_hi;
void gui_shadow_trimmed(const unsigned *front,size_t lo,size_t hi)
{
    shadow_front=front;shadow_lo=lo;shadow_hi=hi;
}
void gui_shadow_restore(void)
{
    if(!shadow_front) return;
    size_t size=(size_t)g_screen.w*g_screen.h*sizeof(unsigned);
    if(shadow_lo<=shadow_hi && shadow_hi<=size) {
        memcpy(g_screen.px,shadow_front,shadow_lo);
        if(size>shadow_hi)
            memcpy((char *)g_screen.px+shadow_hi,(const char *)shadow_front+shadow_hi,size-shadow_hi);
    }
    shadow_front=NULL;
}
void wm_media_changed(void) { pending_media=1; }
int gui_damage_rects(GuiDamage out[2])
{
    if(!damaged) return 0;
    memcpy(out,damage,sizeof damage);
    return damaged==3?2:damaged;
}
int gui_cursor_damage(GuiDamage out[2])
{
    return damaged==2?gui_damage_rects(out):0;
}
int gui_animating(void) { return animating || zoom || intro_running || g_dirty || pending_pointer || pending_media || client_pending; }

/* Analytic damped spring, including velocity on a direction reversal. */
static float approach(Spring *s, float target, float dt)
{
    float d=s->x-target, a=(s->v+23*d)/15;
    float decay=expf(-23*dt), co=cosf(15*dt), si=sinf(15*dt);
    float z=decay*(d*co+a*si);
    s->v=decay*15*(a*co-d*si)-23*z;
    s->x=target+z;
    if(fabsf(z)<.003f && fabsf(s->v)<.07f) {s->v=0; s->x=target;}
    else animating=1;
    return s->x;
}

static void motion_reset(void)
{
    free(dock_base); dock_base=NULL;
    dock_rows=dock_pending=scene_spring=dock_press=minimizing=0;
    desk_pending=0;
    dock_span=(Spring){0};
    dock_retract();
    shadow_front=NULL;
    transition_clear();
    saved_w=saved_h=pending_pointer=pending_media=client_pending=damaged=0;
    zoom=capture_window=animating=intro_running=intro_pending=0;
    memset(dock_lift,0,sizeof dock_lift);
    memset(desk_lift,0,sizeof desk_lift);
    dock_x=dock_wave=menu_lift=home_lift=(Spring){0};
    for(int i=0;i<N_DESK;i++) reveal[i]=1;
}

static void grab_source(int erase_cursor)
{
    GuiDamage b=transition_source;
    for(int j=0;j<b.h;j++) {
        unsigned *line=g_backbuf+(size_t)j*b.w;
        memcpy(line,g_screen.px+(size_t)(b.y+j)*g_screen.w+b.x,(size_t)b.w*4);
        int k=b.y+j-saved_y;
        if(!erase_cursor || (unsigned)k>=(unsigned)saved_h) continue;
        int l=saved_x>b.x?saved_x:b.x;
        int r=saved_x+saved_w<b.x+b.w?saved_x+saved_w:b.x+b.w;
        if(l<r) memcpy(line+(l-b.x),under_cursor[k]+(l-saved_x),(r-l)*4);
    }
}
static void motion_window(int opening)
{
    minimizing=0;
    if(g_fullscreen || !g_wall || g_wall_w!=g_screen.w || g_wall_h!=g_screen.h) {
        zoom=capture_window=0;
        transition_clear();
        return;
    }
    if(!opening && capture_window) {zoom=capture_window=0;transition_clear();return;}
    transition_ready=0;
    if(opening || !zoom) {
        transition_clear();
        GuiDamage b={g_win_x-3,g_win_y-3,g_win_w+6,g_win_h+6};
        if(b.x<0 || b.y<0 || b.w<42 || b.h<42 ||
           b.x+b.w>g_screen.w || b.y+b.h>g_screen.h) {
            zoom=capture_window=0;return;
        }
        size_t pixels=(size_t)b.w*b.h;
        g_backbuf=malloc(pixels*4);
        if(!g_backbuf) {zoom=capture_window=0;return;}
        transition_source=b;
        /* A large maximized window uses the ordinary compositor on
         * small displays, keeping scratch memory under one screen. */
        if(pixels*2<=(size_t)g_screen.w*g_screen.h)
            transition_under=malloc(pixels*4);
    }
    if(opening) {
        anchor_x=g_mouse_x; anchor_y=g_mouse_y;
        if(!g_cursor_seen) {anchor_x=g_screen.w/2; anchor_y=g_screen.h-TASKBAR_H/2;}
        capture_window=1;
    } else if(!zoom) {
        gui_shadow_restore();
        grab_source(1);
    }
    zoom_from=opening?0:(zoom?openness:1);
    zoom_to=opening?1:0;
    zoom_start=g_now;
    zoom=1;
    intro_running=intro_pending=0;
}

static void motion_step(unsigned now)
{
    float dt=fminf(.05f,(now-last_motion)*.001f);
    last_motion=now;
    if(!zoom && g_backbuf) transition_clear();
    animating=0;
    if(!zoom) minimizing=0;
    if(g_fullscreen) {
        approach(&dock_slide,dock_open||g_power_menu?1:0,dt);
        if(!wm_dock_visible() && !dock_open) {
            scene_spring=0;
            return;
        }
    }
    int sliding=animating;
    animating=0;
    if(intro_pending) {intro_pending=0; intro_running=1; intro_start=now;}
    if(intro_running) {
        intro_running=0;
        for(int i=0;i<N_DESK;i++) {
            float t=unit(((float)(now-intro_start)-24*(i%4+i/4))/340);
            reveal[i]=1-(1-t)*(1-t)*(1-t);
            if(t<1) intro_running=1;
        }
    }
    if(zoom) {
        float t=unit((now-zoom_start)/(zoom_to?268.f:212.f));
        /* A short acceleration, followed by a long soft landing. */
        float u=zoom_to ? 1-(1-t)*(1-t)*(1-t)*(1+3*t) : t*t*(3-2*t);
        openness=zoom_from+(zoom_to-zoom_from)*u;
        if(t>=1) {zoom=capture_window=0;transition_clear();}
    }
    approach(&menu_lift,g_power_menu,dt);
    for(int i=0;i<N_DESK;i++) {
        int hot=!g_fullscreen && !g_power_menu && i==g_desk_hover;
        approach(&desk_lift[i],hot?(g_mouse_down?-.85f:1):0,dt);
    }
    scene_spring=animating;
    animating|=sliding;
    float width=dock_extra_width();
    approach(&dock_span,width,dt);
    if(fabsf(dock_span.x-width)<.4f && fabsf(dock_span.v)<10.f) dock_span=(Spring){width,0};
    layout_taskbar();
    /* Follow the pointer independently of the icon springs. On exit the
     * crest collapses where it was, without chasing the cursor off the Dock. */
    int over=g_ntb && g_cursor_seen && !g_power_menu &&
             g_mouse_y>=g_tb[0].y-6 && g_mouse_y<g_tb[0].y+g_tb[0].h+6 &&
             g_mouse_x>=g_home.x-10 && g_mouse_x<g_tb[g_ntb-1].x+g_tb[g_ntb-1].w+10;
    if(over) {
        float target=(float)g_mouse_x/g_screen.w;
        if(!dock_wave.x) dock_x=(Spring){target,0};
        approach(&dock_x,target,dt);
    } else dock_x.v=0;
    approach(&dock_wave,over?(g_mouse_down?.40f:1.f):0.f,dt);
    for(int i=-1;i<g_ntb;i++){
        Button b=i<0?g_home:g_tb[i];
        float dx=(g_mouse_x-b.x-b.w*.5f)/(b.w+6);
        float dy=(g_mouse_y-b.y-b.h*.5f)/b.h;
        float target=g_cursor_seen && !g_power_menu ? unit(1-fabsf(dy)*1.35f)*bell(dx*1.55f):0;
        if(i<0) approach(&home_lift,g_power_menu?.46f:target,dt);
        else approach(&dock_lift[i],target,dt);
    }
}

/* Scale only the window rectangle. Clip the curved corners and the bottom
   edge as the window folds into its launch icon. */
static GuiDamage motion_blit(void)
{
    float t=openness;
    int wx=transition_source.x+3,wy=transition_source.y+3;
    int sw=transition_source.w,sh=transition_source.h;
    int w=roundf(42+(sw-42)*t),h=roundf(42+(sh-42)*t);
    int x0=roundf((anchor_x-21)*(1-t)+(wx-3)*t);
    int y0=roundf((anchor_y-21)*(1-t)+(wy-3)*t-32*t*(1-t));
    int left=x0<0?0:x0,top=y0<0?0:y0;
    int right=x0+w>g_screen.w?g_screen.w:x0+w;
    int bottom=y0+h>g_screen.h?g_screen.h:y0+h;
    GuiDamage b={left,top,right-left,bottom-top};
    if(b.w<=0 || b.h<=0) return (GuiDamage){0};
    if(transition_under) {
        for(int j=0;j<b.h;j++) memcpy(transition_under+(size_t)j*b.w,
            g_screen.px+(size_t)(b.y+j)*g_screen.w+b.x,(size_t)b.w*4);
    }
    int rad=roundf(13+4*t+30*t*(1-t));
    unsigned alpha=(unsigned)(255*unit(t*3));
    unsigned long long step=((unsigned long long)sw<<32)/w;
    for(int y=0;y<h;y++) {
        int sy=y0+y;
        if((unsigned)sy>=(unsigned)g_screen.h) continue;
        int edge=y<h/2?y:h-1-y;
        int inset=edge>=rad?0:rad-(int)sqrtf(rad*rad-(rad-edge)*(rad-edge));
        int lo=inset,hi=w-inset;
        if(lo< -x0) lo=-x0;
        if(hi>g_screen.w-x0) hi=g_screen.w-x0;
        const unsigned *src=g_backbuf+(size_t)(y*sh/h)*sw;
        unsigned *dst=g_screen.px+(size_t)sy*g_screen.w;
        for(int x=lo;x<hi;x++){
            unsigned col=src[(x*step)>>32];
            dst[x0+x]=alpha==255?col:blend(dst[x0+x],col,alpha);
        }
    }
    return b;
}
