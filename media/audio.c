#include "audio.h"
#include "gain.h"
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <libavutil/mem.h>
#include <libavutil/mathematics.h>

static int try_pcm(Audio *a,const char *name)
{
    snd_pcm_t *p=NULL;
    if(snd_pcm_open(&p,name,SND_PCM_STREAM_PLAYBACK,SND_PCM_NONBLOCK)<0) return 0;
    if(snd_pcm_set_params(p,SND_PCM_FORMAT_S16_LE,SND_PCM_ACCESS_RW_INTERLEAVED,
                          2,SAMPLE_RATE,1,130000)<0) {
        snd_pcm_close(p);return 0;
    }
    snd_pcm_sw_params_t *params;
    snd_pcm_sw_params_alloca(&params);
    if(snd_pcm_sw_params_current(p,params)>=0) {
        /* Prime two normal AAC blocks before starting the DMA clock. */
        snd_pcm_sw_params_set_start_threshold(p,params,1920);
        snd_pcm_sw_params(p,params);
    }
    snd_pcm_info_t *info;
    snd_pcm_info_alloca(&info);
    if(!snd_pcm_info(p,info)) {
        int card=snd_pcm_info_get_card(info);
        unsigned device=snd_pcm_info_get_device(info);
        if(card>=0 && card<256 && device<256) a->route=card*256+(int)device+1;
        const char *label=snd_pcm_info_get_name(info);
        snprintf(a->name,sizeof a->name,"%.63s",label?label:name);
    } else snprintf(a->name,sizeof a->name,"%.63s",name);
    a->dev=p;
    return 1;
}
static int open_route(Audio *a,int route)
{
    if(route<1 || route>65536) return 0;
    char name[48];
    snprintf(name,sizeof name,"plughw:%d,%d",(route-1)/256,(route-1)%256);
    if(!try_pcm(a,name)) return 0;
    a->route=route;
    return 1;
}
/* Enumerate playback endpoints instead of guessing device numbers.
 * In particular HDA devices 7, 8 and 9 can be separate HDMI ports. */
static int devices(int route[64])
{
    int card=-1,count=0;
    snd_pcm_info_t *info;
    snd_pcm_info_alloca(&info);
    while(count<64 && snd_card_next(&card)>=0 && card>=0 && card<256) {
        char name[32];
        snprintf(name,sizeof name,"hw:%d",card);
        snd_ctl_t *ctl=NULL;
        if(snd_ctl_open(&ctl,name,SND_CTL_NONBLOCK)<0) continue;
        int dev=-1;
        while(count<64 && !snd_ctl_pcm_next_device(ctl,&dev) && dev>=0 && dev<256) {
            snd_pcm_info_set_device(info,(unsigned)dev);
            snd_pcm_info_set_subdevice(info,0);
            snd_pcm_info_set_stream(info,SND_PCM_STREAM_PLAYBACK);
            if(!snd_ctl_pcm_info(ctl,info)) route[count++]=card*256+dev+1;
        }
        snd_ctl_close(ctl);
    }
    return count;
}
int audio_cycle(Audio *a)
{
#ifdef WAVE_TESTING
    if(getenv("WAVE_TEST_PCM")) return 0;
#endif
    int route[64],count=devices(route),first=0;
    for(int i=0;i<count;i++) if(route[i]==a->route) first=i+1;
    for(int i=0;i<count;i++) {
        int id=route[(first+i)%count];
        if(id==a->route) continue;
        Audio other={0};
        if(!open_route(&other,id)) continue;
        /* A stale HDMI device must never tear down a working route. */
        if(a->dev) {snd_pcm_drop(a->dev);snd_pcm_close(a->dev);}
        a->dev=other.dev;a->route=other.route;
        memcpy(a->name,other.name,sizeof a->name);
        return 1;
    }
    return 0;
}
int audio_open(Audio *a,int preferred)
{
#ifdef WAVE_TESTING
    const char *dev=getenv("WAVE_TEST_PCM");
    if(dev && *dev) return try_pcm(a,dev);
#endif
    return open_route(a,preferred) || try_pcm(a,"default") || audio_cycle(a);
}
int audio_latency(Audio *a)
{
    snd_pcm_sframes_t delay=0;
    if(!a->dev || snd_pcm_delay(a->dev,&delay)<0 || delay<0) return 0;
    if(delay>SAMPLE_RATE) delay=SAMPLE_RATE;
    return (int)delay/(SAMPLE_RATE/1000);
}
static int configure(Audio *a,const AVFrame *frame)
{
    if(frame->sample_rate<4000 || frame->sample_rate>384000 ||
       frame->ch_layout.nb_channels<1 || frame->ch_layout.nb_channels>16) return 0;
    if(a->swr && a->rate==frame->sample_rate && a->format==frame->format &&
       !av_channel_layout_compare(&a->layout,&frame->ch_layout)) return 1;
    swr_free(&a->swr);
    av_channel_layout_uninit(&a->layout);
    a->rate=frame->sample_rate;
    a->format=frame->format;
    AVChannelLayout stereo=AV_CHANNEL_LAYOUT_STEREO;
    if(av_channel_layout_copy(&a->layout,&frame->ch_layout)<0) return 0;
    if(swr_alloc_set_opts2(&a->swr,&stereo,AV_SAMPLE_FMT_S16,SAMPLE_RATE,&a->layout,
                           a->format,a->rate,0,NULL)<0 || swr_init(a->swr)<0) return 0;
    return 1;
}
/* Returns the number of stereo sample frames. A null frame drains the filter. */
int audio_convert(Audio *a,const AVFrame *frame,int volume,int *level)
{
    if(frame && !configure(a,frame)) return -1;
    if(!a->swr) return 0;
    int n=frame?frame->nb_samples:0;
    if(n<0 || n>262144) return -1;
    int need=swr_get_out_samples(a->swr,n);
    if(need<0 || need>524288) return -1;
    if(!need) return 0;
    if(need>a->spaces) {
        int16_t *p=av_realloc(a->pcm,(size_t)need*4);
        if(!p) return -1;
        a->pcm=p;
        a->spaces=need;
    }
    uint8_t *dst=(uint8_t *)a->pcm;
    int count=swr_convert(a->swr,&dst,need,frame?(const uint8_t **)frame->extended_data:NULL,n);
    if(count<0) return -1;
    if(volume<0) volume=0;
    if(volume>100) volume=100;
    *level=pcm_gain(a->pcm,(size_t)count*2,(unsigned)volume);
    return count;
}
void audio_flush(Audio *a)
{
    if(a->dev) {
        snd_pcm_drop(a->dev);
        snd_pcm_prepare(a->dev);
    }
    swr_free(&a->swr);
    av_channel_layout_uninit(&a->layout);
}
void audio_close(Audio *a)
{
    if(a->dev) snd_pcm_close(a->dev);
    swr_free(&a->swr);
    av_channel_layout_uninit(&a->layout);
    av_freep(&a->pcm);
    *a=(Audio){0};
}
