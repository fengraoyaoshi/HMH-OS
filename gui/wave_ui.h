#ifndef HMH_WAVE_UI_H
#define HMH_WAVE_UI_H
#include "wave_doc.h"
#include "wave_vtt.h"
#define W_HISTORY 32
#define W_TABS 8
#define W_FIELDS 20
#define W_BOOKMARKS 32
#define W_BAR 54
#define W_IMG_BUDGET (12*1024*1024)
enum WaveAction {
    ACT_NONE, ACT_BACK, ACT_FORWARD, ACT_HOME, ACT_RELOAD, ACT_ADDRESS,
    ACT_TABS, ACT_BOOKMARK, ACT_FIND, ACT_PREVIOUS, ACT_NEXT, ACT_CANCEL,
    ACT_PLAY, ACT_SEEK, ACT_MUTE, ACT_VOLUME, ACT_SPEED, ACT_FULL, ACT_HELP, ACT_SCROLL
};
typedef struct {
    WaveFrame frame;
    const char *candidate;
    int tried,failed,fallback;
    unsigned last;
} WImage;
typedef struct {
    char url[WAVE_URL];
    int scroll;
} Visit;
typedef struct {
    Visit *visits;
    int pos,count,zoom,resume;
    char title[200],media[WAVE_URL];
} WTab;
typedef struct { int x,y,width,row; } WTabMenu;
typedef struct {char url[WAVE_URL],title[160];} WBookmark;
typedef struct {
    int count,storage;
    uint64_t device,inode;
    WBookmark items[W_BOOKMARKS];
} WLibrary;
typedef struct {
    WNode *node;
    char value[384];
} WField;
typedef struct {
    int id,x,y,w,h;
} WHit;
typedef struct {
    ScriptWire *wire;
    WaveJob download,request;
    struct { int id; char url[WAVE_URL]; } fetch[4];
    int head,outstanding,requests;
    WNode *nodes[WS_NODES];
    int pid,loaded,source,count,busy,gesture,active,state,metadata,duration;
    int data_loaded,last_volume,last_speed,media_state;
    int pending,queued,target[8],event[8];
    unsigned timer,last_time,started;
    int seek[WAVE_ASSETS],volume[WAVE_ASSETS],muted[WAVE_ASSETS];
} WScript;
#define W_FIND_MAX 512
typedef struct { int first,start,last,end; } WMatch;
typedef struct {
    char query[96];
    int total,index,more;
    WMatch match[W_FIND_MAX];
} WFind;
typedef struct {
    int width,height,scroll,zoom,mx,my,restore_scroll,eco;
    unsigned now,notice_until,last_input,last_change;
    int finding;
    WFind find;
    int editing,selected,caret,drag,drag_idx,focus_idx,field;
    int pos,count,loading,load_error,invalid_layout;
    int playing,paused,finished,failed,fillscreen,previous_fullscreen;
    int frames_presented,frames_decoded,frames_skipped;
    int stats,painted,painted_id,rate_x10,rate_frames,srcw,srch,source_fps,samples,underruns;
    unsigned rate_since;
    char video_codec[24],audio_codec[24];
    int volume,unmute,preferred_output,tracks,time_ms,duration_ms,level,buffering,last_asset;
    int image_idx,css_idx;
    int keyboard_focus;
    char url[WAVE_URL],address[WAVE_URL],message[192],media_error[192];
    char hover[WAVE_URL],clipboard[WAVE_URL];
    Visit *history;
    WTab tabs[W_TABS];
    WLibrary library;
    int tab,ntabs,menu,waking;
    WField fields[W_FIELDS];
    WImage images[WAVE_ASSETS];
    WaveJob page,player,image,css,captions;
    WVtt subtitles;
    int source,caption_requested;
    WaveFrame video;
    WDocument doc;
    WScript script;
} WaveUI;
typedef struct {
    int x,y,w,h;
    int rail,rail_end,mid,vol_x,vol_len,full_x,mute_x,speed_x,with_time;
} WControls;
void wave_library_load(WLibrary *book);
int wave_bookmark_index(const WLibrary *book,const char *url);
int wave_bookmark_change(WLibrary *book,int remove,const char *url,const char *title);
int wave_library_page(WaveUI *u);
void wave_find(WFind *find,const WDocument *doc);
WTabMenu wave_tab_menu(WaveUI *u);
int wave_toolbar(WaveUI *u,WHit hit[8]);
WControls wave_controls(int x,int y,int w,int h,int video);
int wave_control_at(WControls k,int x,int y);
void wave_paint(WaveUI *u,Canvas *canvas);
void wave_viewport(WaveUI *u);
int wave_field(WaveUI *u,WNode *node);
int wave_busy(void);
#endif
