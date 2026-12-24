/* Exercise Wave exactly like the UI does, without a display server. */
#define _GNU_SOURCE
#include "wave_wire.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <poll.h>
#include <assert.h>

static int64_t now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static int probe(const char *arg)
{
    char url[WAVE_URL],error[192]={0};
    WaveJob job={0};
    WaveFrame frame={0};
    int expect_bad=(*arg=='!');
    if(expect_bad) arg++;
    int controls=(*arg=='+');
    if(controls) arg++;
    int page=(*arg=='@');
    if(page) arg++;
    int kind=page?W_PAGE:wave_kind(arg);
    int speed=getenv("WAVE_TEST_SPEED")?atoi(getenv("WAVE_TEST_SPEED")):100;
    if(!wave_address(url,arg) || !wave_start_output(&job,url,kind,960,540,85,-1,0,speed,error)) {
        printf("%s open: %s\n",arg,error);
        return !expect_bad;
    }
    WaveShared *m=job.mem;
    int64_t start=now(),paused=0;
    int stage=0,n=0,check=0,time=0,maxlevel=0,was_seek=0;
    uint32_t mark=1;
    int notified=0;
    if(kind==W_VIDEO) assert(job.notify>=0 && m->notify);
    while(now()-start<30000) {
        if(job.notify>=0) {
            struct pollfd ready={.fd=job.notify,.events=POLLIN};
            if(poll(&ready,1,5)>0 && (ready.revents&POLLIN)) notified++;
        }
        stage=wave_stage(&job);
        int got=wave_take(&job,&frame);
        assert(got>=0);
        if(got) {
            assert(frame.w<=960 && frame.h<=540);
            if(frame.format==WF_BGRA) {
                for(int j=0;j<frame.w*frame.h;j+=651) mark=mark*33+frame.pixels[j];
            } else {
                const uint8_t *pixels=(const uint8_t *)frame.pixels;
                for(int y=0;y<frame.h;y+=8) for(int x=0;x<frame.w;x+=23)
                    mark=mark*33+pixels[y*wave_pitch(frame.w)+x];
            }
            n++;
        }
        int level=m->level;
        if(level>maxlevel) maxlevel=level;
        if(stage==WS_DONE || stage==WS_FAILED) break;
        if(controls) {
            if(!check && m->time_ms>=400) {
                m->pause=1;paused=now();check=1;
            } else if(check==1 && now()-paused>75) {
                time=m->time_ms;check=2;
            } else if(check==2 && now()-paused>350) {
                assert(abs(m->time_ms-time)<25);
                assert(m->tracks&WT_SEEK);
                m->volume=0;
                wave_seek(m,3850);check=3;
            } else if(check==3 && m->time_ms>=3800) {
                assert(m->time_ms<4200);
                assert(m->pause);
                m->pause=0;check=4;was_seek=1;
            } else if(check==4 && m->time_ms>=4100) {
                assert(m->level==0);
                m->volume=85;check=5;
            }
        }
        usleep(2000);
    }
    int elapsed=(int)(now()-start);
    printf("%s: stage=%d kind=%d tracks=%d %dx%d frames=%d/%d drop=%d pcm=%d peak=%d duration=%d time=%d elapsed=%d hash=%08x seek=%d bytes=%d %s\n",
        arg,stage,m->result,m->tracks,frame.w,frame.h,n,m->decoded,m->skipped,m->samples,
        maxlevel,m->duration_ms,m->time_ms,elapsed,mark,was_seek,m->doc_size,m->error);
    fflush(stdout);
    int bad=stage!=WS_DONE || (controls && check!=5);
    int expected=(int)((int64_t)m->duration_ms*100/speed);
    if(kind==W_PAGE) {
        if(m->result==W_PAGE && !m->doc_size) bad=1;
    } else {
        if(kind!=W_AUDIO && !n) bad=1;
        if(kind==W_AUDIO && !m->samples) bad=1;
        if(!controls && kind!=W_IMAGE && m->duration_ms>0 &&
           (elapsed<expected-300 || elapsed>expected+5000)) bad=1;
        if((m->tracks&WT_OUTPUT) && m->samples<1000) bad=1;
        if(strstr(arg,"ripple.mp4") && !controls &&
           (m->decoded!=180 || n<168 || llabs((int64_t)m->samples*speed-28876800)>300000 || maxlevel<5000)) bad=1;
    }
    if(kind==W_VIDEO && n>0 && !notified) bad=1;
    wave_stop(&job);
    wave_clear(&frame);
    return expect_bad?stage!=WS_FAILED:bad;
}
int main(int argc,char **argv)
{
    int bad=0;
    for(int i=1;i<argc;i++) bad+=probe(argv[i]);
    printf("media: %d checked, %d failed\n",argc-1,bad);
    return bad!=0;
}
