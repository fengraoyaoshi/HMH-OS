#ifndef HMH_PLAYLIST_H
#define HMH_PLAYLIST_H
#include "wave_wire.h"

/* HLS and static DASH are implemented above the HTTP layer, never by passing
 * playlist URI strings to FFmpeg. A segment is always an HTTP(S) resource. */
typedef struct Playlist Playlist;
typedef struct {
    void *opaque;
    atomic_int *cancel;
    const char *(*current)(void *);
    int (*fetch)(void *,const char *url,int64_t start,int64_t bytes);
    int (*read)(void *,uint8_t *buf,int len);
} PartIO;
Playlist *playlist_open(WaveShared *m,PartIO io,int auxiliary);
int playlist_read(void *list,uint8_t *buf,int size);
const char *playlist_audio(const Playlist *list);
int playlist_duration(Playlist *list);
int playlist_seek(Playlist *list,int ms);
void playlist_close(Playlist *list);
#endif
