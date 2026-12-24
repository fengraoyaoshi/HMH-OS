#ifndef HMH_STREAM_H
#define HMH_STREAM_H
#include "wave_wire.h"
#include <libavformat/avio.h>

typedef struct Stream Stream;
Stream *stream_open(WaveShared *m);
const char *stream_audio_uri(Stream *s);
Stream *stream_audio_open(WaveShared *m,const char *url);
int stream_document(Stream *s);
int stream_vector(Stream *input,WaveShared *m);
int stream_is_vector(const Stream *s);
AVIOContext *stream_avio(Stream *s);
int stream_seekable(Stream *s);
int stream_list_duration(Stream *s);
int stream_list_seek(Stream *s,int target);
void stream_interrupt(Stream *s,int on);
int stream_interrupted(Stream *s);
void stream_close(Stream *s);
int play_media(Stream *s,WaveShared *m);
int fail(WaveShared *m,const char *fmt,...);
int64_t now_ms(void);
int stream_pixel_limit(void);
#endif
