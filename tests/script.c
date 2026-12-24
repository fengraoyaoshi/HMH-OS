#define _GNU_SOURCE
#include "wave_wire.h"
#include "wave_script.h"
#include <errno.h>
#include <assert.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/futex.h>

static ScriptWire *s;
static int pid;
static size_t offset;
static unsigned field(const char *s1)
{
    unsigned old=offset;
    offset+=strlen(s1)+1;
    assert(offset<WS_DATA);
    memcpy(s->data+old,s1,offset-old);
    return old;
}
static int response(void)
{
    for(int i=0;i<2500;i++) {
        if(s->phase==JS_REPLY || s->phase==JS_HALT) break;
        int status=0;
        if(waitpid(pid,&status,WNOHANG)>0) {
            if(s->phase==JS_HALT) { pid=0;break; }
            fprintf(stderr,"helper failed (status %d)\n",status);
            exit(1);
        }
        usleep(1000);
    }
    assert(s->phase==JS_REPLY || s->phase==JS_HALT);
    if(s->error[0]) printf("script: %s\n",s->error);
    return s->phase;
}
static int start(const char *script)
{
    int fd;
    s=wave_shared_map(sizeof *s,&fd);
    assert(s);
    s->abi=WS_ABI;
    s->nodes=3;s->scripts=1;s->width=900;s->height=600;s->active=-1;
    offset=1;
    s->url=field("https://example.org/");
    s->dom[0].parent=-1;
    s->dom[0].attr[SA_TAG]=field("body");
    s->dom[1].parent=0;
    s->dom[1].attr[SA_TAG]=field("button");
    s->dom[1].attr[SA_ID]=field("start");
    s->dom[1].attr[SA_TEXT]=field("Go");
    s->dom[2].parent=0;
    s->dom[2].attr[SA_TAG]=field("video");
    s->source[0]=field(script);
    atomic_init(&s->phase,JS_EVAL);
    pid=wave_fork_helper(fd,-1,1);
    close(fd);
    assert(pid>0);
    return response();
}
static void expect(int op,int id,const char *value)
{
    for(int i=0;i<s->commands;i++) {
        ScriptCommand *cmd=s->command+i;
        if(cmd->op==op && cmd->id==id && !strcmp(value,cmd->value)) return;
    }
    fprintf(stderr,"missing op=%d node=%d value=%s after %d exceptions\n",op,id,value,s->exceptions);
    abort();
}
static int event(int type,int target)
{
    s->phase=JS_IDLE;
    s->event=type;s->target=target;
    s->phase=JS_EVENT;
    syscall(SYS_futex,&s->phase,FUTEX_WAKE,1,NULL,NULL,0);
    return response();
}
static void finish(void)
{
    wave_kill_helper(pid);
    munmap(s,sizeof *s);
}
int main(void)
{
    setbuf(stdout,NULL);
    assert(start("let b=document.getElementById('start'),v=document.querySelector('video');"
                 "document.addEventListener('DOMContentLoaded',()=>b.textContent+='!');"
                 "b.addEventListener('click',()=>{b.classList.toggle('green');b.style.fontSize='12px';"
                 "v.volume=.55;v.currentTime=1.25;v.play();setTimeout(()=>v.pause(),32)});"
                 "v.ontimeupdate=()=>b.textContent=String(v.currentTime);"
                 "if(typeof fetch==='function'&&typeof WebSocket==='undefined'&&typeof std==='undefined'&&typeof os==='undefined'&&"
                 "typeof XMLHttpRequest==='undefined') document.title='restricted';")==JS_REPLY);
    expect(SC_TITLE,0,"restricted");expect(SC_TEXT,1,"Go!");
    expect(SC_LISTEN,1,"click");expect(SC_LISTEN,2,"timeupdate");
    assert(event(JS_CLICK,1)==JS_REPLY);
    expect(SC_CLASS,1,"green");expect(SC_STYLE,1,"font-size:12px");
    expect(SC_PLAY,2,"");expect(SC_VOLUME,2,"55");expect(SC_SEEK,2,"1250");
    assert(s->timer_ms>0 && s->timer_ms<=32);
    usleep(60000);
    assert(event(JS_TIMER,0)==JS_REPLY);expect(SC_PAUSE,2,"");
    s->active=2;s->time_ms=1500;
    assert(event(JS_TIMEUPDATE,2)==JS_REPLY);expect(SC_TEXT,1,"1.5");
    assert(!s->exceptions);
    finish();
    puts("DOM, click, CSS, timer, media events passed");
    assert(start("const v=document.querySelector('video');"
                 "v.onloadeddata=()=>{const q=v.getVideoPlaybackQuality();"
                 "if(v.readyState>=v.HAVE_CURRENT_DATA && v.videoWidth===640 && v.videoHeight===360 &&"
                 " q.totalVideoFrames===55 && q.droppedVideoFrames===1 && v.currentSrc.endsWith('.mp4') &&"
                 " v.canPlayType('application/dash+xml')==='maybe' && !v.canPlayType('video/mp4a')) document.title='metrics';};"
                 "v.onerror=()=>{if(v.error && v.paused && !v.ended)document.title='media error';};")==JS_REPLY);
    s->active=2;s->ready_state=3;s->total_frames=55;s->dropped=1;
    s->media_w=640;s->media_h=360;
    strcpy(s->media_src,"https://example.test/video.mp4");
    assert(event(JS_DATA,2)==JS_REPLY);expect(SC_TITLE,0,"metrics");
    s->paused=s->failed=1;
    assert(event(JS_MEDIA_ERROR,2)==JS_REPLY);expect(SC_TITLE,0,"media error");
    finish();
    puts("media dimensions, quality, loadeddata and error events passed");
    assert(start("const v=document.querySelector('video'); v.playbackRate=1.49;"
                 "v.onratechange=()=>{document.title='speed '+v.playbackRate;};")==JS_REPLY);
    expect(SC_RATE,2,"150");
    s->active=2;s->speed=75;
    assert(event(JS_RATE,2)==JS_REPLY);expect(SC_TITLE,0,"speed 0.75");
    finish();puts("playbackRate and ratechange passed");
    assert(start("fetch('/note').then(r=>r.json()).then(j=>document.title=j.title);"
                 "fetch('/post',{method:'POST'}).catch(()=>document.title='post denied');"
                 "fetch('/private',{headers:{x:1}}).catch(()=>document.title='headers denied');"
                 "fetch('/private',{credentials:'include'}).catch(()=>document.title='cookies denied');")==JS_REPLY);
    expect(SC_FETCH,0,"/note");
    expect(SC_TITLE,0,"post denied");expect(SC_TITLE,0,"headers denied");expect(SC_TITLE,0,"cookies denied");
    assert(s->commands==4);
    s->status=200;
    strcpy(s->location,"https://example.org/note");
    strcpy(s->response,"{\"title\":\"done\"}");
    assert(event(JS_FETCH,0)==JS_REPLY);expect(SC_TITLE,0,"done");
    finish();
    puts("restricted GET bridge, JSON and unsupported request options passed");
    assert(start("while(true){}")==JS_HALT);finish();
    assert(start("document.querySelector('button').onclick=()=>{while(true){}};")==JS_REPLY);
    assert(event(JS_CLICK,1)==JS_HALT);finish();
    assert(start("const a=new ArrayBuffer(50000000);document.title='too large'")==JS_REPLY);
    assert(s->exceptions && !s->commands);
    finish();
    assert(start("const flood=()=>Promise.resolve().then(flood);flood()")==JS_HALT);finish();
    puts("script timeouts, allocation limit and microtask saturation passed");
    return 0;
}
