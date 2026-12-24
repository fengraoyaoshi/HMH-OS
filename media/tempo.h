/* Time stretching for already decoded interleaved stereo S16 at 48 kHz. */
#ifndef HMH_TEMPO_H
#define HMH_TEMPO_H
#include <stdint.h>
#include <stddef.h>

#define TEMPO_HOP 720
#define TEMPO_FADE 480
#define TEMPO_SEARCH 240
#define TEMPO_CAPACITY 4096
typedef struct {
    int speed,used;
    int64_t start,emitted;
    int16_t pending[TEMPO_CAPACITY*2];
    int16_t history[TEMPO_FADE*2];
    int16_t output[TEMPO_HOP*2];
} Tempo;
/* media_index is the offset in source sample frames from the start of a
 * continuous tempo run. Both channels always use the same phase alignment. */
typedef int (*TempoWriter)(void *ctx,const int16_t *pcm,int count,int64_t media_index,int speed);
int tempo_push(Tempo *t,const int16_t *input,int count,int speed,int finish,TempoWriter send,void *ctx);
int64_t tempo_corr_c(const int16_t *a,const int16_t *b,size_t n);
int64_t tempo_corr(const int16_t *a,const int16_t *b,size_t n);
#endif
