#define _GNU_SOURCE
#include "wave_wire.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <sys/prctl.h>

#ifndef WAVE_HELPER
#define WAVE_HELPER "/bin/hmh-stream"
#endif
#ifndef WAVE_JS_HELPER
#define WAVE_JS_HELPER "/bin/hmh-js"
#endif

/* Walk below a whitelisted directory. Even escaped dots, FIFO/device files
 * and symlinks through /data cannot turn a local link into another path. */
static int open_local(const char *url)
{
    char path[WAVE_URL];
    if(!wave_decode_path(path,sizeof path,url+7)) return -1;
    const char *base=!strncmp(path,"/data/",6)?"/data/":"/usr/share/hmh/wave/";
    if(strncmp(path,base,strlen(base))) return -1;
    const char *root=base;
#if defined(HMH_HOST) && defined(WAVE_TEST_ASSETS)
    if(!strcmp(base,"/usr/share/hmh/wave/")) root=WAVE_TEST_ASSETS;
#endif
    int dir=open(root,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(dir<0) return -1;
    char *p=path+strlen(base);
    for(;;) {
        char *slash=strchr(p,'/');
        if(slash) *slash=0;
        if(!*p || !strcmp(p,"..") || !strcmp(p,".")) { close(dir);return -1; }
        int flags=O_RDONLY|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK;
        int fd=openat(dir,p,flags|(slash?O_DIRECTORY:0));
        close(dir);
        if(fd<0) return -1;
        if(!slash) {
            struct stat st;
            if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0) {
                close(fd);return -1;
            }
            return fd;
        }
        dir=fd;
        p=slash+1;
    }
}
int wave_local_file(const char *url)
{
    if(wave_origin(url)!=W_LOCAL) return 0;
    int fd=open_local(url);
    if(fd<0) return 0;
    close(fd);
    return 1;
}
static void child(int fd,int file,int script,int notify)
{
    const char *helper=script?WAVE_JS_HELPER:WAVE_HELPER;
    const char *name=script?"hmh-js":"hmh-stream";
    int a=fcntl(fd,F_DUPFD_CLOEXEC,6);
    int b=file<0?-1:fcntl(file,F_DUPFD_CLOEXEC,6);
    int c=notify<0?-1:fcntl(notify,F_DUPFD_CLOEXEC,6);
    if(a<0 || (file>=0 && b<0) || (notify>=0 && c<0) ||
       dup2(a,WAVE_SHARED_FD)<0) _exit(126);
    if(b>=0) {
        if(dup2(b,WAVE_FILE_FD)<0) _exit(126);
    } else close(WAVE_FILE_FD);
    if(c>=0) {
        if(dup2(c,WAVE_NOTIFY_FD)<0) _exit(126);
    } else close(WAVE_NOTIFY_FD);
#ifdef SYS_close_range
    if(syscall(SYS_close_range,6,~0u,0)<0)
#endif
    {
        long n=sysconf(_SC_OPEN_MAX);
        if(n<0) n=4096;
        for(int i=6;i<n;++i) close(i);
    }
    if(prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0) _exit(126);
#ifndef HMH_HOST
    int null=open("/dev/null",O_RDWR);
    if(null>=0) {
        for(int i=0;i<3;i++) dup2(null,i);
        if(null>2) close(null);
    }
    char *const env[]={"HOME=/nonexistent","LANG=C","PATH=/bin:/usr/bin",NULL};
    execle(helper,name,(char *)NULL,env);
#else
    execl(helper,name,(char *)NULL);
#endif
    _exit(127);
}
void *wave_shared_map(size_t size,int *fd)
{
    *fd=memfd_create("hmh-wave",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if(*fd<0) return NULL;
    if(!ftruncate(*fd,size) && fcntl(*fd,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)>=0) {
        void *map=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_SHARED,*fd,0);
        if(map!=MAP_FAILED) return map;
    }
    close(*fd);
    *fd=-1;
    return NULL;
}
int wave_fork_helper(int fd,int file,int script)
{
    pid_t pid=fork();
    if(pid==0) child(fd,file,script,-1);
    return (int)pid;
}
void wave_kill_helper(int pid)
{
    if(pid<=0) return;
    kill(pid,SIGKILL);
    while(waitpid(pid,NULL,0)<0 && errno==EINTR) {}
}
static int start_job(WaveJob *job,const char *url,int kind,int maxw,int maxh,
               int volume,int seek_ms,int paused,char error[192],int scope,int output,int speed)
{
    int fd=-1,file=-1,notify=-1;
    int origin=wave_origin(url);
    wave_stop(job);
    if(origin<W_LOCAL || kind<W_PAGE || kind>W_AUDIO) {
        snprintf(error,192,"Unsupported or blocked address");
        return 0;
    }
    if(origin==W_LOCAL && (file=open_local(url))<0) {
        snprintf(error,192,"Unable to open this file under /data or the Wave sample folder");
        return 0;
    }
    WaveShared *m=wave_shared_map(sizeof *m,&fd);
    if(!m) goto fail;
    m->abi=WAVE_ABI;
    m->scope=scope;
    m->eco=getenv("HMH_ECO")!=NULL;
    m->kind=m->result=kind;
    strcpy(m->url,url);
    strcpy(m->final_url,url);
    m->maxw=maxw>0 && maxw<=WAVE_W?maxw:WAVE_W;
    m->maxh=maxh>0 && maxh<=WAVE_H?maxh:WAVE_H;
    atomic_init(&m->stop,0);atomic_init(&m->volume,volume);
    atomic_init(&m->pause,paused);atomic_init(&m->seek_ms,seek_ms);
    atomic_init(&m->speed,speed);
    atomic_init(&m->viewport,0);
    atomic_init(&m->route,output);atomic_init(&m->output_request,0);
    atomic_init(&m->input_w,0);atomic_init(&m->input_h,0);atomic_init(&m->source_fps_x100,0);
    atomic_init(&m->stage,WS_LOADING);atomic_init(&m->tracks,0);
    atomic_init(&m->duration_ms,0);atomic_init(&m->time_ms,0);
    atomic_init(&m->published,0);atomic_init(&m->consumed,0);
    atomic_init(&m->seek_epoch,0);atomic_init(&m->decoded,0);
    atomic_init(&m->skipped,0);atomic_init(&m->samples,0);
    atomic_init(&m->underruns,0);
    atomic_init(&m->level,0);atomic_init(&m->buffering,0);
    if(kind==W_VIDEO) notify=eventfd(0,EFD_NONBLOCK|EFD_CLOEXEC);
    m->notify=notify>=0;
    pid_t pid=fork();
    if(pid==0) child(fd,file,0,notify);
    if(pid<0) { munmap(m,sizeof *m);goto fail; }
    close(fd);
    if(file>=0) close(file);
    job->mem=m;
    job->pid=pid;
    job->notify=notify;
    return 1;
fail:
    if(notify>=0) close(notify);
    if(fd>=0) close(fd);
    if(file>=0) close(file);
    snprintf(error,192,"Cannot start the Wave media process");
    return 0;
}
int wave_start(WaveJob *job,const char *url,int kind,int maxw,int maxh,
               int volume,int seek_ms,int paused,char error[192])
{
    return start_job(job,url,kind,maxw,maxh,volume,seek_ms,paused,error,W_RESOURCE,0,100);
}
int wave_start_output(WaveJob *job,const char *url,int kind,int maxw,int maxh,
                      int volume,int seek_ms,int output,int speed,char error[192])
{
    return start_job(job,url,kind,maxw,maxh,volume,seek_ms,0,error,W_RESOURCE,output,speed);
}
int wave_text_job(WaveJob *job,const char *url,int fetch,char error[192])
{
    if(fetch && wave_origin(url)<W_HTTP) return 0;
    return start_job(job,url,W_PAGE,0,0,0,-1,0,error,fetch?W_FETCH:W_SAME_ORIGIN,0,100);
}
int wave_stage(WaveJob *job)
{
    WaveShared *m=job->mem;
    if(!m) return WS_FAILED;
    if(job->pid>0) {
        int rc=0;
        pid_t p=waitpid(job->pid,&rc,WNOHANG);
        if(p>0 || (p<0 && errno==ECHILD)) {
            job->pid=0;
            if(m->stage!=WS_DONE && m->stage!=WS_FAILED) {
                snprintf(m->error,sizeof m->error,"%s",
                         WIFEXITED(rc) && WEXITSTATUS(rc)==127?
                         "Media helper unavailable. Install the Wave runtime.":
                         "Media process stopped unexpectedly");
                m->stage=WS_FAILED;
            }
        }
    }
    int stage=m->stage;
    uint64_t pending=m->published-m->consumed;
    if(stage==WS_DONE && m->kind==W_VIDEO && pending>=2 && pending<=3) return WS_PLAYING;
    return stage;
}
void wave_seek(WaveShared *m,int ms)
{
    if(!m || ms<0) return;
    m->seek_epoch++;
    m->consumed=m->published;
    m->seek_ms=ms;
}
static int acquire_frame(WaveJob *job,WaveFrame *out,int borrow)
{
    WaveShared *m=job->mem;
    if(!m) return 0;
    if(job->notify>=0) {
        uint64_t signal;
        /* Drain before looking at the queue. A publish racing with this
         * read remains visible either in the queue or in the next poll. */
        while(read(job->notify,&signal,sizeof signal)<0 && errno==EINTR) {}
    }
    unsigned slots=wave_slots(m);
    uint64_t next=m->consumed;
    uint64_t count=m->published-next;
    if(count>slots) return -1;
    if(out->borrowed) {
        if(!borrow || !count) return -1;
        if(count==1) return 0;
        /* Release only after another slot is ready. The producer may
         * immediately reuse the old one, so drop every pointer to it. */
        *out=(WaveFrame){0};
        m->consumed=++next;
        count--;
    }
    while(count && m->frame[next%slots].epoch!=m->seek_epoch) {
        m->consumed=++next;
        count--;
    }
    if(!count) return 0;
    unsigned slot=(unsigned)(next%slots);
    int w=m->frame[slot].w,h=m->frame[slot].h;
    if(w<1 || h<1 || w>WAVE_W || h>WAVE_H) return -1;
    int format=m->frame[slot].format;
    if(format<WF_BGRA || format>WF_YUV709) return -1;
    size_t size=wave_payload(w,h,format);
    if(size>sizeof m->data.pixels[0]) return -1;
    if(borrow) {
        free(out->pixels);
        *out=(WaveFrame){.pixels=m->data.pixels[slot],.w=w,.h=h,
                         .pts=m->frame[slot].pts,.format=format,.borrowed=1};
        return 1;
    }
    if(w!=out->w || h!=out->h || format!=out->format || !out->pixels) {
        unsigned *copy=realloc(out->pixels,size);
        if(!copy) return -1;
        out->pixels=copy;
        out->w=w;out->h=h;out->format=format;
    }
    memcpy(out->pixels,m->data.pixels[slot],size);
    out->pts=m->frame[slot].pts;
    m->consumed=next+1;
    return 1;
}
int wave_take(WaveJob *job,WaveFrame *out) { return acquire_frame(job,out,0); }
int wave_borrow(WaveJob *job,WaveFrame *out) { return acquire_frame(job,out,1); }
int wave_retain(WaveFrame *frame)
{
    if(!frame->borrowed) return 1;
    size_t bytes=wave_payload(frame->w,frame->h,frame->format);
    unsigned *copy=malloc(bytes);
    if(!copy) {*frame=(WaveFrame){0};return 0;}
    memcpy(copy,frame->pixels,bytes);
    frame->pixels=copy;frame->borrowed=0;
    return 1;
}
void wave_clear(WaveFrame *frame)
{
    if(!frame->borrowed) free(frame->pixels);
    *frame=(WaveFrame){0};
}
void wave_stop(WaveJob *job)
{
    if(job->mem) job->mem->stop=1;
    if(job->pid>0) {
        /* No wait for the network or a slow codec in the desktop event loop. */
        wave_kill_helper(job->pid);
    }
    if(job->mem && job->notify>=0) close(job->notify);
    if(job->mem) munmap(job->mem,sizeof *job->mem);
    *job=(WaveJob){0};
}
