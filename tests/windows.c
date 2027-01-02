/* Exercise the actual compositor with instrumented clients. The mock clock
 * requests a frame on every tick to catch hidden-window invalidation leaks. */
#include "gui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned elapsed=1000;
static unsigned *pixels;
static int w,h,started,stopped,ticks,presses,painted;
static int cookie;
static void event(int type,int x,int y,int key,int mods)
{
    Event e={.type=type,.x=x,.y=y,.key=key,.mods=mods,.button=1,.now_ms=++elapsed};
    gui_event(&e);
}
static void key(int code,int mods) {event(EV_KEY,0,0,code,mods);}
static void move(int x,int y) {event(EV_MOUSE_MOVE,x,y,0,0);}
static void click(int x,int y)
{
    move(x,y);
    event(EV_MOUSE_DOWN,x,y,0,0);
    event(EV_MOUSE_UP,x,y,0,0);
}
static int advance_frame(unsigned dt)
{
    elapsed+=dt;
    return gui_frame(elapsed);
}
static void settle(void)
{
    for(int j=0;j<25 && gui_animating();j++) advance_frame(33);
    assert(!gui_animating());
}
static void size(int width,int height,int first)
{
    Canvas c;w=width;h=height;
    unsigned *next=calloc((size_t)w*h,sizeof *next);
    assert(next);
    canvas_init(&c,next,w,h);
    if(first) gui_init(&c);else gui_resize(&c);
    free(pixels);pixels=next;
    settle();
}
static int start(App *a) {started++;a->state=&cookie;return 0;}
static void stop(App *a) {stopped++;a->state=NULL;}
static void paint(App *a,Canvas *c)
{
    assert(a->state==&cookie);
    painted++;
    rect(c,0,0,wm_client_width(),wm_client_height(),0x182838);
}
static void notify(App *a,unsigned now)
{
    assert(now && a->state==&cookie);
    ticks++;
    wm_invalidate();wm_next_frame();wm_media_changed();
}
static void input(App *a,const Event *e)
{
    assert(a->state==&cookie);
    if(e->type==EV_MOUSE_DOWN || e->type==EV_MOUSE_UP) presses++;
}
static void active(const char *id)
{
    if(!id) assert(!wm_active_id());
    else assert(wm_active_id() && !strcmp(id,wm_active_id()));
}
static void edge(void)
{
    assert(wm_fullscreen() && !wm_dock_visible());
    assert(wm_client_width()==w && wm_client_height()==h);
    move(45,120);settle();
    int draws=painted;
    for(int j=0;j<32;j++) {
        GuiDamage patches[2];
        move(100+j*3,170+j);
        assert(advance_frame(10) && gui_cursor_damage(patches)==2);
        assert(patches[0].w<=12 && patches[1].h<=17);
    }
    assert(painted==draws);
    move(w/2,h-2);settle();
    assert(!wm_dock_visible());
    assert(pixels[w*h-1]==0x182838 && pixels[0]==0x182838);
    move(w/2,h-1);advance_frame(8);
    assert(gui_animating());
    int partial=0;
    for(int i=0;i<30 && gui_animating();i++) {
        GuiDamage q[2];
        if(advance_frame(16) && gui_damage_rects(q)) partial++;
    }
    assert(wm_dock_visible() && !gui_animating() && partial>=3);
    int count=0;
    for(int y=h-50;y<h-16;y++) for(int x=w/2-65;x<w/2+65;x++)
        count+=pixels[y*w+x]!=0x182838;
    assert(count>1500);
    int before=presses;
    click(w/2,h-1);settle();
    assert(presses==before);
    move(18,h/2);settle();
    assert(!wm_dock_visible() && wm_fullscreen());
    for(int i=w*(h-92);i<w*h;i++) assert(pixels[i]==0x182838);
}
int main(void)
{
    size(1024,640,1);
#ifndef HMH_WAVE
    assert(!app_find("wave") && !app_find("web"));
#endif
    App *a=app_find("clock");
    a->init=start;a->close=stop;a->tick=notify;a->draw=paint;a->event=input;
    wm_open("clock");settle();active("clock");
    click(951,37);settle();edge();
    /* The first slot is the H. It stays separate from the pinned apps,
     * including when the background shelf extends and in fullscreen. */
    int home=w/2-32*g_napps-4,clock=home+72;
    move(480,h-1);settle();click(34,h-44);settle();
    assert(wm_fullscreen());
    int saved=presses;
    click(home,h-44);settle();
    assert(wm_fullscreen());
    click(home+34,h-132);settle();
    assert(!wm_fullscreen() && presses==saved);
    click(home,h-44);settle();
    click(500,130);settle();
    assert(presses==saved);
    click(home,h-44);settle();
    key(K_ESC,0);settle();active("clock");
    click(500,130);settle();
    assert(presses==saved+2);
    move(490,h-44);settle();
    click(925,37);settle();active(NULL);
    assert(wm_minimized("clock") && !stopped);
    int count=painted;
    elapsed+=300;event(EV_TICK,0,0,0,0);
    assert(ticks>0 && !gui_animating() && painted==count);
    /* One task occupies a 132 px slot after the pinned icons. */
    click(home-73,h-44);settle();active(NULL);
    click(home-73+95,h-132);settle();active(NULL);
    click(w/2+32*g_napps+36,h-44);settle();active("clock");
    assert(!wm_minimized("clock") && started==1);
    click(clock,h-44);settle();active(NULL);
    assert(wm_minimized("clock"));
    click(clock-73,h-44);settle();active("clock");
    assert(!wm_minimized("clock") && started==1 && !stopped);
    wm_open("calendar");settle();
    key(K_F11,0);settle();active("calendar");
    int t=ticks;
    elapsed+=300;event(EV_TICK,0,0,0,0);
    assert(ticks>t && wm_fullscreen() && !gui_animating());
    key(K_TAB,MOD_ALT);settle();active("clock");
    assert(!wm_fullscreen());
    key('m',MOD_ALT);settle();active("calendar");
    assert(wm_fullscreen() && wm_minimized("clock"));
    key(K_F9,MOD_ALT);settle();active(NULL);
    assert(!wm_fullscreen() && wm_minimized("calendar"));
    wm_open("clock");settle();
    key(K_F11,0);settle();edge();
    size(640,480,0);edge();
    size(2560,1440,0);edge();
    key(K_ESC,0);settle();assert(!wm_fullscreen());
    key(K_F4,MOD_ALT);settle();active(NULL);
    assert(started==1 && stopped==1);
    key(K_TAB,MOD_ALT);settle();active("calendar");
    assert(wm_fullscreen());wm_close_window();settle();active(NULL);
    puts("PASS: Dock power, fullscreen menu exit, minimize/restore, task switch, hidden ticks, cursor patches and edge reveal at 640x480, 1024x640, 2560x1440");
    free(pixels);
    return 0;
}
