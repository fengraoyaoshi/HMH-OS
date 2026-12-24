/* WebVTT and SubRip plain cues. Track bytes and the cue table are released on stop. */
#ifndef HMH_WAVE_VTT_H
#define HMH_WAVE_VTT_H
#include <stddef.h>
#define WV_MAX_BYTES (512*1024)
#define WV_MAX_CUES 4096
#define WV_MAX_LINE 1024
typedef struct {
    int start,end,latest;
    const char *text;
} WCue;
typedef struct {
    char *text;
    WCue *cues;
    int count;
} WVtt;
void wave_vtt_free(WVtt *v);
int wave_vtt_load(WVtt *v,const char *data,size_t len);
int wave_srt_load(WVtt *v,const char *data,size_t len);
int wave_vtt_at(const WVtt *v,int ms,const char **lines,int limit);
#endif
