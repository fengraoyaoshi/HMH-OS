/* One owner per slot, including across stalls, seek and the old 32-bit wrap. */
#define _GNU_SOURCE
#include "wave_wire.h"
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <sched.h>
#include <string.h>
#include <sys/mman.h>

enum { FRAMES=8192, WORDS=23*19 };
static WaveShared *create(int eco)
{
    WaveShared *m=mmap(NULL,sizeof *m,PROT_READ|PROT_WRITE,
                        MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(m!=MAP_FAILED);
    m->kind=W_VIDEO;m->eco=eco;
    atomic_init(&m->published,UINT32_MAX-12u);
    atomic_init(&m->consumed,UINT32_MAX-12u);
    atomic_init(&m->seek_epoch,0);
    atomic_init(&m->stage,WS_PLAYING);
    return m;
}
static void *producer(void *opaque)
{
    WaveShared *m=opaque;
    unsigned slots=wave_slots(m);
    for(unsigned i=1;i<=FRAMES;i++) {
        uint64_t pub=m->published;
        while(pub-m->consumed>=slots) sched_yield();
        unsigned k=pub%slots;
        m->frame[k].epoch=0;
        m->frame[k].w=23;m->frame[k].h=19;
        m->frame[k].pts=i;
        for(unsigned j=0;j<WORDS;j++) m->data.pixels[k][j]=i*WORDS+j;
        m->published=pub+1;
    }
    m->stage=WS_DONE;
    return NULL;
}
static void check(int eco)
{
    WaveShared *m=create(eco);
    WaveJob job={.mem=m,.notify=-1};
    WaveFrame frame={0};
    pthread_t worker;
    assert(!pthread_create(&worker,NULL,producer,m));
    for(unsigned i=1;i<=FRAMES;i++) {
        int got;
        while(!(got=wave_borrow(&job,&frame))) sched_yield();
        assert(got==1 && frame.borrowed && (unsigned)frame.pts==i);
        if(!(i%5)) sched_yield();
        for(unsigned j=0;j<WORDS;j++) assert(frame.pixels[j]==i*WORDS+j);
    }
    assert(!pthread_join(worker,NULL));
    assert(wave_stage(&job)==WS_DONE && !wave_borrow(&job,&frame));
    assert(wave_retain(&frame) && !frame.borrowed);
    wave_seek(m,1400);
    assert(m->consumed==m->published && m->seek_ms==1400);
    /* A late pre-seek publish is discarded and the paused preview survives. */
    unsigned slot=m->published%wave_slots(m);
    m->frame[slot].epoch=m->seek_epoch-1;
    m->published++;
    assert(!wave_borrow(&job,&frame) && m->published==m->consumed);
    assert(frame.pixels[0]==FRAMES*WORDS);
    slot=m->published%wave_slots(m);
    m->frame[slot].epoch=m->seek_epoch;
    m->frame[slot].w=WAVE_W+1;
    m->published++;
    assert(wave_borrow(&job,&frame)<0 && !frame.borrowed);
    m->frame[slot].w=23;m->frame[slot].h=19;
    m->frame[slot].format=WF_YUV709+1;
    assert(wave_borrow(&job,&frame)<0);
    m->frame[slot].format=WF_YUV709;
    assert(wave_borrow(&job,&frame)==1 && frame.borrowed);
    wave_clear(&frame);
    wave_seek(m,0);
    m->published=m->consumed+wave_slots(m)+1;
    assert(wave_take(&job,&frame)<0);
    wave_stop(&job);
}
static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (double)ts.tv_sec*1000+ts.tv_nsec*1e-6;
}
/* Measure the consumer-side hand-off only. Pre-fill slots and spot-check
 * each output. Decoder, scaling and scanout are separate measurements. */
static void bench(int borrow,int eco)
{
    WaveShared *m=create(eco);
    WaveJob job={.mem=m,.notify=-1};
    WaveFrame frame={0};
    int w=1280,h=720;
    size_t len=wave_payload(w,h,WF_YUV709);
    unsigned slots=wave_slots(m);
    for(unsigned k=0;k<slots;k++) {
        m->frame[k].w=w;m->frame[k].h=h;m->frame[k].format=WF_YUV709;
        memset(m->data.pixels[k],55+k,len);
    }
    unsigned checksum=0;
    double t=now();
    for(int i=0;i<600;i++) {
        uint64_t pub=m->published;
        unsigned k=pub%slots;
        m->frame[k].pts=i;m->published=pub+1;
        int got=borrow?wave_borrow(&job,&frame):wave_take(&job,&frame);
        assert(got==1 && frame.pts==i);
        const unsigned char *pixel=(const unsigned char*)frame.pixels;
        assert(pixel[len-1]==55+k);
        checksum+=pixel[len-1];
    }
    double elapsed=now()-t;
    printf("600 YUV420 frame transfers (1280x720) %s slots=%u  %.3f ms  frame payload bytes=%zu  check=%u\n",
           borrow?"borrow":"copy",slots,elapsed,(slots+!borrow)*len,checksum);
    wave_clear(&frame);
    wave_stop(&job);
}
int main(int argc,char **argv)
{
    check(0);check(1);
    puts("PASS: 16384 shared frames, 2/3 slots, stale epochs, size and format checks");
    if(argc>1 && !strcmp(argv[1],"--bench")) {
        bench(0,1);bench(1,1);bench(1,0);
    }
    return 0;
}
