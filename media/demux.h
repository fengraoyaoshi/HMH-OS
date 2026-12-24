#ifndef WAVE_DEMUX_H
#define WAVE_DEMUX_H
#include "stream.h"
#include <libavformat/avformat.h>
typedef struct Demux Demux;
/* The reader is the sole user of AVFormatContext during playback. Stop it
 * before seeking or disposing the AVIOContext. */
Demux *demux_begin(AVFormatContext *fmt,Stream *stream,int v,int a);
int demux_take(Demux *d,AVPacket *packet);
void demux_stop(Demux **source);
#endif
