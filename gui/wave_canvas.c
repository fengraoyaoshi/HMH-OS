/* Bounded Canvas 2D command sink. Script input is untrusted, including
 * coordinates, text, dimensions and transform state. Pixel memory stays
 * inside the WM. Canvas and SVG share geometry, not executable content. */
#include "wave_doc.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

typedef struct { WaveFrame frame; size_t capacity; } Bitmap;

static int dimension(const WNode *n,const char *name,int fallback)
{
    const char *s=wave_attr(n,name);
    char *end;
    long v=strtol(s,&end,10);
    return !*end && v>0 && v<=4096?(int)v:fallback;
}
void wave_canvas_size(const WNode *n,int *w,int *h)
{
    *w=dimension(n,"width",300);
    *h=dimension(n,"height",150);
}
const WaveFrame *wave_canvas_view(const WNode *n)
{
    const Bitmap *b=n?n->vector:NULL;
    return b && b->frame.pixels?&b->frame:NULL;
}
static WaveFrame *backing(WDocument *d,WNode *n,int w,int h)
{
    Bitmap *b=n->vector;
    if(!b) {
        b=wave_alloc(d,sizeof *b);
        if(!b) return NULL;
        n->vector=b;
    }
    double scale=fmin(1.,512./w_max(w,h));
    int bw=w_max(1,(int)(w*scale+.5)),bh=w_max(1,(int)(h*scale+.5));
    size_t bytes=(size_t)bw*bh*4;
    if(bytes>b->capacity) {
        size_t cap=1024;
        while(cap<bytes) cap*=2;
        if(d->canvas_bytes+cap>2*1024*1024) return NULL;
        unsigned *pixels=wave_alloc(d,cap);
        if(!pixels) return NULL;
        b->frame.pixels=pixels;b->capacity=cap;
        d->canvas_bytes+=cap;
    }
    b->frame.w=bw;b->frame.h=bh;
    return &b->frame;
}
static int values(const char **p,double *a,int n)
{
    for(int i=0;i<n;i++) {
        char *end;
        double v=strtod(*p,&end);
        if(end==*p || !isfinite(v) || fabs(v)>65536) return 0;
        a[i]=v;*p=end;
    }
    while(**p==' ') (*p)++;
    return 1;
}
static int caption(WaveFrame *f,const double *m,const char *p,unsigned fg,double alpha)
{
    double a[5];
    if(!values(&p,a,5) || !*p || m[1] || m[2] || m[0]<=0 || m[3]<=0) return 0;
    int size=w_clamp((int)(a[0]*m[3]+.5),8,48),flags=a[4]?W_BOLD:0;
    int x=(int)(a[1]*m[0]+m[4]),y=(int)(a[2]*m[3]+m[5])-size;
    if(a[3]) x-=wave_measure(p,size,flags)/(a[3]==1?2:1);
    if(y>=f->h || y+size+5<=0 || x>=f->w) return 0;
    int rows=size+5;
    unsigned *mask=calloc((size_t)rows*f->w,4);
    if(!mask) return 0;
    Canvas c;
    canvas_init(&c,mask,f->w,rows);
    wave_text(&c,x,0,p,strlen(p),0xffffff,size,flags);
    for(int j=w_max(0,-y);j<rows && y+j<f->h;j++) for(int i=0;i<f->w;i++) {
        unsigned k=(unsigned)((mask[j*f->w+i]&255)*alpha+.5);
        if(!k) continue;
        unsigned *pixel=f->pixels+(j+y)*f->w+i;
        unsigned old=((*pixel>>24)*(255-k)+127)/255,total=old+k,out=total<<24;
        for(int b=0;b<24;b+=8)
            out|=((((fg>>b)&255)*k+((*pixel>>b)&255)*old+total/2)/total)<<b;
        *pixel=out;
    }
    free(mask);
    return 1;
}
int wave_canvas_apply(WDocument *d,WNode *n,const char *cmd)
{
    if(!wave_tag(n,"canvas") || !cmd || !cmd[0] || cmd[1]!=' ' || d->canvas_work>=4500000) return 0;
    int w,h;
    wave_canvas_size(n,&w,&h);
    char op=*cmd;cmd+=2;
    if(op=='D') {
        double dims[2];
        if(!values(&cmd,dims,2)) return 0;
        int nw=w_clamp((int)dims[0],1,4096),nh=w_clamp((int)dims[1],1,4096);
        WaveFrame *f=backing(d,n,nw,nh);
        if(!f) return 0;
        char v[16];
        snprintf(v,sizeof v,"%d",nw);wave_dom_setattr(d,n,"width",v);
        snprintf(v,sizeof v,"%d",nh);wave_dom_setattr(d,n,"height",v);
        d->canvas_work+=f->w*f->h;
        memset(f->pixels,0,(size_t)f->w*f->h*4);
        return 2;
    }
    WaveFrame *f=backing(d,n,w,h);
    if(!f) return 0;
    double sx=(double)f->w/w,sy=(double)f->h/h;
    if(op=='C') {
        double a[4];
        if(!values(&cmd,a,4)) return 0;
        int left=w_clamp((int)floor(sx*fmin(a[0],a[0]+a[2])),0,f->w);
        int right=w_clamp((int)ceil(sx*fmax(a[0],a[0]+a[2])),0,f->w);
        int top=w_clamp((int)floor(sy*fmin(a[1],a[1]+a[3])),0,f->h);
        int end=w_clamp((int)ceil(sy*fmax(a[1],a[1]+a[3])),0,f->h);
        d->canvas_work+=(right-left)*(end-top);
        for(int j=top;j<end;j++)
            memset(f->pixels+j*f->w+left,0,(size_t)(right-left)*4);
        return 1;
    }
    if(op!='T' && op!='S' && op!='F') return 0;
    char key[64];
    size_t len=strcspn(cmd," ");
    if(!len || len>=sizeof key) return 0;
    memcpy(key,cmd,len);key[len]=0;cmd+=len;
    int color=wave_color(key);
    if(color<0 || (unsigned)color>=WAVE_TRANSPARENT) return 0;
    double a[7];
    if(!values(&cmd,a,7) || a[0]<=0 || a[0]>1) return 0;
    double m[6];
    for(int i=0;i<6;i++) {
        m[i]=a[i+1]*(i%2?sy:sx);
        if(fabs(m[i])>(i<4?128:65536)) return 0;
    }
    if(op=='T') {
        d->canvas_work+=f->w*54;
        return caption(f,m,cmd,(unsigned)color,a[0]);
    }
    double extra;
    if(!values(&cmd,&extra,1) || !*cmd || extra<0 || extra>512) return 0;
    return wave_draw_path(d,f,cmd,m,(unsigned)color,a[0],
                          op=='S'?fmax(.05,extra):0,op=='F' && extra!=0);
}
