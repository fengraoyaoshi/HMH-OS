/* Reproducible animation test, driven through the normal GUI event loop. */
#include "gui.h"
#include <assert.h>
#include <time.h>
/* Fix the visible date, not the monotonic benchmark clock. */
time_t time(time_t *t) { time_t q=1761231230; if(t)*t=q; return q; }
#define W 1024
#define H 640
static unsigned buf[W*H], previous[W*H];
static void emit(int type,int x,int y,unsigned ms)
{
    Event e={.type=type,.x=x,.y=y,.button=1,.now_ms=ms};
    gui_event(&e);
}
int main(void)
{
    Canvas canvas;
    canvas_init(&canvas,buf,W,H);
    gui_init(&canvas);
    set_lang(LANG_ZH);
    gui_intro();
    const int home=W/2-32*g_napps-4,clock=home+72;
    int partial=0;
    long long draw_ns=0;
    for(int i=0;i<206;i++){
        unsigned ms=1000+i*1000/30;
        int x=320;
        if(i>=18 && i<46) {
            x=350+(i-18)*7;
            emit(EV_MOUSE_MOVE,x,596,ms);
        }
        if(i==46) emit(EV_MOUSE_MOVE,clock,596,ms);
        if(i==50) emit(EV_MOUSE_DOWN,clock,596,ms);
        if(i==52) emit(EV_MOUSE_UP,clock,596,ms);
        if(i==67) emit(EV_MOUSE_MOVE,978,37,ms);
        if(i==75) emit(EV_MOUSE_DOWN,978,37,ms);
        if(i==76) emit(EV_MOUSE_UP,978,37,ms);
        if(i==90) emit(EV_MOUSE_MOVE,223,201,ms);
        if(i==94) emit(EV_MOUSE_DOWN,223,201,ms);
        if(i==98) emit(EV_MOUSE_UP,223,201,ms);
        if(i==101) emit(EV_MOUSE_MOVE,home,596,ms);
        if(i==106) emit(EV_MOUSE_DOWN,home,596,ms);
        if(i==108) emit(EV_MOUSE_UP,home,596,ms);
        if(i==124) emit(EV_MOUSE_MOVE,820,260,ms);
        if(i==130) emit(EV_MOUSE_DOWN,820,260,ms);
        if(i==132) emit(EV_MOUSE_UP,820,260,ms);
        if(i%8==0) emit(EV_TICK,0,0,ms);
        if(i>=152 && i<190) emit(EV_MOUSE_MOVE,i==180?1023:680+(i%17)*3,181,ms);
        if(i==190) emit(EV_MOUSE_MOVE,33,18,ms);
        struct timespec a,b;
        clock_gettime(CLOCK_MONOTONIC,&a);
        int drew=gui_frame(ms);
        clock_gettime(CLOCK_MONOTONIC,&b);
        draw_ns+=(long long)(b.tv_sec-a.tv_sec)*1000000000+(b.tv_nsec-a.tv_nsec);
#ifndef OLD_RENDERER
        GuiDamage rects[2];
        int count=drew?gui_damage_rects(rects):0;
        if(count) {
            int pointer=gui_cursor_damage(rects);
            partial+=!!pointer;
            for(int k=0;k<count;k++) {
                GuiDamage m=rects[k];
                assert(m.x>=0 && m.y>=0 && m.w>0 && m.h>0 && m.x+m.w<=W && m.y+m.h<=H);
                if(pointer) assert(m.w<=12 && m.h<=17);
                for(int y=m.y;y<m.y+m.h;y++)
                    memcpy(previous+y*W+m.x,buf+y*W+m.x,m.w*4);
            }
        } else
#endif
        if(drew) memcpy(previous,buf,sizeof buf);
        assert(!memcmp(previous,buf,sizeof buf));
        unsigned hash=0;
        for(int k=0;k<W*H;k++) hash=(hash^buf[k])*16777619u;
        printf("%d %08x\n",i,hash);
    }
#ifndef OLD_RENDERER
    assert(partial>=25);
#endif
    fprintf(stderr,"206 frames, %d cursor-only, %.1f ms drawing\n",partial,draw_ns/1e6);
    assert(!gui_animating());
    return 0;
}
