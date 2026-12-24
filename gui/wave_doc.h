#ifndef HMH_WAVE_DOC_H
#define HMH_WAVE_DOC_H
#include "wave_wire.h"
#include "wave_script.h"
#include "gui.h"
#include <stddef.h>
#include <stdint.h>

#define WAVE_NODES 8192
#define WAVE_DEPTH 48
#define WAVE_RULES 192
#define WAVE_BOXES 24576
#define WAVE_ASSETS 48
#define WAVE_CSS 4
#define WAVE_TRANSPARENT 0x1000000u
#define WAVE_ARENA (4u*1024*1024)

typedef struct WAttr WAttr;
typedef struct WNode WNode;
typedef struct WBlock WBlock;
typedef struct WRule WRule;
struct WAttr { WAttr *next; char *name,*value;
    size_t writable; };
struct WNode {
    WNode *parent,*first,*last,*next,*previous;
    WAttr *attrs;
    void *inline_style,*vector;
    char name[24];
    const char *text,*link,*visual;
    int y,asset,number,script_id;
    unsigned listeners,text_room;
    unsigned char hidden_override,open_override;
    unsigned short ordinal,child_count;
};
typedef struct WPicture WPicture;
struct WPicture {
    WPicture *next;
    const WNode *group;
    const char *url;
    int width,minimum,maximum;
};
#define W_TRACKS 8
typedef struct {
    int kind;
    const char *src,*poster,*alt,*track;
    const char *tracks[W_TRACKS],*labels[W_TRACKS];
    int ntracks,current_track,caption_delay;
    WPicture *picture;
    const char *fallback[3];
    int alternatives,caption_on,loop,speed;
    WNode *node;
    int w,h; /* intrinsic dimensions supplied by the image decoder */
} WAsset;
typedef struct {
    unsigned color[4];
    unsigned short stop[4];
    int angle,count;
} WGradient;
#define WAVE_GRADIENTS 96
enum WBoxType { BOX_RECT, BOX_TEXT, BOX_VECTOR, BOX_MEDIA, BOX_FIELD, BOX_ACTION, BOX_DISCLOSURE };
enum WText { W_BOLD=1, W_UNDERLINE=2, W_PRE=4, W_ITALIC=8, W_MONO=16, W_STRIKE=32, W_RTL=64 };
typedef struct {
    int type,x,y,w,h;
    unsigned fg,bg;
    int size,flags,radius,word_gap;
    union { int asset,gradient; };
    const char *text,*href;
    size_t length;
    WNode *node;
} WBox;
typedef struct {
    char base[WAVE_URL],origin[WAVE_URL],title[200];
    WNode *root;
    WBlock *arena;
    void *recycle_decl,*recycle_grid,*recycle_tokens;
    size_t reserved,vector_bytes;
    int vector_work,canvas_work;
    size_t canvas_bytes;
    int nodes,truncated,scripted,has_base,direct;
    struct {const char *url,*code;} scripts[WS_SCRIPTS];
    int nscripts,script_bytes,handlers;
    WRule *rules;
    int nrules;
    const char *sheets[WAVE_CSS];
    int nsheets;
    WAsset assets[WAVE_ASSETS];
    int nassets;
    WBox *boxes;
    int nboxes,capacity,width,height,zoom,view_height;
    unsigned background;
    int page_gradient,ngradients;
    WGradient gradients[WAVE_GRADIENTS];
} WDocument;

#define W_COLUMNS 12
typedef struct {
    int count,automatic,minimum,tracks[W_COLUMNS]; /* <0: fr units x100, >0: px */
} WGrid;
typedef struct {
    unsigned fg,bg,border;
    int font,flags,align,display;
    int margin[4],padding[4];
    int width,min_width,max_width,height,min_height,radius,line,center;
    int gaps[2],vertical,reverse,wrap,justify,cross,grow,basis;
    WGrid grid;
    WGradient gradient;
    struct WTokens *vars[24];
    int nvars;
} WStyle;
enum WDisplay { WD_INLINE,WD_BLOCK,WD_NONE,WD_ROW,WD_FLEX,WD_GRID };
static inline int w_min(int a,int b) { return a<b?a:b; }
static inline int w_max(int a,int b) { return a>b?a:b; }
static inline int w_clamp(int x,int a,int b) { return w_min(b,w_max(a,x)); }

const char *wave_attr(const WNode *node,const char *name);
int wave_has(const WNode *node,const char *name);
int wave_tag(const WNode *node,const char *name);
int wave_token(const char *value,const char *word);
void *wave_alloc(WDocument *d,size_t size);
char *wave_string(WDocument *d,const char *s,size_t n);
int wave_parse(WDocument *d,const char *url,const char *html,int plain);
const char *wave_picture(const WAsset *a,int viewport,int width);
int wave_direct(WDocument *d,const char *url,int kind);
void wave_release(WDocument *d);
const char *wave_attributes(WDocument *d,WNode *node,const char *s,int *closed);
int wave_color(const char *s);
void wave_gradient_fill(Canvas *c,int x,int y,int w,int h,int r,const WGradient *gradient);
double wave_svg_ratio(const WNode *n);
const WaveFrame *wave_svg_paint(WDocument *d,WNode *n,int w,int h,unsigned ink);
int wave_canvas_apply(WDocument *d,WNode *n,const char *cmd);
const WaveFrame *wave_canvas_view(const WNode *n);
void wave_canvas_size(const WNode *n,int *w,int *h);
int wave_draw_path(WDocument *d,WaveFrame *f,const char *path_data,const double transform[6],
                   unsigned color,double alpha,double pen,int even);
void wave_discard_style(WDocument *d,WNode *node);
void wave_stylesheet(WDocument *d,const char *css,size_t length);
WStyle wave_style(WDocument *d,WNode *n,const WStyle *parent);
int wave_layout(WDocument *d,int width,int zoom);
WNode *wave_dom_create(WDocument *d,const char *tag);
int wave_dom_move(WDocument *d,WNode *node,WNode *parent,WNode *before);
int wave_dom_setattr(WDocument *d,WNode *node,const char *key,const char *value);
int wave_dom_text(WDocument *d,WNode *node,const char *value);
int wave_anchor(const WDocument *d,const char *id);
WNode *wave_listener(WNode *node,int type);
const WBox *wave_hit(const WDocument *d,int x,int y);
const WBox *wave_media_box(const WDocument *d,int idx);

int wave_codepoint(const char **p);
int wave_advance(int cp,int px,int flags);
int wave_measure(const char *s,int px,int flags);
void wave_text(Canvas *c,int x,int y,const char *s,size_t length,unsigned fg,int px,int flags);
void wave_label(Canvas *c,int x,int y,int maxw,const char *s,unsigned fg,int px,int flags);
void wave_font_free(void);
#endif
