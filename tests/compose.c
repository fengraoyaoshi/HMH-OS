/* A fixed-time, 2K desktop replay. Reconstruct what a partial presenter
 * would display and compare it with every pixel of the RAM canvas.
 * Timing covers compositing only. The digest is collected afterwards. */
#include "gui.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W 2560
#define H 1440
static unsigned canvas[W*H],displayed[W*H];
static unsigned ms=1000,seq;
static uint64_t costs[512],area;
static int frames,full,verify;
static const char *phase;
time_t time(time_t *out)
{
    time_t fixed=1770000001;
    if(out) *out=fixed;
    return fixed;
}
static uint64_t stamp(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
}
static void send(int type,int x,int y)
{
    Event e={.type=type,.x=x,.y=y,.button=1,.now_ms=ms};
    gui_event(&e);
}
static void paint(void)
{
    if(ms%250==0) send(EV_TICK,0,0);
    uint64_t start=stamp();
    int drew=gui_frame(ms);
    uint64_t elapsed=stamp()-start;
    if(drew) {
        assert(frames<512);
        costs[frames++]=elapsed;
        GuiDamage boxes[2];
        int n=gui_damage_rects(boxes);
        if(!n) {
            full++;
            area+=W*H;
            if(verify) memcpy(displayed,canvas,sizeof canvas);
        }
        for(int i=0;i<n;i++) {
            GuiDamage b=boxes[i];
            assert(b.x>=0 && b.y>=0 && b.w>0 && b.h>0 && b.x+b.w<=W && b.y+b.h<=H);
            area+=(uint64_t)b.w*b.h;
            if(verify) for(int y=b.y;y<b.y+b.h;y++) {
                size_t off=(size_t)y*W+b.x;
                memcpy(displayed+off,canvas+off,b.w*4);
            }
        }
        if(verify && memcmp(canvas,displayed,sizeof canvas)) {
            int pos=0;
            while(canvas[pos]==displayed[pos]) pos++;
            fprintf(stderr,"%s stale at step %u pixel %d,%d, %d clips\n",phase,seq,pos%W,pos/W,n);
            abort();
        }
    }
    if(verify) {
        uint64_t hash=0;
        /* Visit the entire image every fifth sample. */
        int step=seq%5?253:1;
        for(int k=0;k<W*H;k+=step) hash=(hash<<9|hash>>55)^canvas[k];
        printf("%s %u %016llx\n",phase,seq,(unsigned long long)hash);
    }
    seq++;ms+=10;
}
static int cmp(const void *a,const void *b)
{
    uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;
    return (x>y)-(x<y);
}
static void begin(const char *s) {frames=full=0;area=0;phase=s;}
static void report(void)
{
    uint64_t sum=0;
    assert(frames);
    for(int i=0;i<frames;i++) sum+=costs[i];
    qsort(costs,frames,sizeof *costs,cmp);
    fprintf(stderr,"%-12s frames=%d full=%d area=%.2f%% time=%.2fms median=%.3fms p95=%.3fms\n",
        phase,frames,full,100.*area/(W*H*frames),sum/1.e6,costs[frames/2]/1.e6,costs[frames*95/100]/1.e6);
}
static void advance(int n) {while(n--) paint();}
int main(int argc,char **argv)
{
    verify=argc>1 && !strcmp(argv[1],"--verify");
    Canvas c;
    canvas_init(&c,canvas,W,H);gui_init(&c);set_lang(LANG_ZH);
    begin("init");paint();
    begin("icons");
    for(int i=0;i<100;i++) {
        send(EV_MOUSE_MOVE,706+(int)(307*sin(i*.105)),675+(int)(139*cos(i*.13)));
        paint();
    }
    send(EV_MOUSE_MOVE,1960,800);advance(45);report();
    begin("dock");
    for(int i=0;i<100;i++) {
        send(EV_MOUSE_MOVE,1280+(int)(174*sin(i*.1)),1396);paint();
    }
    send(EV_MOUSE_MOVE,1900,920);advance(45);report();
    begin("windows");
    wm_open("clock");advance(50);
    wm_open("calendar");advance(55);report();
    begin("switch");
    for(int i=0;i<2;i++) {
        wm_minimize();advance(48);
        wm_open("calendar");advance(55);
    }
    report();
    begin("grab");
    /* Exercise the same pickup with an invalidated foreground surface. */
    if(argc>2 && !strcmp(argv[2],"--redraw-grab")) wm_invalidate();
    send(EV_MOUSE_DOWN,900,295);paint();
    assert(gui_dragging());report();
    begin("drag");
    for(int i=0;i<100;i++) {
        send(EV_MOUSE_MOVE,900+(int)(310*sin(i*.11)),295-(int)(91*(1-cos(i*.13))));
        paint();
    }
    send(EV_MOUSE_UP,910,295);advance(30);report();
    begin("prefs-init");
    wm_open("settings");advance(55);
    begin("prefs");
    for(int k=0;k<2;k++) {
        Event key={.type=EV_KEY,.key=k?K_UP:K_DOWN,.now_ms=ms};
        gui_event(&key);advance(36);
    }
    report();
    begin("cleanup");
    wm_close_window();advance(52);
    wm_close_window();advance(52);
    wm_close_window();advance(52);
    assert(!wm_active_id());
    fprintf(stderr,"PASS: %u compositor samples%s\n",seq,verify?", damage replay exact":"");
    return 0;
}
