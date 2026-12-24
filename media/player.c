/* Packet scheduling, A/V clock, seeking and presentation for HMH Wave.
 * FFmpeg supplies demuxing, codecs, conversion and resampling. No player
 * binary, server, display toolkit, JavaScript engine or browser framework. */
#define _GNU_SOURCE
#include "stream.h"
#include "audio.h"
#include "play_clock.h"
#include "tempo.h"
#include "orient.h"
#include "demux.h"
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/mem.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/sysinfo.h>
#include <string.h>

#define QUEUE 5
#define LIMIT_MS (INT_MAX/2)
typedef struct { AVFrame *frame; int pts; } Pending;
typedef struct {
    WaveShared *m;
    Stream *input,*side;
    AVFormatContext *fmt,*audio_fmt;
    Demux *reader,*audio_reader;
    AVPacket *next_video,*next_audio;
    int video_state,audio_state;
    int64_t audio_origin,starved;
    AVRational v_unit,a_unit;
    AVCodecContext *vc,*ac;
    AVFrame *frame;
    AVPacket *packet;
    struct SwsContext *sws;
    Audio audio;
    Tempo *tempo;
    int speed,anchor_ms,tempo_origin,peak;
    uint8_t *rotated;
    unsigned capacity;
    int orientation;
    Pending q[QUEUE];
    int v,a,head,count,image,shown,preview,low_ram;
    int vnext,anext,cut,started,last,rate_ms;
    int64_t origin,base;
    unsigned epoch;
} Player;
static const AVRational ms_unit={1,1000};
static int interrupted(void *p) { return stream_interrupted((Stream *)p); }
static int64_t to_ms(int64_t v,AVRational unit) { return av_rescale_q(v,unit,ms_unit); }
static int clamp_time(int64_t ms)
{
    if(ms<0) return 0;
    if(ms>LIMIT_MS) return LIMIT_MS;
    return (int)ms;
}
static int timestamp(Player *p,AVFrame *frame,int video,int fallback)
{
    int64_t v=frame->best_effort_timestamp;
    if(v==AV_NOPTS_VALUE) return fallback;
    int64_t t=to_ms(v,video?p->v_unit:p->a_unit);
    int64_t origin=video?p->origin:p->audio_origin;
    if(t< -LIMIT_MS || t>LIMIT_MS || t<origin-LIMIT_MS) return fallback;
    return clamp_time(t-origin);
}
static int fits(WaveShared *m,const AVCodecParameters *par)
{
    if(par->codec_type!=AVMEDIA_TYPE_VIDEO || par->width<=0 || par->height<=0) return 1;
    if((int64_t)par->width*par->height<=stream_pixel_limit()) return 1;
    return fail(m,"Not enough memory for %dx%d. Try a smaller source",par->width,par->height);
}
static AVCodecContext *decoder(Player *p,AVFormatContext *fmt,int index)
{
    if(index<0) return NULL;
    AVStream *track=fmt->streams[index];
    if(!fits(p->m,track->codecpar)) return NULL;
    const AVCodec *codec=avcodec_find_decoder(track->codecpar->codec_id);
    if(!codec) return NULL;
    AVCodecContext *c=avcodec_alloc_context3(codec);
    if(!c) return NULL;
    if(avcodec_parameters_to_context(c,track->codecpar)<0) goto error;
    /* Frame threading keeps additional full-size decoded reference pictures. */
    c->thread_count=(p->image || p->low_ram || (int64_t)c->width*c->height<=640*480)?1:2;
    c->thread_type=FF_THREAD_FRAME|FF_THREAD_SLICE;
    c->pkt_timebase=track->time_base;
    c->max_pixels=stream_pixel_limit();
    if(c->width<0 || c->height<0 || c->width>8192 || c->height>8192 ||
       (int64_t)c->width*c->height>c->max_pixels || avcodec_open2(c,codec,NULL)<0)
        goto error;
    return c;
error:
    avcodec_free_context(&c);
    return NULL;
}
static int open_format(WaveShared *m,Stream *input,AVFormatContext **dest)
{
    AVFormatContext *f=*dest=avformat_alloc_context();
    if(!f) return 0;
    f->pb=stream_avio(input);
    if(!f->pb) return 0;
    f->flags|=AVFMT_FLAG_CUSTOM_IO;
    f->interrupt_callback=(AVIOInterruptCB){interrupted,input};
    f->max_streams=24;
    f->max_probe_packets=512;
    f->probesize=1024*1024;
    f->max_analyze_duration=2*AV_TIME_BASE;
    /* No ffmpeg protocols are enabled in the compact build. Also block
     * nested inputs in a developer build linked to distribution libraries. */
    AVDictionary *opts=NULL;
    av_dict_set(&opts,"protocol_whitelist","none",0);
    av_dict_set(&opts,"format_whitelist","mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,mp3,ogg,wav,flac,aac,mpegts,mpeg,avi,image2pipe,jpeg_pipe,png_pipe,webp_pipe,gif,bmp_pipe",0);
    int ret=avformat_open_input(dest,NULL,NULL,&opts);
    av_dict_free(&opts);
    if(ret<0) return fail(m,"Unrecognized or unavailable media");
    if(m->kind==W_VIDEO || m->kind==W_IMAGE) {
        int main=av_find_best_stream(*dest,AVMEDIA_TYPE_VIDEO,-1,-1,NULL,0);
        if(main>=0 && !((*dest)->streams[main]->disposition&AV_DISPOSITION_ATTACHED_PIC) &&
           !fits(m,(*dest)->streams[main]->codecpar)) return 0;
    }
    if(avformat_find_stream_info(*dest,NULL)<0) return fail(m,"Cannot read media tracks");
    return 1;
}
static int64_t start_time(const AVFormatContext *f)
{
    int64_t t=f->start_time==AV_NOPTS_VALUE?0:to_ms(f->start_time,AV_TIME_BASE_Q);
    return t< -LIMIT_MS || t>LIMIT_MS?0:t;
}
static int open_player(Player *p,int target,int video_start)
{
    WaveShared *m=p->m;
    p->image=m->kind==W_IMAGE;
    if(!open_format(m,p->input,&p->fmt)) return 0;
    AVFormatContext *f=p->fmt,*af=f;
    p->audio_origin=p->origin=start_time(f)-video_start;
    const char *audio_url=stream_audio_uri(p->input);
    if(audio_url) {
        p->side=stream_audio_open(m,audio_url);
        if(!p->side) return fail(m,"Cannot open separate audio rendition");
        int start=target>0?stream_list_seek(p->side,target):0;
        if(start<0 || !open_format(m,p->side,&p->audio_fmt)) return 0;
        af=p->audio_fmt;
        p->audio_origin=start_time(af)-start;
        /* Preserve a small common-clock offset (for example AAC priming).
         * Sources with independent clocks use the per-playlist timeline. */
        if(llabs(p->audio_origin-p->origin)<250) {
            if(p->audio_origin<p->origin) p->origin=p->audio_origin;
            p->audio_origin=p->origin;
        }
    }
    if(f->duration>0) m->duration_ms=clamp_time(to_ms(f->duration,AV_TIME_BASE_Q));
    p->v=m->kind==W_AUDIO?-1:av_find_best_stream(f,AVMEDIA_TYPE_VIDEO,-1,-1,NULL,0);
    p->a=p->image?-1:av_find_best_stream(af,AVMEDIA_TYPE_AUDIO,-1,-1,NULL,0);
    if(p->v>=0 && !p->image && (f->streams[p->v]->disposition&AV_DISPOSITION_ATTACHED_PIC))
        p->v=-1;
    p->vc=decoder(p,f,p->v);
    p->ac=decoder(p,af,p->a);
    if(audio_url && !p->ac) return fail(m,"Unsupported separate audio track");
    if(!p->vc && !p->ac) return fail(m,"No supported audio or video tracks");
    if(!p->vc && p->v>=0 && m->kind==W_VIDEO) return fail(m,"Video codec unavailable");
    int tracks=0;
    if(p->vc) {
        tracks|=WT_VIDEO;
        const AVCodecParameters *par=f->streams[p->v]->codecpar;
        const AVPacketSideData *side=av_packet_side_data_get(par->coded_side_data,
            par->nb_coded_side_data,AV_PKT_DATA_DISPLAYMATRIX);
        if(side && side->size>=9*sizeof(int32_t))
            p->orientation=wave_orientation((const int32_t *)side->data);
        m->input_w=p->vc->width;m->input_h=p->vc->height;
        snprintf(m->video_codec,sizeof m->video_codec,"%s",avcodec_get_name(p->vc->codec_id));
        AVRational fps=av_guess_frame_rate(f,f->streams[p->v],NULL);
        if(fps.num>0 && fps.den>0 && av_q2d(fps)<=1000)
            m->source_fps_x100=(int)av_rescale(100,fps.num,fps.den);
        p->rate_ms=(fps.num && fps.den)?clamp_time(av_rescale(1000,fps.den,fps.num)):40;
        if(p->rate_ms<1 || p->rate_ms>1000) p->rate_ms=40;
    }
    if(p->ac) {
        tracks|=WT_AUDIO;
        snprintf(m->audio_codec,sizeof m->audio_codec,"%s",avcodec_get_name(p->ac->codec_id));
        if(audio_open(&p->audio,m->route)) {
            m->route=p->audio.route;
            tracks|=WT_OUTPUT;
        }
        else if(!p->vc) return fail(m,"No working ALSA playback device");
        else avcodec_free_context(&p->ac);
    }
    int duration=stream_list_duration(p->input);
    if(duration>0) m->duration_ms=duration;
    if(!p->image && (stream_seekable(p->input) || duration>0) && m->duration_ms>0 &&
       (!p->side || stream_list_duration(p->side)>0))
        tracks|=WT_SEEK;
    p->frame=av_frame_alloc();
    p->packet=av_packet_alloc();
    if(!p->frame || !p->packet) return 0;
    for(int i=0;i<QUEUE;i++) if(!(p->q[i].frame=av_frame_alloc())) return 0;
    if(p->vc) p->v_unit=f->streams[p->v]->time_base;
    if(p->ac) p->a_unit=af->streams[p->a]->time_base;
    if(p->ac && p->vc && p->side) {
        p->next_video=av_packet_alloc();p->next_audio=av_packet_alloc();
        if(!p->next_audio || !p->next_video) return 0;
        p->video_state=p->audio_state=AVERROR(EAGAIN);
    }
    m->tracks=tracks;
    m->stage=WS_PLAYING;
    return 1;
}
static void close_player(Player *p)
{
    demux_stop(&p->reader);
    demux_stop(&p->audio_reader);
    av_packet_free(&p->next_video);av_packet_free(&p->next_audio);
    for(int i=0;i<QUEUE;i++) av_frame_free(&p->q[i].frame);
    av_packet_free(&p->packet);
    av_frame_free(&p->frame);
    av_freep(&p->rotated);
    sws_freeContext(p->sws);
    free(p->tempo);p->tempo=NULL;
    audio_close(&p->audio);
    avcodec_free_context(&p->ac);
    avcodec_free_context(&p->vc);
    avformat_close_input(&p->fmt);
    avformat_close_input(&p->audio_fmt);
    stream_close(p->side);p->side=NULL;
}
static void planes(uint8_t *base,int w,int h,int format,uint8_t *dst[4],int strides[4])
{
    dst[0]=base;
    strides[0]=w*4;
    if(format!=WF_BGRA) {
        strides[0]=wave_pitch(w);strides[1]=strides[2]=wave_c_pitch(w);
        dst[1]=base+strides[0]*h;
        dst[2]=dst[1]+strides[1]*((h+1)/2);
    }
}
static int output_video(Player *p,AVFrame *f,int pts)
{
    WaveShared *m=p->m;
    uint64_t published=m->published;
    unsigned slots=wave_slots(m),slot=(unsigned)(published%slots);
    if(published-m->consumed>=slots) {
        m->skipped++;
        return 1;
    }
    int w=f->width,h=f->height;
    if(w<=0 || h<=0 || w>8192 || h>8192 || (int64_t)w*h>4096*2304)
        return fail(m,"Picture is too large");
    AVRational sar=f->sample_aspect_ratio;
    double ratio=sar.num>0 && sar.den>0?av_q2d(sar):1;
    if(ratio<=0.1 || ratio>10) ratio=1;
    double fw=w*ratio,fh=h;
    int limit_w=m->maxw,limit_h=m->maxh;
    unsigned viewport=(unsigned)m->viewport;
    int requested_w=(int)(viewport>>16),requested_h=(int)(viewport&65535);
    if(requested_w>=96 && requested_w<limit_w) limit_w=requested_w;
    if(requested_h>=54 && requested_h<limit_h) limit_h=requested_h;
    int orientation=p->orientation;
    const AVFrameSideData *side=av_frame_get_side_data(f,AV_FRAME_DATA_DISPLAYMATRIX);
    if(side && side->size>=9*sizeof(int32_t))
        orientation=wave_orientation((const int32_t *)side->data);
    int swap=orientation&TURN_XY;
    double scale=fmin(1.0,fmin((swap?limit_h:limit_w)/fw,(swap?limit_w:limit_h)/fh));
    int ow=(int)(fw*scale+0.5),oh=(int)(fh*scale+0.5);
    if(ow<1) ow=1;
    if(oh<1) oh=1;
    int dw=swap?oh:ow,dh=swap?ow:oh;
    if(dw>WAVE_W || dh>WAVE_H) return 0;
    /* Keep common 8-bit 4:2:0 material in its native planes through IPC.
     * Still images, JPEG range, HDR and other formats use libswscale. */
    int format=WF_BGRA;
    if(!p->image && f->format==AV_PIX_FMT_YUV420P &&
       f->color_range!=AVCOL_RANGE_JPEG && ow>=32 && oh>=16) {
        if(f->colorspace==AVCOL_SPC_BT709) format=WF_YUV709;
        else if(f->colorspace==AVCOL_SPC_SMPTE170M || f->colorspace==AVCOL_SPC_BT470BG ||
                f->colorspace==AVCOL_SPC_UNSPECIFIED) format=WF_YUV601;
    }
    uint8_t *pixels=(uint8_t *)m->data.pixels[slot],*out[4]={0};
    int strides[4]={0};
    int native=format!=WF_BGRA && w==ow && h==oh;
    if(native && orientation) {
        /* A phone clip that already fits needs no intermediate allocation. */
        for(int i=0;i<3;i++) {out[i]=f->data[i];strides[i]=f->linesize[i];}
    } else {
        if(orientation) {
            av_fast_malloc(&p->rotated,&p->capacity,wave_payload(ow,oh,format)+64);
            if(!p->rotated) return fail(m,"Cannot allocate rotation buffer");
        }
        planes(orientation?p->rotated:pixels,ow,oh,format,out,strides);
    }
    if(native) {
        if(!orientation)
            av_image_copy(out,strides,(const uint8_t **)f->data,f->linesize,AV_PIX_FMT_YUV420P,w,h);
    } else {
        p->sws=sws_getCachedContext(p->sws,w,h,f->format,ow,oh,
                                    format==WF_BGRA?AV_PIX_FMT_BGRA:AV_PIX_FMT_YUV420P,
                                    SWS_BILINEAR,NULL,NULL,NULL);
        if(!p->sws) return fail(m,"Unsupported pixel format");
        if(format==WF_BGRA) {
            int color=f->colorspace==AVCOL_SPC_BT709?SWS_CS_ITU709:
                f->colorspace==AVCOL_SPC_BT2020_NCL?SWS_CS_BT2020:SWS_CS_DEFAULT;
            const int *coef=sws_getCoefficients(color);
            sws_setColorspaceDetails(p->sws,coef,f->color_range==AVCOL_RANGE_JPEG,
                                     coef,1,0,1<<16,1<<16);
        }
        if(sws_scale(p->sws,(const uint8_t *const *)f->data,f->linesize,
                     0,h,out,strides)!=oh) return fail(m,"Frame conversion failed");
    }
    if(orientation) {
        uint8_t *dst[4]={0};
        int pitch[4]={0};
        planes(pixels,dw,dh,format,dst,pitch);
        for(int k=0;k<(format==WF_BGRA?1:3);k++)
            wave_orient_plane(dst[k],pitch[k],out[k],strides[k],
                k?(ow+1)/2:ow,k?(oh+1)/2:oh,format==WF_BGRA?4:1,orientation);
        ow=dw;oh=dh;
    }
    m->frame[slot].format=format;
    m->input_w=w;m->input_h=h;
    m->w=ow;m->h=oh;
    m->frame[slot].w=ow;m->frame[slot].h=oh;
    m->frame[slot].pts=pts;
    m->frame[slot].epoch=p->epoch;
    m->published=published+1;
    if(m->notify) {
        const uint64_t signal=1;
        ssize_t n=write(WAVE_NOTIFY_FD,&signal,sizeof signal);
        (void)n; /* A missed wakeup is handled by the periodic WM tick. */
    }
    p->shown++;
    return 1;
}

static int playback_speed(Player *p)
{
    int value=p->m->speed;
    return value>=50 && value<=200 && !(value%25)?value:100;
}
static int clock_ms(Player *p)
{
    return p->started?clamp_time(p->anchor_ms+(now_ms()-p->base)*p->speed/100):p->cut;
}
static void anchor(Player *p,int pts)
{
    if(!p->started) {
        p->anchor_ms=pts;
        p->base=now_ms();
        p->speed=playback_speed(p);
        p->started=1;
    }
}
/* Service controls in short intervals, including when the PCM queue is full.
 * Holding compressed frame references bounds memory independently of length. */
static int service(Player *p,int wait_to)
{
    WaveShared *m=p->m;
    for(;;) {
        if(m->stop || m->seek_ms>=0) return 0;
        if(m->output_request==1) {
            int64_t start=now_ms();
            int changed=p->audio.dev && audio_cycle(&p->audio);
            if(changed) {
                memcpy(m->output_name,p->audio.name,sizeof m->output_name);
                m->route=p->audio.route;
            }
            if(p->started) p->base+=now_ms()-start;
            m->output_request=changed?2:3;
        }
        if(m->pause && !p->preview) {
            int64_t paused=now_ms();
            int held=p->audio.dev && snd_pcm_pause(p->audio.dev,1)>=0;
            if(p->audio.dev && !held) snd_pcm_drop(p->audio.dev);
            while(m->pause && !m->stop && m->seek_ms<0 && m->output_request!=1) usleep(10000);
            if(held) snd_pcm_pause(p->audio.dev,0);
            else if(p->audio.dev) snd_pcm_prepare(p->audio.dev);
            p->base+=now_ms()-paused;
            continue;
        }
        int t=clock_ms(p);
        int speed=playback_speed(p);
        if(p->started && speed!=p->speed) {
            p->base=now_ms();p->anchor_ms=t;p->speed=speed;
        }
        m->time_ms=t;
        while(p->count>0) {
            Pending *q=&p->q[p->head];
            if(q->pts>t+2) break;
            if(p->count>1 && q->pts<t-75) m->skipped++;
            else if(!output_video(p,q->frame,q->pts)) return 0;
            av_frame_unref(q->frame);
            p->head=(p->head+1)%QUEUE;
            p->count--;
        }
        if(wait_to<=t || !p->started || p->preview) return 1;
        int wait=(int)(((int64_t)(wait_to-t)*100+p->speed-1)/p->speed);
        if(wait>8) wait=8;
        usleep(wait*1000);
    }
}
static int queue_video(Player *p,AVFrame *f)
{
    WaveShared *m=p->m;
    int pts=timestamp(p,f,1,p->vnext);
    p->vnext=clamp_time((int64_t)pts+p->rate_ms);
    m->decoded++;
    if(p->image) return output_video(p,f,pts);
    if(pts+p->rate_ms<=p->cut) return 1;
    if(pts<p->cut) pts=p->cut;
    if(p->preview) {
        p->preview=0;
        if(!output_video(p,f,pts)) return 0;
        return service(p,-1);
    }
    anchor(p,pts);
    if(!p->ac && (clock_ms(p)>pts+400 || pts>clock_ms(p)+5000)) {
        p->base=now_ms();p->anchor_ms=pts;
    }
    int capacity=p->low_ram?(p->rate_ms<=20?2:3):QUEUE;
    while(p->count>=capacity) {
        if(!service(p,p->q[p->head].pts)) return 0;
    }
    Pending *q=&p->q[(p->head+p->count)%QUEUE];
    if(av_frame_ref(q->frame,f)<0) return 0;
    q->pts=pts;
    p->count++;
    return service(p,-1);
}
static int write_audio(void *ctx,const int16_t *pcm,int count,int64_t source_index,int speed)
{
    Player *p=ctx;
    WaveShared *m=p->m;
    int pts=clamp_time(p->tempo_origin+source_index/(SAMPLE_RATE/1000));
    anchor(p,pts);
    int64_t start=now_ms();
    for(int off=0;off<count;) {
        int t=pts+(int)((int64_t)off*speed/(100*(SAMPLE_RATE/1000)));
        int clock=clock_ms(p);
        int delay=audio_latency(&p->audio);
        if(clock>t+150 || t>clock+5000) {
            p->anchor_ms=t;p->base=now_ms()+delay;
        }
        if(!service(p,t-(delay>85?delay:85)*speed/100)) return 0;
        int n=count-off;
        if(n>1024) n=1024;
        snd_pcm_sframes_t written=snd_pcm_writei(p->audio.dev,pcm+2*off,n);
        if(written>0) {
            /* Sample once per block. Retried short writes must not cause
             * the same timestamp to steer the clock a second time. */
            if(!off && p->audio.route && speed==p->speed)
                p->base-=wave_clock_step(t,clock,speed,delay);
            off+=(int)written;
            m->samples+=(int)written;
            m->level=p->peak;
            start=now_ms();
        } else if(written==0 || written==-EAGAIN) {
            usleep(2500);
        } else {
            if(written==-EPIPE) m->underruns++;
            if(snd_pcm_recover(p->audio.dev,(int)written,1)<0)
                return fail(m,"Audio output was disconnected");
        }
        if(now_ms()-start>3000) return fail(m,"Audio output stalled");
    }
    return 1;
}
static int finish_tempo(Player *p)
{
    if(!p->tempo) return 1;
    int ok=tempo_push(p->tempo,NULL,0,p->tempo->speed,1,write_audio,p);
    free(p->tempo);p->tempo=NULL;
    return ok;
}
static int output_audio(Player *p,AVFrame *f)
{
    WaveShared *m=p->m;
    int pts=f?timestamp(p,f,0,p->anext):p->anext;
    int level=0;
    int count=audio_convert(&p->audio,f,m->volume,&level);
    if(count<0) return fail(m,"Unsupported audio format");
    int discontinuity=abs(pts-p->anext)>100;
    p->anext=clamp_time((int64_t)pts+av_rescale(count,1000,SAMPLE_RATE));
    if(!count || p->anext<=p->cut || p->preview) return f?1:finish_tempo(p);
    int skip=pts<p->cut?(p->cut-pts)*(SAMPLE_RATE/1000):0;
    if(skip>=count) return f?1:finish_tempo(p);
    if(skip) pts=p->cut;
    int speed=playback_speed(p);
    if(p->tempo && (p->tempo->speed!=speed || discontinuity) && !finish_tempo(p)) return 0;
    p->peak=level;
    count-=skip;
    const int16_t *src=p->audio.pcm+2*skip;
    if(speed==100) {
        p->tempo_origin=pts;
        return write_audio(p,src,count,0,100);
    }
    if(!p->tempo) {
        p->tempo=calloc(1,sizeof *p->tempo);
        if(!p->tempo) return fail(m,"Cannot allocate the audio stretch buffer");
        p->tempo_origin=pts;
    }
    if(!tempo_push(p->tempo,src,count,speed,0,write_audio,p)) return 0;
    return f?1:finish_tempo(p);
}
static int decode(Player *p,int video,AVPacket *packet)
{
    AVCodecContext *c=video?p->vc:p->ac;
    int rc=avcodec_send_packet(c,packet);
    if(rc<0 && rc!=AVERROR_EOF) return fail(p->m,"Invalid media packet");
    for(;;) {
        rc=avcodec_receive_frame(c,p->frame);
        if(rc==AVERROR(EAGAIN) || rc==AVERROR_EOF) return 1;
        if(rc<0) return fail(p->m,"Media decoding failed");
        int ok=video?queue_video(p,p->frame):output_audio(p,p->frame);
        av_frame_unref(p->frame);
        if(!ok || (p->image && p->shown)) return ok;
    }
}
static int jump(Player *p,int target)
{
    WaveShared *m=p->m;
    if(!(m->tracks&WT_SEEK)) return 1;
    demux_stop(&p->reader);
    if(target>=m->duration_ms) target=m->duration_ms>100?m->duration_ms-100:0;
    if(stream_list_duration(p->input)>0) {
        Stream *input=p->input;
        int low_ram=p->low_ram;
        close_player(p);
        *p=(Player){.m=m,.input=input,.low_ram=low_ram};
        int start=stream_list_seek(input,target);
        if(start<0 || !open_player(p,target,start)) return fail(m,"Cannot seek in this playlist");
        p->vnext=p->anext=start;
        p->cut=target;
        p->preview=p->vc && m->pause;
        m->time_ms=target;
        m->level=0;
        return 1;
    }
    int64_t ts=(p->origin+target)*1000;
    if(avformat_seek_file(p->fmt,-1,INT64_MIN,ts,ts,AVSEEK_FLAG_BACKWARD)<0)
        return fail(m,"This stream cannot seek to that time");
    if(p->vc) avcodec_flush_buffers(p->vc);
    if(p->ac) avcodec_flush_buffers(p->ac);
    free(p->tempo);p->tempo=NULL;
    audio_flush(&p->audio);
    for(int i=0;i<QUEUE;i++) av_frame_unref(p->q[i].frame);
    p->head=p->count=p->started=0;
    p->cut=p->vnext=p->anext=target;
    p->preview=p->vc && m->pause;
    m->time_ms=target;
    m->level=0;
    return 1;
}
static int finish(Player *p)
{
    if(p->vc && !decode(p,1,NULL)) return 0;
    if(p->ac && (!decode(p,0,NULL) || !output_audio(p,NULL))) return 0;
    if(!p->shown && !p->count && !p->m->samples) return fail(p->m,"No playable frames");
    if(p->preview) p->preview=0;
    while(p->count) if(!service(p,p->q[p->head].pts)) return 0;
    if(p->ac && !service(p,p->anext)) return 0;
    if(p->audio.dev) {
        int64_t end=now_ms()+400;
        while(snd_pcm_drain(p->audio.dev)==-EAGAIN && now_ms()<end)
            if(!service(p,clock_ms(p)+5)) return 0;
    }
    return 1;
}
/* Each separate rendition owns a network ring, AVIO and bounded producer.
 * Merge the two heads by normalized decoding time. Never compare stream
 * indices from distinct containers: both elementary streams can be #0. */
static int64_t packet_clock(AVPacket *q,AVRational unit,int64_t origin,int fallback)
{
    int64_t ts=q->dts==AV_NOPTS_VALUE?q->pts:q->dts;
    if(ts==AV_NOPTS_VALUE) return fallback;
    int64_t ms=to_ms(ts,unit);
    return ms< -LIMIT_MS || ms>LIMIT_MS?fallback:ms-origin;
}
static int take_pair(Player *p,int *video)
{
    if(p->video_state==AVERROR(EAGAIN))
        p->video_state=demux_take(p->reader,p->next_video);
    if(p->audio_state==AVERROR(EAGAIN))
        p->audio_state=demux_take(p->audio_reader,p->next_audio);
    int v=p->video_state,a=p->audio_state;
    if(v && v!=AVERROR(EAGAIN) && v!=AVERROR_EOF) return v;
    if(a && a!=AVERROR(EAGAIN) && a!=AVERROR_EOF) return a;
    if(v && a) return v==AVERROR_EOF && a==AVERROR_EOF?AVERROR_EOF:AVERROR(EAGAIN);
    if(!v && !a) {
        p->starved=0;
        *video=packet_clock(p->next_video,p->v_unit,p->origin,p->vnext)<=
               packet_clock(p->next_audio,p->a_unit,p->audio_origin,p->anext);
    } else {
        if(v==AVERROR(EAGAIN) || a==AVERROR(EAGAIN)) {
            if(!p->starved) p->starved=now_ms();
            if(now_ms()-p->starved<650) return AVERROR(EAGAIN);
        }
        *video=!v;
    }
    av_packet_move_ref(p->packet,*video?p->next_video:p->next_audio);
    if(*video) p->video_state=AVERROR(EAGAIN);else p->audio_state=AVERROR(EAGAIN);
    return 0;
}
static int start_readers(Player *p)
{
    if(p->side && p->ac && !p->vc) {
        p->reader=demux_begin(p->audio_fmt,p->side,-1,p->a);
        return p->reader!=NULL;
    }
    p->reader=demux_begin(p->fmt,p->input,p->vc?p->v:-1,p->ac && !p->side?p->a:-1);
    if(!p->reader) return 0;
    if(p->side && p->ac) {
        p->audio_reader=demux_begin(p->audio_fmt,p->side,-1,p->a);
        if(!p->audio_reader) return 0;
    }
    return 1;
}
static int run(Player *p)
{
    WaveShared *m=p->m;
    if(!open_player(p,0,0)) return 0;
    int64_t no_packet=0;
    while(!m->stop) {
        if(m->pause || m->seek_ms>=0) no_packet=0;
        int seek=atomic_exchange(&m->seek_ms,-1);
        if(seek>=0) {
            unsigned epoch=m->seek_epoch;
            if(!jump(p,seek)) return 0;
            p->epoch=epoch;
        }
        if(!service(p,-1)) {
            if(m->seek_ms>=0) continue;
            return 0;
        }
        if(!p->image && !p->reader && !start_readers(p))
            return fail(m,"Cannot allocate playback queue");
        int video=0;
        int rc=p->image?av_read_frame(p->fmt,p->packet):
               p->audio_reader?take_pair(p,&video):demux_take(p->reader,p->packet);
        if(rc==AVERROR(EAGAIN)) {
            if(!no_packet) no_packet=now_ms();
            if(now_ms()-no_packet>45000) return fail(m,"Media source stopped responding");
            usleep(1500);
            continue;
        }
        no_packet=0;
        if(rc==AVERROR_EOF) {
            if(finish(p)) {
                if(m->duration_ms>0) m->time_ms=m->duration_ms;
                m->level=0;
                return !m->error[0];
            }
            if(m->seek_ms>=0) continue;
            return 0;
        }
        if(rc<0) return fail(m,"Interrupted or invalid stream");
        int track=p->packet->stream_index,ok=1;
        if(p->audio_reader) ok=decode(p,video,p->packet);
        else if(track==p->v && p->vc) ok=decode(p,1,p->packet);
        else if(track==p->a && p->ac) ok=decode(p,0,p->packet);
        av_packet_unref(p->packet);
        if(!ok && m->seek_ms<0) return 0;
        if(p->image && p->shown) return 1;
    }
    return 0;
}
int play_media(Stream *s,WaveShared *m)
{
    Player p={.m=m,.input=s};
    struct sysinfo info;
    p.low_ram=m->eco || (!sysinfo(&info) && (uint64_t)info.totalram*info.mem_unit<256u*1024*1024);
    int ok=run(&p);
    close_player(&p);
    return ok;
}
