/* Shared proportional text for the desktop and optional applications. */
#include "text_metrics.h"
#include "pixels.h"
#include <stdint.h>
static inline int w_min(int a,int b){return a<b?a:b;}
static inline int w_max(int a,int b){return a>b?a:b;}
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <string.h>
typedef struct {
    unsigned cp,offset;
    int x,y,w,h,advance;
} WMetric;
#include "text_masks.inc"

/* Raster cells are 20 by 20 at two bits of coverage. Map the table lazily
 * and touch only glyphs requested by the current page. Empty slots in the
 * source face fall through to the OS font. */
#define HAN_LEN (4u+(0xa000u-0x4e00u)*100u)
static unsigned char *han;
static int han_tried;
static const unsigned char *han_cell(unsigned cp)
{
    if(cp<0x4e00 || cp>=0xa000) return NULL;
    if(!han_tried) {
        han_tried=1;
#ifdef HMH_HOST
        const char *path="assets/fonts/han.bin";
#else
        const char *path="/usr/share/hmh/fonts/han.bin";
#endif
        int fd=open(path,O_RDONLY);
        if(fd>=0) {
            struct stat st;
            if(!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size==HAN_LEN) {
                void *p=mmap(NULL,HAN_LEN,PROT_READ,MAP_PRIVATE,fd,0);
                if(p!=MAP_FAILED) {
                    if(!memcmp(p,"WCH1",4)) han=p;
                    else munmap(p,HAN_LEN);
                }
            }
            close(fd);
        }
    }
    if(!han) return NULL;
    const unsigned char *p=han+4+(cp-0x4e00)*100;
    for(int i=0;i<100;i++) if(p[i]) return p;
    return NULL;
}
#define SLOTS 384
typedef struct {
    int cp,size,bold,x,y,w,h;
    unsigned char *pixels;
} WGlyph;
static WGlyph cache[SLOTS];

int ui_codepoint(const char **pp)
{
    const unsigned char *p=(const unsigned char *)*pp;
    unsigned cp=*p;
    if(!cp) return 0;
    (*pp)++;
    if(cp<128) return (int)cp;
    if(cp<194 || cp>244) return 0xfffd;
    int n=cp<224?2:cp<240?3:4;
    cp&=127>>n;
    for(int i=1;i<n;i++) {
        if((p[i]&192)!=128) return 0xfffd;
        cp=(cp<<6)|(p[i]&63);
    }
    if((n==3 && cp<2048) || (n==4 && cp<65536) ||
       (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff) return 0xfffd;
    *pp+=(n-1);
    return (int)cp;
}
static const WMetric *metric(unsigned cp)
{
    if(cp>=32 && cp<127) return metrics+cp-32;
    int lo=95,hi=(int)(sizeof metrics/sizeof *metrics)-1;
    while(lo<=hi) {
        int mid=(lo+hi)>>1;
        if(metrics[mid].cp==cp) return &metrics[mid];
        if(metrics[mid].cp<cp) lo=mid+1;
        else hi=mid-1;
    }
    return NULL;
}
static int scaled(int n,int px)
{
    return (n*px+(n<0?-16:16))/32;
}
int ui_advance(int cp,int px,int flags)
{
    if(cp==9) return 4*ui_advance(' ',px,flags);
    if(cp<32 || cp==0x200b || cp==0x200d || cp==0xfeff) return 0;
    const WMetric *m=metric(cp);
    if(!m) return px;
    if(flags&W_MONO) return scaled(20,px);
    return w_max(2,scaled(m->advance,px)+((flags&W_BOLD) && px>=18));
}
int ui_measure(const char *s,int size,int flags)
{
    int w=0;
    if(s) while(*s) w+=ui_advance(ui_codepoint(&s),size,flags);
    return w;
}
/* Box filtering in fixed-point coordinates, cached at the actual CSS size.
 * The fallback is the same 16x16 CJK map shared by all system applications. */
static WGlyph *raster(int cp,int size,int bold)
{
    WGlyph *g=cache+(((unsigned)cp*131u+(unsigned)size*17u+bold*19u)%SLOTS);
    if(g->cp==cp && g->size==size && g->bold==bold && g->pixels) return g;
    const WMetric *m=metric(cp);
    const unsigned char *cell=m?NULL:han_cell(cp);
    const unsigned char *bits=m?NULL:cell?cell:wm_font_bitmap(cp);
    if(!m && !bits) m=metric('?');
    int sw=m?m->w:cell?20:16,sh=m?m->h:cell?20:16;
    int w=m?scaled(sw,size):size,h=m?scaled(sh,size):size;
    if(!w || !h) return NULL;
    unsigned char *buf=realloc(g->pixels,(size_t)(w+1)*h);
    if(!buf) return NULL;
    g->pixels=buf;
    g->cp=cp;g->size=size;g->bold=bold;
    g->w=w+(bold?1:0);g->h=h;
    g->x=m?scaled(m->x,size):0;
    g->y=m?scaled(29+m->y,size):0;
    for(int y=0;y<h;y++) {
        int top=y*sh,bottom=top+sh,prev=0;
        for(int x=0;x<w;x++) {
            int left=x*sw,right=left+sw,sum=0;
            for(int row=top/h;row*h<bottom;row++) {
                int wy=w_min(bottom,(row+1)*h)-w_max(top,row*h);
                for(int col=left/w;col*w<right;col++) {
                    int wx=w_min(right,(col+1)*w)-w_max(left,col*w);
                    int i=row*sw+col;
                    int mask=m?((masks[m->offset+i/2]>>(i%2?0:4))&15):
                        cell?((cell[i/4]>>(6-2*(i%4)))&3)*5:
                        ((bits[i/8]>>(7-i%8))&1)*15;
                    sum+=mask*17*wx*wy;
                }
            }
            int alpha=(sum+sw*sh/2)/(sw*sh);
            *buf++=(unsigned char)(bold?w_max(alpha,prev):alpha);
            prev=alpha*3/4;
        }
        if(bold) *buf++=(unsigned char)prev;
    }
    return g;
}
void ui_text(Canvas *c,int x,int y,const char *s,size_t length,unsigned fg,int size,int flags)
{
    int start=x;
    if(!s || size<8 || size>64 || c->oy+y>=c->cy1 || c->oy+y+size*2<c->cy0) return;
    const char *end=s+length;
    while(s<end && *s && x+c->ox<c->cx1) {
        int cp=ui_codepoint(&s);
        int step=ui_advance(cp,size,flags);
        if(cp>32 && step && x+c->ox+size*2>=c->cx0) {
            WGlyph *g=raster(cp,size,flags&W_BOLD);
            if(g) {
                int ty=c->oy+y+g->y;
                for(int j=w_max(0,c->cy0-ty);j<w_min(g->h,c->cy1-ty);j++) {
                    int tx=c->ox+x+g->x+((flags&W_ITALIC)?(g->h-j)/5:0);
                    int left=w_max(0,c->cx0-tx),right=w_min(g->w,c->cx1-tx);
                    if(left>=right) continue;
                    const unsigned char *a=g->pixels+j*g->w;
                    unsigned *dst=c->px+(size_t)(ty+j)*c->w+(tx+left);
                    pix_glyph(dst,a+left,(size_t)(right-left),fg);
                }
            }
        }
        x+=step;
    }
    if(flags&W_UNDERLINE) hline(c,start,y+size+2,x-start,fg);
    if(flags&W_STRIKE) hline(c,start,y+size/2,x-start,fg);
}
void ui_label(Canvas *c,int x,int y,int maxw,const char *s,unsigned fg,int size,int flags)
{
    if(!s || maxw<1) return;
    Canvas clip=*c;
    canvas_clip(&clip,c->ox+x,c->oy+y-size/3,maxw,size*2);
    ui_text(&clip,x,y,s,strlen(s),fg,size,flags);
}
void ui_font_free(void)
{
    for(int i=0;i<SLOTS;i++) free(cache[i].pixels);
    memset(cache,0,sizeof cache);
    if(han) munmap(han,HAN_LEN);
    han=NULL;han_tried=0;
}
