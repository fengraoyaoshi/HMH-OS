/* Wave IPC, ABI shared by a static UI and a dynamically linked helper.
 * No pointers or variable-length fields cross the process boundary. */
#ifndef WAVE_WIRE_H
#define WAVE_WIRE_H

#include "wave_url.h"
#include <stdatomic.h>
#include <stdint.h>

#define WAVE_ABI 0x5741560du
#define WAVE_FETCH_LIMIT (64*1024)
enum WaveScope { W_RESOURCE, W_SAME_ORIGIN, W_FETCH };
#define WAVE_DOCUMENT (1024*1024)
#define WAVE_W 1920
#define WAVE_H 1080
#define WAVE_SHARED_FD 3
#define WAVE_FILE_FD 4
#define WAVE_NOTIFY_FD 5

enum WaveFormat { WF_BGRA, WF_YUV601, WF_YUV709 };
/* The child never supplies offsets. Both sides derive the same plane layout
 * from validated dimensions. FFmpeg may use aligned SIMD stores. */
static inline int wave_pitch(int w) { return (w+31)&~31; }
static inline int wave_c_pitch(int w) { return wave_pitch((w+1)/2); }
static inline size_t wave_payload(int w,int h,int format)
{
    return format==WF_BGRA?(size_t)w*h*4:
        (size_t)wave_pitch(w)*h+2u*wave_c_pitch(w)*((h+1)/2);
}

enum WaveStage { WS_LOADING, WS_PLAYING, WS_DONE, WS_FAILED };
enum WaveTracks { WT_VIDEO=1, WT_AUDIO=2, WT_OUTPUT=4, WT_SEEK=8, WT_TEXT=16 };
typedef struct {
    uint32_t abi;
    int kind;                /* Initial job. Final kind may follow a MIME type. */
    char url[WAVE_URL];
    int scope,http_status,eco;
    int notify;              /* WAVE_NOTIFY_FD is a nonblocking eventfd. */
    int maxw, maxh;          /* Output cap, never larger than WAVE_W/H. */
    atomic_int stop, pause, seek_ms, volume, speed; /* 50..200 percent */
    /* The WM requests a cycle with 1. Worker acknowledges with 2 or 3.
     * route is 1 + card * 256 + PCM. Zero means the ALSA default. */
    atomic_int output_request,route;
    char output_name[64];
    atomic_int viewport;     /* unsigned width:height, 16 bits each */
    atomic_int input_w,input_h,source_fps_x100;
    char video_codec[24], audio_codec[24];

    atomic_int stage, tracks, time_ms, duration_ms;
    atomic_ullong published,consumed;
    atomic_uint seek_epoch;
    struct { int w,h,pts,format; unsigned epoch; } frame[3];
    atomic_int decoded, skipped, samples, underruns, level, buffering;
    int result;
    int doc_size, w, h;
    char final_url[WAVE_URL];
    char error[192];
    /* Single producer and single consumer. Publish only after all rows and
     * metadata are ready. The publisher never overwrites an unread slot.
     * The memfd is sparse, so small videos only fault in their used pages. */
    _Alignas(64) union {
        char html[WAVE_DOCUMENT+1];
        uint32_t pixels[3][WAVE_W*WAVE_H];
    } data;
} WaveShared;
_Static_assert(ATOMIC_INT_LOCK_FREE==2, "Wave needs lock-free shared integers");

typedef struct { WaveShared *mem; int pid,notify; } WaveJob;
typedef struct { unsigned *pixels; int w,h,pts,format,borrowed; } WaveFrame;
_Static_assert(ATOMIC_LLONG_LOCK_FREE==2, "Wave needs lock-free frame counters");
/* The desktop keeps the current read slot pinned until a replacement is
 * visible. In economy mode one further slot can be produced, otherwise two.
 * This shared limit is independent of the untrusted frame metadata. */
static inline unsigned wave_slots(const WaveShared *m) { return m->eco?2u:3u; }
int wave_local_file(const char *url);
void *wave_shared_map(size_t size,int *fd);
int wave_fork_helper(int fd,int file,int script);
void wave_kill_helper(int pid);
int wave_start(WaveJob *job, const char *url, int kind, int maxw, int maxh,
               int volume, int seek_ms, int paused, char error[192]);
int wave_start_output(WaveJob *job,const char *url,int kind,int maxw,int maxh,
                      int volume,int seek_ms,int output,int speed,char error[192]);
int wave_text_job(WaveJob *job,const char *url,int fetch,char error[192]);
int wave_stage(WaveJob *job);
int wave_take(WaveJob *job, WaveFrame *out);
/* One consumer per job. A borrowed frame must be cleared or retained before
 * a seek, before changing consumer type and before unmapping the job. */
int wave_borrow(WaveJob *job,WaveFrame *out);
int wave_retain(WaveFrame *frame);
void wave_seek(WaveShared *mem,int ms);
void wave_stop(WaveJob *job);
void wave_clear(WaveFrame *frame);
#endif
