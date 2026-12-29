#include "gui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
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
        {1280,720},{1920,1080},{1920,1200},{2560,1440},{2560,1600},{3440,1440},{3840,2160},{1080,1920}
    };
    for(size_t i=0;i<sizeof sizes/sizeof sizes[0];i++) {
        int pw=sizes[i][0],ph=sizes[i][1];
        for(int mode=0;mode<DISP_PRESETS;mode++) {
            int rw,rh;
            disp_geometry(mode,pw,ph,&rw,&rh);
            assert(rw>0 && rh>0 && rw<=pw && rh<=ph);
            assert(abs(rw*ph-rh*pw)<=ph);
            if(mode==DISP_NATIVE) assert(rw==pw && rh==ph);
            if(mode==DISP_AUTO && pw<3840) assert(rw==pw && rh==ph);
            if(mode==DISP_1440P && pw==2560 && ph==1440)
                assert(rw==2560 && rh==1440);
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
            wm_open("reader");
            for(int t=12000;t<13000;t+=50) {send(EV_TICK,0,0,t);gui_frame(t);}
        }
    }
    puts("PASS: QHD 1:1, 4K Auto, aspect ratios, minute rollover, idle and pointer-only redraws");
    /* Move Reader by its title bar. Rebuild the visible frame strictly from
     * reported damage, including while the pointer crosses the bounds. */
    send(EV_MOUSE_DOWN,320,50,20000);
    assert(gui_frame(20000));
    size_t bytes=(size_t)w*h*4;
    unsigned *copy=malloc(bytes);
    assert(copy);
    memcpy(copy,fb,bytes);
    int path[][2]={{340,62},{610,120},{810,124},{1919,1079},{0,0},{1,1},{320,50}};
    for(int i=0;i<7;i++) {
        unsigned now=20016+16*i;
        send(EV_MOUSE_MOVE,path[i][0],path[i][1],now);
        assert(gui_frame(now));
        GuiDamage box[2];
        assert(gui_damage_rects(box)==2);
        for(int k=0;k<2;k++) {
            GuiDamage b=box[k];
            assert(b.x>=0 && b.y>=0 && b.w>0 && b.h>0 && b.x+b.w<=w && b.y+b.h<=h);
            for(int j=0;j<b.h;j++) {
                size_t off=(size_t)(b.y+j)*w+b.x;
                memcpy(copy+off,fb+off,b.w*4);
            }
        }
        assert(!memcmp(copy,fb,bytes));
    }
    /* A mapped front surface must not touch the shadow. A second drag
     * over the same path must converge with the buffered implementation. */
    unsigned *shadow=malloc(bytes);
    assert(shadow);
    memcpy(shadow,fb,bytes);
    for(int i=0;i<7;i++) {
        unsigned now=20160+16*i;
        send(EV_MOUSE_MOVE,path[i][0],path[i][1],now);
        assert(gui_frame_to(now,copy)==2);
        assert(!memcmp(shadow,fb,bytes));
        if(!i) assert(memcmp(shadow,copy,bytes));
    }
    assert(!memcmp(copy,fb,bytes));
    free(shadow);
    send(EV_MOUSE_UP,320,50,20300);
    assert(gui_frame_to(20300,copy)==1);
    free(copy);
    puts("PASS: title drag, reversal, screen edges and partial presentation");
    free(fb);
}
