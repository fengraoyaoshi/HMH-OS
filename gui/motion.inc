/* Time-based motion. Keep the app's actual layout fixed while zooming. */
typedef struct { float x, v; } Spring;
static Spring dock_lift[MAX_APPS], desk_lift[N_DESK], menu_lift;
static int animating, zoom, capture_window, anchor_x, anchor_y;
static unsigned *outgoing;
static unsigned last_motion, zoom_start;
static float zoom_from, zoom_to, openness;
static int intro_pending, intro_running;
static unsigned intro_start;
static float reveal[N_DESK];
static unsigned under_cursor[17][12];
static int saved_x, saved_y, saved_w, saved_h;

static int pending_pointer, pending_media, damaged;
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
    return damaged;
}
int gui_cursor_damage(GuiDamage out[2])
{
    return damaged==2?gui_damage_rects(out):0;
}
int gui_animating(void) { return animating || zoom || intro_running || g_dirty || pending_pointer || pending_media; }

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
    shadow_front=NULL;
    free(outgoing); outgoing=NULL;
    saved_w=saved_h=pending_pointer=pending_media=damaged=0;
    zoom=capture_window=animating=intro_running=intro_pending=0;
    memset(dock_lift,0,sizeof dock_lift);
    memset(desk_lift,0,sizeof desk_lift);
    menu_lift=(Spring){0};
    for(int i=0;i<N_DESK;i++) reveal[i]=1;
}

static void motion_window(int opening)
{
    free(outgoing); outgoing=NULL;
    if(!g_backbuf && !g_fullscreen) g_backbuf=malloc((size_t)g_screen.w*g_screen.h*4);
    if(!g_backbuf || g_fullscreen || !g_wall || g_wall_w!=g_screen.w || g_wall_h!=g_screen.h) {
        zoom=capture_window=0;
        return;
    }
    if(opening) {
        if(g_active) {
            size_t bytes=(size_t)g_screen.w*g_screen.h*4;
            outgoing=malloc(bytes);
            if(outgoing) {
                gui_shadow_restore();
                memcpy(outgoing,g_screen.px,bytes);
                for(int i=0;i<saved_h;i++)
                    memcpy(outgoing+(size_t)(saved_y+i)*g_screen.w+saved_x,under_cursor[i],saved_w*4);
            }
        }
        anchor_x=g_mouse_x; anchor_y=g_mouse_y;
        if(!g_cursor_seen) {anchor_x=g_screen.w/2; anchor_y=g_screen.h-TASKBAR_H/2;}
        capture_window=1;
    } else if(!zoom) {
        /* Preserve the last composited frame before the app frees its state. */
        gui_shadow_restore();
        memcpy(g_backbuf,g_screen.px,(size_t)g_screen.w*g_screen.h*4);
        for(int i=0;i<saved_h;i++)
            memcpy(g_backbuf+(size_t)(saved_y+i)*g_screen.w+saved_x,under_cursor[i],saved_w*4);
    } else if(capture_window) { zoom=capture_window=0; return; }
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
    if(!zoom && outgoing) {free(outgoing); outgoing=NULL;}
    animating=0;
    if(g_fullscreen) return;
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
        if(t>=1) {zoom=capture_window=0; free(outgoing); outgoing=NULL;}
    }
    approach(&menu_lift,g_power_menu,dt);
    for(int i=0;i<N_DESK;i++) {
        int hot=!g_active && !g_power_menu && i==g_desk_hover;
        approach(&desk_lift[i],hot?(g_mouse_down?-.85f:1):0,dt);
    }
    for(int i=0;i<g_ntb;i++){
        Button b=g_tb[i];
        float dx=(g_mouse_x-b.x-b.w*.5f)/(b.w+6);
        float dy=(g_mouse_y-b.y-b.h*.5f)/b.h;
        float target=g_cursor_seen && !g_power_menu ? unit(1-fabsf(dy)*1.35f)*bell(dx*1.55f):0;
        approach(&dock_lift[i],target,dt);
    }
}

/* Scale only the window rectangle. Clip the curved corners and the bottom
   edge as the window folds into its launch icon. */
static void motion_blit(void)
{
    float t=openness;
    int sw=g_win_w+6,sh=g_win_h+6;
    if(outgoing) {
        /* Switching from the dock keeps the window in place. */
        int shift=roundf((1-t)*18);
        int amount=roundf(t*255);
        for(int y=g_win_y-3;y<g_win_y-3+sh;y++) {
            size_t off=(size_t)y*g_screen.w+g_win_x-3;
            /* Slide incoming content, never leave a strip of exposed wallpaper. */
            memcpy(g_screen.px+off,outgoing+off,(size_t)shift*4);
            pix_mix(g_screen.px+off+shift,outgoing+off+shift,g_backbuf+off,sw-shift,amount);
        }
        return;
    }
    int w=roundf(42+(sw-42)*t),h=roundf(42+(sh-42)*t);
    int x0=roundf((anchor_x-21)*(1-t)+(g_win_x-3)*t);
    int y0=roundf((anchor_y-21)*(1-t)+(g_win_y-3)*t-32*t*(1-t));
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
        const unsigned *src=g_backbuf+(size_t)(g_win_y-3+y*sh/h)*g_screen.w+g_win_x-3;
        unsigned *dst=g_screen.px+(size_t)sy*g_screen.w;
        for(int x=lo;x<hi;x++){
            unsigned col=src[(x*step)>>32];
            dst[x0+x]=alpha==255?col:blend(dst[x0+x],col,alpha);
        }
    }
}
