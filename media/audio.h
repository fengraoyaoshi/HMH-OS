#ifndef WAVE_AUDIO_H
#define WAVE_AUDIO_H
#include <stdint.h>
#include <alsa/asoundlib.h>
#include <libswresample/swresample.h>
#include <libavutil/frame.h>
#define SAMPLE_RATE 48000
typedef struct {
    snd_pcm_t *dev;
    SwrContext *swr;
    int rate,format,spaces,route;
    char name[64];
    AVChannelLayout layout;
    int16_t *pcm;
} Audio;
int audio_open(Audio *a,int preferred);
int audio_cycle(Audio *a);
int audio_convert(Audio *a,const AVFrame *frame,int volume,int *level);
int audio_latency(Audio *a);
void audio_flush(Audio *a);
void audio_close(Audio *a);
#endif
