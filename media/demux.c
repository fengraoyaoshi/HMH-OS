/* A network read must not hold up the video clock. Some fragmented MP4
 * files group the entire second of video before its audio. Keep compressed
 * packets, re-interleave the tracks by DTS, then decode in the consumer. */
#include "demux.h"
#include <libavutil/error.h>
#include <pthread.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <unistd.h>

#define PACKETS 512
#define HARD_BYTES (6*1024*1024)
#define BUFFER_MS 1250
typedef struct {
    AVPacket *items[PACKETS];
    int head,count;
    AVRational unit;
} Track;
struct Demux {
    AVFormatContext *fmt;
    Stream *stream;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t space;
    int v,a,exit,stop;
    size_t bytes;
    int64_t lone_since;
    Track video,audio;
};
static int64_t stamp(const AVPacket *p)
{
    return p->dts!=AV_NOPTS_VALUE?p->dts:p->pts;
}
static int buffered(Track *t)
{
    if(t->count<2) return 0;
    int64_t start=stamp(t->items[t->head]);
    int64_t last=stamp(t->items[(t->head+t->count-1)%PACKETS]);
    if(start==AV_NOPTS_VALUE || last==AV_NOPTS_VALUE || start>last ||
       start<INT64_MIN/2 || last>INT64_MAX/2) return t->count>=90;
    return av_rescale_q(last-start,t->unit,(AVRational){1,1000})>=BUFFER_MS;
}
static int hard_limit(Demux *d)
{
    return d->bytes>=HARD_BYTES || d->video.count>=PACKETS || d->audio.count>=PACKETS;
}
static size_t packet_bytes(const AVPacket *packet)
{
    size_t n=packet->size>0?(size_t)packet->size:0;
    for(int i=0;i<packet->side_data_elems;i++) n+=packet->side_data[i].size;
    return n;
}
static void *produce(void *opaque)
{
    Demux *d=opaque;
    int64_t retry=0;
    for(;;) {
        pthread_mutex_lock(&d->lock);
        while(!d->stop && (hard_limit(d) ||
              ((d->v<0 || buffered(&d->video)) && (d->a<0 || buffered(&d->audio)))))
            pthread_cond_wait(&d->space,&d->lock);
        int done=d->stop;
        pthread_mutex_unlock(&d->lock);
        if(done) return NULL;
        AVPacket *packet=av_packet_alloc();
        int rc=packet?av_read_frame(d->fmt,packet):AVERROR(ENOMEM);
        if(rc<0) {
            av_packet_free(&packet);
            if(rc==AVERROR(EAGAIN)) {
                /* A retryable read must not become a permanent end marker. */
                if(!retry) retry=now_ms()+15000;
                if(now_ms()<retry && !stream_interrupted(d->stream)) {
                    usleep(4000);
                    continue;
                }
                rc=AVERROR(ETIMEDOUT);
            }
            pthread_mutex_lock(&d->lock);
            d->exit=rc;
            pthread_mutex_unlock(&d->lock);
            return NULL;
        }
        retry=0;
        Track *t=packet->stream_index==d->v?&d->video:packet->stream_index==d->a?&d->audio:NULL;
        if(!t) {av_packet_free(&packet);continue;}
        pthread_mutex_lock(&d->lock);
        t->items[(t->head+t->count)%PACKETS]=packet;
        t->count++;
        d->bytes+=packet_bytes(packet);
        pthread_mutex_unlock(&d->lock);
    }
}
Demux *demux_begin(AVFormatContext *fmt,Stream *stream,int v,int a)
{
    if(v<0 && a<0) return NULL;
    Demux *d=calloc(1,sizeof *d);
    if(!d) return NULL;
    d->fmt=fmt;d->stream=stream;d->v=v;d->a=a;
    if(v>=0) d->video.unit=fmt->streams[v]->time_base;
    if(a>=0) d->audio.unit=fmt->streams[a]->time_base;
    pthread_mutex_init(&d->lock,NULL);
    pthread_cond_init(&d->space,NULL);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr,1024u*1024u);
    int rc=pthread_create(&d->thread,&attr,produce,d);
    pthread_attr_destroy(&attr);
    if(rc) {
        pthread_cond_destroy(&d->space);pthread_mutex_destroy(&d->lock);
        free(d);
        return NULL;
    }
    return d;
}
int demux_take(Demux *d,AVPacket *packet)
{
    pthread_mutex_lock(&d->lock);
    Track *v=&d->video,*a=&d->audio,*read=NULL;
    int rc=AVERROR(EAGAIN);
    /* Sparse streams may stop carrying one of their declared tracks.
     * Give fragmented media time to interleave, then drain the usable track. */
    if(!!v->count!=!!a->count) {
        if(!d->lone_since) d->lone_since=now_ms();
    } else d->lone_since=0;
    if(v->count && a->count) {
        int64_t vt=stamp(v->items[v->head]),at=stamp(a->items[a->head]);
        if(vt==AV_NOPTS_VALUE || at==AV_NOPTS_VALUE)
            read=v->count>=a->count?v:a;
        else read=av_compare_ts(vt,v->unit,at,a->unit)<=0?v:a;
    } else if(d->exit || hard_limit(d) || d->a<0 || d->v<0 ||
              (d->lone_since && now_ms()-d->lone_since>=650)) {
        if(v->count) read=v;
        else if(a->count) read=a;
        else if(d->exit) rc=d->exit;
    }
    if(read) {
        AVPacket **slot=&read->items[read->head];
        d->bytes-=packet_bytes(*slot);
        av_packet_move_ref(packet,*slot);
        av_packet_free(slot);
        read->head=(read->head+1)%PACKETS;
        read->count--;
        pthread_cond_signal(&d->space);
        rc=0;
    }
    pthread_mutex_unlock(&d->lock);
    return rc;
}
void demux_stop(Demux **ptr)
{
    Demux *d=*ptr;
    if(!d) return;
    pthread_mutex_lock(&d->lock);
    d->stop=1;
    stream_interrupt(d->stream,1);
    pthread_cond_signal(&d->space);
    pthread_mutex_unlock(&d->lock);
    pthread_join(d->thread,NULL);
    stream_interrupt(d->stream,0);
    for(int i=0;i<PACKETS;i++) {
        av_packet_free(&d->audio.items[i]);
        av_packet_free(&d->video.items[i]);
    }
    pthread_cond_destroy(&d->space);
    pthread_mutex_destroy(&d->lock);
    free(d);
    *ptr=NULL;
}
