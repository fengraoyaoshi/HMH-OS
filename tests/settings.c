/* Replay a fixed interaction through the real window manager and Settings.
 * Optional raw frames use the same pixel format as the display backend. */
#include "gui.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <assert.h>
#include <stdint.h>
time_t time(time_t *out) { time_t fixed=1770000001; if(out)*out=fixed;return fixed; }
static void emit(int type,int key,int x,int y,unsigned t)
{
    Event e={.type=type,.key=key,.x=x,.y=y,.button=1,.now_ms=t};
    gui_event(&e);
}
int main(int argc,char **argv)
{
    int w=argc>=3?atoi(argv[1]):1024,h=argc>=3?atoi(argv[2]):640;
    assert(w>=640 && h>=480);
    size_t count=(size_t)w*h;
    unsigned *alloc=calloc(count+128,sizeof(unsigned)),*fb=alloc+64;
    assert(alloc);
    Canvas cv;
    canvas_init(&cv,fb,w,h);
    gui_init(&cv);
    set_lang(LANG_ZH);
    gui_intro();
    int transition_frames=0,settled=0,partial=0;
    for(int i=0;i<246;i++) {
        unsigned ms=1000+i*1000/30;
        if(!i) emit(EV_MOUSE_MOVE,0,w/2,h/2,ms);
        if(i==25) {emit(EV_MOUSE_MOVE,0,w*40/100,h/4,ms);wm_open("settings");}
        if(i==47 || i==49) emit(EV_MOUSE_MOVE,0,w-115,113+(i-47)*2,ms);
        if(i==60 || i==115 || i==150) emit(EV_KEY,K_DOWN,0,0,ms);
        if(i==84 && w==1024 && h==640) {
            emit(EV_MOUSE_MOVE,0,780,226,ms);
            emit(EV_MOUSE_DOWN,0,780,226,ms);
        }
        if(i==87 && w==1024 && h==640) emit(EV_MOUSE_UP,0,780,226,ms);
        if(i==153) emit(EV_KEY,K_UP,0,0,ms);
        if(i==164) emit(EV_KEY,K_END,0,0,ms);
        if(i==181) emit(EV_KEY,'1',0,0,ms);
        if(i==190) emit(EV_KEY,K_HOME,0,0,ms);
        if(i==106 && w==1024 && h==640) {
            emit(EV_MOUSE_MOVE,0,488,308,ms);
            emit(EV_MOUSE_DOWN,0,488,308,ms);
            emit(EV_MOUSE_UP,0,488,308,ms);
        }
        if(i==219) {emit(EV_MOUSE_MOVE,0,w-43,35,ms);wm_close_window();}
        if(i%8==0) emit(EV_TICK,0,0,0,ms);
        int drew=gui_frame(ms);
        if(i>=60 && i<68 && drew) transition_frames++;
        if(i>=73 && i<83 && !drew) settled++;
        GuiDamage damage[2];
        if((i==47 || i==49) && drew && gui_cursor_damage(damage)==2) partial++;
        for(int k=0;k<64;k++) assert(!alloc[k] && !alloc[count+64+k]);
        if(argc>3) assert(fwrite(fb,4,count,stdout)==count);
    }
    fprintf(stderr,"Settings %dx%d: %d transition frames, %d settled, %d cursor-only\n",w,h,transition_frames,settled,partial);
    assert(transition_frames>=6 && settled==10 && partial>=1);
    /* A moving Dock crest must follow the pointer, then stop ticking.
     * Compare its upper contour against the resting desktop. */
    unsigned *rest=malloc(count*sizeof *rest);
    assert(rest);
    memcpy(rest,fb,count*sizeof *rest);
    int y=h-(h>=640?44:31),top=y-(h>=640?33:25);
    int x=w/2;
    emit(EV_MOUSE_MOVE,0,x,y,10000);
    int travel=0;
    for(unsigned t=10000;t<10800;t+=16) {
        int drew=gui_frame(t);
        if(t<10300 && drew) travel++;
        if(t>10600) assert(!drew);
    }
    assert(travel>=6);
    int changed=0;
    for(int j=top-10;j<top-5;j++)
        for(int i=x-8;i<x+8;i++) changed+=fb[j*w+i]!=rest[j*w+i];
    assert(changed>30);
    emit(EV_MOUSE_MOVE,0,w-60,123,10800);
    for(unsigned t=10800;t<11600;t+=16) gui_frame(t);
    assert(!gui_animating());
    for(int j=top-10;j<top-5;j++)
        for(int i=x-8;i<x+8;i++) assert(fb[j*w+i]==rest[j*w+i]);
    free(rest);
    /* Glass is allowed to read the desktop, but only write inside the clip.
     * Exercise an odd origin, a partial span and both sides of a corner. */
    canvas_clip(&cv,13,17,93,55);
    cv.ox=9;
    cv.oy=11;
    for(size_t i=0;i<count;i++) fb[i]=0xffabcdef;
    wm_glass(&cv,-12,-7,104,61,19,0x1d3050,162,GLASS_CARD);
    unsigned center=fb[35*w+56], rim=fb[35*w+100];
    assert(center!=0xffabcdef && rim!=center && rim!=0xffabcdef);
    wm_glass(&cv,71,32,75,45,22,0x101530,191,GLASS_ACTION);
    wm_glass(&cv,-50,-50,6,7,3,0x000000,144,GLASS_CARD);
    wm_flow_glass(&cv,-12,-7,104,61,19,0x1d3050,162,GLASS_CARD,
                  (GlassFlow){54,42,1,15});
    wm_flow_glass(&cv,71,32,75,45,22,0x101530,191,GLASS_ACTION,
                  (GlassFlow){30,28,1,-5});
    wm_flow_glass(&cv,-50,-50,160,150,0,0x090910,155,GLASS_BASE,
                  (GlassFlow){72,44,1,25});
    for(int y=0;y<h;y++) for(int x=0;x<w;x++)
        if(x<13 || y<17 || x>=106 || y>=72) assert(fb[y*w+x]==0xffabcdef);
    for(int k=0;k<64;k++) assert(!alloc[k] && !alloc[count+64+k]);
    free(alloc);
}
