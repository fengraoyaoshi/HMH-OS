#define _GNU_SOURCE
#include "wave_script.h"
#include "wave_wire.h"
#include <quickjs.h>
#include <time.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <linux/futex.h>

extern int restrict_script(void);
extern JSValue js_fragment(JSContext *,JSValueConst,int,JSValueConst *);
static const char adapter[]=
#include "dom.inc"
;
static ScriptWire *wire;
static int64_t deadline,started;
static int64_t now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (int64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}
static int timeout(JSRuntime *rt,void *opaque)
{
    (void)rt;(void)opaque;
    return now()>=deadline;
}
static int halt(const char *reason)
{
    snprintf(wire->error,sizeof wire->error,"%s",reason);
    wire->phase=JS_HALT;
    return 1;
}
static const char *data(uint32_t offset)
{
    if(offset>=WS_DATA) return "";
    return wire->data+offset;
}
static JSValue emit(JSContext *ctx,JSValueConst self,int argc,JSValueConst *args)
{
    (void)self;
    int32_t op,id;
    if(argc<3 || JS_ToInt32(ctx,&op,args[0])<0 || JS_ToInt32(ctx,&id,args[1])<0)
        return JS_EXCEPTION;
    if(id<0 || (op==SC_FETCH?id>=32:op==SC_CREATE?(id!=wire->nodes || id>=WS_NODES):id>=wire->nodes) ||
       op<0 || op>=SC_COUNT || wire->commands>=WS_COMMANDS)
        return JS_FALSE;
    size_t len=0;
    const char *value=JS_ToCStringLen(ctx,&len,args[2]);
    if(!value) return JS_EXCEPTION;
    if(len<WS_VALUE && !memchr(value,0,len) && wire->commands<WS_COMMANDS) {
        ScriptCommand *cmd=wire->command+wire->commands++;
        if(op==SC_CREATE) wire->nodes++;
        cmd->id=id;
        cmd->op=op;
        memcpy(cmd->value,value,len+1);
        JS_FreeCString(ctx,value);
        return JS_TRUE;
    }
    JS_FreeCString(ctx,value);
    return JS_FALSE;
}
static JSValue snapshot(JSContext *ctx)
{
    JSValue doc=JS_NewObject(ctx);
    JS_SetPropertyStr(ctx,doc,"chinese",JS_NewBool(ctx,wire->chinese));
    JS_SetPropertyStr(ctx,doc,"url",JS_NewString(ctx,data(wire->url)));
    JS_SetPropertyStr(ctx,doc,"title",JS_NewString(ctx,data(wire->title)));
    JS_SetPropertyStr(ctx,doc,"width",JS_NewInt32(ctx,wire->width));
    JS_SetPropertyStr(ctx,doc,"height",JS_NewInt32(ctx,wire->height));
    JSValue nodes=JS_NewArray(ctx);
    for(int i=0;i<wire->nodes;i++) {
        ScriptNode *n=wire->dom+i;
        JSValue row=JS_NewArray(ctx);
        JS_SetPropertyUint32(ctx,row,0,JS_NewInt32(ctx,n->parent));
        for(int j=0;j<SA_COUNT;j++)
            JS_SetPropertyUint32(ctx,row,j+1,JS_NewString(ctx,data(n->attr[j])));
        JS_SetPropertyUint32(ctx,nodes,i,row);
    }
    JS_SetPropertyStr(ctx,doc,"nodes",nodes);
    return doc;
}
static void discard_error(JSContext *ctx)
{
    JSValue ex=JS_GetException(ctx);
    JS_FreeValue(ctx,ex);
    wire->exceptions++;
}
static int dispatch(JSContext *ctx,JSValue fn,int ready)
{
    static const char *const events[]={"click","timeupdate","play","pause","ended","timer",
                                        "loadedmetadata","change","fetch","loadeddata","error",
                                        "volumechange","waiting","playing","ratechange"};
    _Static_assert(sizeof events/sizeof *events==JS_EVENT_COUNT,"event table");
    if(wire->event<0 || wire->event>=JS_EVENT_COUNT) return 0;
    int fetched=!ready && wire->event==JS_FETCH;
    JSValue args[]={
        JS_NewString(ctx,ready?"ready":events[wire->event]),
        JS_NewInt32(ctx,wire->target),JS_NewInt32(ctx,wire->active),
        JS_NewInt32(ctx,wire->time_ms),JS_NewInt32(ctx,wire->duration_ms),
        JS_NewBool(ctx,wire->paused),JS_NewInt32(ctx,wire->volume),
        JS_NewInt64(ctx,now()-started),JS_NewString(ctx,wire->value),
        JS_NewInt32(ctx,fetched?wire->status:0),
        fetched?JS_NewString(ctx,wire->response):JS_UNDEFINED,
        fetched?JS_NewString(ctx,wire->location):JS_UNDEFINED,
        JS_NewInt32(ctx,wire->media_w),JS_NewInt32(ctx,wire->media_h),
        JS_NewInt32(ctx,wire->total_frames),JS_NewInt32(ctx,wire->dropped),
        JS_NewInt32(ctx,wire->ready_state),JS_NewBool(ctx,wire->ended),
        JS_NewBool(ctx,wire->failed),JS_NewString(ctx,wire->media_src),
        JS_NewInt32(ctx,wire->speed)
    };
    int argc=sizeof args/sizeof *args;
    JSValue ret=JS_Call(ctx,fn,JS_UNDEFINED,argc,args);
    for(int i=0;i<argc;i++) JS_FreeValue(ctx,args[i]);
    int32_t timer=0;
    if(JS_IsException(ret)) discard_error(ctx);
    else if(JS_ToInt32(ctx,&timer,ret)<0) discard_error(ctx);
    JS_FreeValue(ctx,ret);
    wire->timer_ms=timer;
    JSRuntime *rt=JS_GetRuntime(ctx);
    for(int count=0;JS_IsJobPending(rt);count++) {
        JSContext *where=NULL;
        if(count>=256 || now()>=deadline) return 0;
        /* Promise continuations may schedule timers after dispatch returned. */
        if(!wire->timer_ms || wire->timer_ms>25) wire->timer_ms=25;
        if(JS_ExecutePendingJob(rt,&where)<0 && where) discard_error(where);
    }
    return now()<deadline;
}
int main(void)
{
    struct stat st;
    if(fstat(WAVE_SHARED_FD,&st) || st.st_size!=sizeof(ScriptWire)) return 2;
    wire=mmap(NULL,sizeof *wire,PROT_READ|PROT_WRITE,MAP_SHARED,WAVE_SHARED_FD,0);
    if(wire==MAP_FAILED || wire->abi!=WS_ABI || wire->phase!=JS_EVAL ||
       wire->nodes<1 || wire->nodes>WS_NODES || wire->scripts<0 || wire->scripts>WS_SCRIPTS ||
       wire->data[WS_DATA-1]) return 2;
    if(!restrict_script()) return halt("Script isolation unavailable");
    JSRuntime *rt=JS_NewRuntime();
    if(!rt) return halt("Cannot start JavaScript");
    JS_SetMemoryLimit(rt,12u<<20);
    JS_SetMaxStackSize(rt,512u<<10);
    JS_SetInterruptHandler(rt,timeout,NULL);
    started=now();deadline=started+220;
    JSContext *ctx=JS_NewContext(rt);
    if(!ctx) return halt("Cannot open JavaScript context");
    JSValue create=JS_Eval(ctx,adapter,sizeof adapter-1,"wave-dom.js",JS_EVAL_TYPE_GLOBAL);
    if(!JS_IsFunction(ctx,create)) return halt("Invalid document adapter");
    JSValue args[]={snapshot(ctx),JS_NewCFunction(ctx,emit,"update",3),
                    JS_NewCFunction(ctx,js_fragment,"fragment",1)};
    JSValue handler=JS_Call(ctx,create,JS_UNDEFINED,3,args);
    JS_FreeValue(ctx,args[0]);JS_FreeValue(ctx,args[1]);JS_FreeValue(ctx,args[2]);JS_FreeValue(ctx,create);
    if(!JS_IsFunction(ctx,handler)) return halt("Cannot attach document API");
    for(int i=0;i<wire->scripts;i++) {
        const char *code=data(wire->source[i]);
        JSValue v=JS_Eval(ctx,code,strlen(code),"page.js",JS_EVAL_TYPE_GLOBAL);
        if(JS_IsException(v)) discard_error(ctx);
        JS_FreeValue(ctx,v);
        if(now()>=deadline) return halt("Script exceeded its time budget");
    }
    if(!dispatch(ctx,handler,1)) return halt("Script initialization timed out");
    for(;;) {
        wire->phase=JS_REPLY;
        for(;;) {
            int phase=wire->phase;
            if(phase==JS_EVENT) break;
            if(phase!=JS_REPLY && phase!=JS_IDLE) return 0;
            syscall(SYS_futex,&wire->phase,FUTEX_WAIT,phase,NULL,NULL,0);
        }
        wire->commands=0;
        deadline=now()+75;
        if(!dispatch(ctx,handler,0)) return halt("Web event exceeded its time budget");
    }
}
