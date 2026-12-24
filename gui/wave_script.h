/* Snapshot/event protocol for the optional, isolated JavaScript runtime.
 * Every variable-sized field is an offset or a bounded copy, never a pointer. */
#ifndef WAVE_SCRIPT_H
#define WAVE_SCRIPT_H
#include <stdint.h>
#include <stdatomic.h>
#include "wave_wire.h"
#define WS_ABI 0x574a5306u
#define WS_NODES 256
#define WS_SCRIPTS 8
#define WS_CODE_LIMIT (128*1024)
#define WS_DATA (256*1024)
#define WS_COMMANDS 80
#define WS_VALUE 2048
enum ScriptPhase { JS_IDLE,JS_EVAL,JS_EVENT,JS_REPLY,JS_HALT };
enum ScriptEvent { JS_CLICK,JS_TIMEUPDATE,JS_PLAY,JS_PAUSE,JS_ENDED,JS_TIMER,JS_METADATA,JS_CHANGE,JS_FETCH,
                   JS_DATA,JS_MEDIA_ERROR,JS_VOLUME,JS_WAITING,JS_PLAYING,JS_RATE,JS_EVENT_COUNT };
enum ScriptAttr { SA_TAG,SA_ID,SA_CLASS,SA_TEXT,SA_SRC,SA_STYLE,SA_CLICK,SA_TITLE,SA_VALUE,SA_HREF,SA_HIDDEN,SA_LANG,SA_DIR,SA_WIDTH,SA_HEIGHT,SA_COUNT };
enum ScriptOperation { SC_TEXT,SC_CLASS,SC_STYLE,SC_HIDDEN,SC_SRC,SC_POSTER,SC_VALUE,
                       SC_PLAY,SC_PAUSE,SC_SEEK,SC_VOLUME,SC_MUTE,SC_TITLE,SC_LISTEN,
                       SC_CREATE,SC_ATTACH,SC_REMOVE,SC_HREF,SC_ID,SC_SHEET,SC_LANG,SC_DIR,SC_FETCH,SC_CANVAS,SC_RATE,SC_COUNT };
typedef struct {
    int parent;
    uint32_t attr[SA_COUNT];
} ScriptNode;
typedef struct { int op,id; char value[WS_VALUE]; } ScriptCommand;
typedef struct {
    uint32_t abi;
    atomic_int phase;
    int nodes,scripts,width,height,chinese;
    uint32_t url,title,source[WS_SCRIPTS];
    ScriptNode dom[WS_NODES];
    char data[WS_DATA];
    int event,target,active,time_ms,duration_ms,paused,volume,speed;
    int media_w,media_h,total_frames,dropped,ready_state,ended,failed,buffering;
    char media_src[WAVE_URL];
    int commands,exceptions,timer_ms;
    int status;
    char response[WAVE_FETCH_LIMIT+1],location[WAVE_URL];
    ScriptCommand command[WS_COMMANDS];
    char error[160],value[384];
} ScriptWire;
#endif
