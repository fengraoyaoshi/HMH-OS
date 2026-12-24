#include "gui.h"
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
static time_t stamp=1770000001;
time_t time(time_t *out) { if(out)*out=stamp; return stamp; }
static unsigned long long ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000ull+t.tv_nsec;
}
static void send(int type,int x,int y,unsigned ms) {
    Event e={.type=type,.x=x,.y=y,.now_ms=ms};
    gui_event(&e);
}
int main(void) {
    static const int sizes[][2]={
        {640,480},{800,600},{1024,768},{1280,800},{1280,1024},{1366,768},
        {1920,1080},{1920,1200},{2560,1440},{3440,1440},{3840,2160},{1080,1920}
    };
    for(size_t i=0;i<sizeof sizes/sizeof sizes[0];i++) {
        int pw=sizes[i][0],ph=sizes[i][1];
        for(int mode=0;mode<DISP_PRESETS;mode++) {
            int rw,rh;
            disp_geometry(mode,pw,ph,&rw,&rh);
            assert(rw>0 && rh>0 && rw<=pw && rh<=ph);
            assert(abs(rw*ph-rh*pw)<=ph);
            if(mode==DISP_NATIVE) assert(rw==pw && rh==ph);
            if(mode==DISP_AUTO && pw==3840) assert(rw==1920 && rh==1080);
            if(mode==DISP_480P && pw==1280 && ph==800) assert(rw==768 && rh==480);
        }
    }
    Canvas canvas;
    int w=1920,h=1080;
    unsigned *fb=calloc((size_t)w*h,4);
    canvas_init(&canvas,fb,w,h);
    gui_init(&canvas);
    send(EV_MOUSE_MOVE,1600,133,500);
    gui_frame(500);
    /* No forced frame on ticks. The first minute transition must repaint. */
    stamp+=60;
    send(EV_TICK,0,0,750);
    assert(gui_frame(750));
    for(int step=0;step<3;step++) {
        int full=0,partial=0,idle=0;
        unsigned long long worst=0,total=0;
        for(int i=0;i<360;i++) {
            int t=1000+step*6000+i*1000/60;
            unsigned long long a=ns();
            if(!step) send(EV_MOUSE_MOVE,1500+i%180,133+i%120,t);
            if(i%15==0) send(EV_TICK,0,0,t);
            if(!gui_frame(t)) idle++;
            else { GuiDamage rects[2]; if(gui_damage_rects(rects)) partial++; else full++; }
            unsigned long long b=ns()-a;
            if(b>worst) worst=b;
            total+=b;
        }
        printf("step=%d full=%d partial=%d idle=%d slowest=%.3fms total=%.3fms\n",step,full,partial,idle,worst/1.e6,total/1.e6);
        assert(full==0);
        assert(step==0 ? partial==360 : idle==360);
        if(step==1) {
            wm_open("wave");
            for(int t=12000;t<13000;t+=50) {send(EV_TICK,0,0,t);gui_frame(t);}
        }
    }
    puts("PASS: aspect ratios, minute rollover, idle and pointer-only redraws");
    free(fb);
}
