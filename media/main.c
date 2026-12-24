#define _GNU_SOURCE
#include "stream.h"
#include <libavutil/log.h>
#include <libavutil/mem.h>
#include <grp.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>

int fail(WaveShared *m,const char *fmt,...)
{
    static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&lock);
    if(!m->error[0]) {
        va_list ap;
        va_start(ap,fmt);
        vsnprintf(m->error,sizeof m->error,fmt,ap);
        va_end(ap);
    }
    pthread_mutex_unlock(&lock);
    return 0;
}
int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (int64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}
/* One disposable process per job. Estimate the space for reference pictures,
 * conversion, demux and the GUI copy before opening the first media URL.
 * The limit is a guard, not a reservation or a bound on total decoder RSS. */
static int pixel_limit=4096*2304;
int stream_pixel_limit(void) {return pixel_limit;}
static void size_budget(int kind)
{
    if(kind!=W_IMAGE && kind!=W_VIDEO) return;
    FILE *info=fopen("/proc/meminfo","r");
    long available=0;
    if(info) {
        char line[160];
        while(fgets(line,sizeof line,info))
            if(sscanf(line,"MemAvailable: %ld kB",&available)==1) break;
        fclose(info);
    }
#ifdef WAVE_TESTING
    if(getenv("WAVE_TEST_KIB")) available=strtol(getenv("WAVE_TEST_KIB"),NULL,10);
#endif
    if(available<=0 || available>256*1024) return;
    long pixels=(available-6144)*1024/(kind==W_IMAGE?8:16);
    if(pixels<320*240) pixels=320*240;
    if(pixels<pixel_limit) pixel_limit=(int)pixels;
}
static int limit_worker(WaveShared *m)
{
    /* Access to existing files comes from a single inherited read-only fd.
     * Only a user-initiated media task needs the playback device group. */
    if(geteuid()==0) {
        /* In a tiny guest, a decoder can run out of memory while allocating
         * reference frames. Prefer losing that job to losing the desktop. */
        FILE *score=fopen("/proc/self/oom_score_adj","w");
        if(score) {fputs("300\n",score);fclose(score);}
        gid_t audio=29;
        int count=(m->kind==W_AUDIO || m->kind==W_VIDEO)?1:0;
        if(setgroups(count,&audio) || setgid(65534) || setuid(65534)) return 0;
    }
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0 || prctl(PR_SET_PDEATHSIG,SIGKILL)<0 ||
       getppid()==1) return 0;
    prctl(PR_SET_DUMPABLE,0);
    struct rlimit core={0,0},files={64,64};
    setrlimit(RLIMIT_CORE,&core);
    setrlimit(RLIMIT_NOFILE,&files);
#ifndef WAVE_INSTRUMENTED
    struct rlimit mem={384u<<20,384u<<20};
    if(setrlimit(RLIMIT_AS,&mem)) return 0;
#endif
    av_max_alloc(64u<<20);
    av_log_set_level(AV_LOG_ERROR);
    return 1;
}
int main(void)
{
    struct stat st;
    if(fstat(WAVE_SHARED_FD,&st) || st.st_size!=sizeof(WaveShared)) return 2;
    WaveShared *m=mmap(NULL,sizeof *m,PROT_READ|PROT_WRITE,MAP_SHARED,WAVE_SHARED_FD,0);
    close(WAVE_SHARED_FD);
    if(m==MAP_FAILED || m->abi!=WAVE_ABI) return 2;
    int ok=0;
    if(!memchr(m->url,0,WAVE_URL) || wave_origin(m->url)<W_LOCAL ||
       m->kind<W_PAGE || m->kind>W_AUDIO || m->maxw<1 || m->maxh<1 ||
       m->maxw>WAVE_W || m->maxh>WAVE_H) fail(m,"Invalid request");
    else if(!limit_worker(m)) fail(m,"Unable to restrict media process");
    else {
        size_budget(m->kind);
        Stream *s=stream_open(m);
        if(s) {
            if(m->kind==W_IMAGE && stream_is_vector(s)) ok=stream_vector(s,m);
            else ok=m->kind==W_PAGE?stream_document(s):play_media(s,m);
            stream_close(s);
        }
    }
    if(!ok) fail(m,"Could not open this resource");
    m->buffering=0;
    m->stage=ok?WS_DONE:WS_FAILED;
    munmap(m,sizeof *m);
    return !ok;
}
