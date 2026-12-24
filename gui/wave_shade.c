/* CSS linear gradients in clipped, rounded boxes. No image-sized cache.
 * The starting phase is relative to the unclipped row. Redrawing a stripe
 * must produce the same bytes as drawing the entire rectangle. */
#include "wave_doc.h"
#include "pixels.h"
#include <math.h>

static void flat(unsigned *dst,int len,unsigned rgb)
{
    for(int i=0;i<len;i++) dst[i]=rgb;
}
static int cut_at(double base,double step,int stop,int lo,int hi)
{
    if(stop<=base+lo*step) return lo;
    if(stop>base+(hi-1)*step || step<=0) return hi;
    return w_clamp((int)ceil((stop-base)/step),lo,hi);
}
void wave_gradient_fill(Canvas *c,int x,int y,int w,int h,int r,const WGradient *g)
{
    if(w<=0 || h<=0 || g->count<2 || g->count>4) return;
    x+=c->ox;y+=c->oy;
    int left=w_max(0,c->cx0-x),right=w_min(w,c->cx1-x);
    int start=w_max(0,c->cy0-y),end=w_min(h,c->cy1-y);
    if(right<=left || end<=start) return;
    r=w_min(r,w_min(w,h)/2);
    double dx,dy;
    if(g->angle<0) {
        dx=g->angle>=-2?h:-h;
        dy=g->angle==-1 || g->angle==-4?-w:w;
    } else {
        double a=g->angle*(3.141592653589793/1800.0);
        dx=sin(a);dy=-cos(a);
        if(fabs(dx)<1e-9) dx=0;
        if(fabs(dy)<1e-9) dy=0;
    }
    int stop[4],n=g->count;
    unsigned rgb[4];
    for(int i=0;i<n;i++) {
        stop[i]=dx<0?10000-g->stop[n-1-i]:g->stop[i];
        rgb[i]=g->color[dx<0?n-1-i:i];
    }
    if(dx<0) {dx=-dx;dy=-dy;}
    double scale=10000.0/(dx*w+fabs(dy)*h);
    double step=dx*scale;
    for(int j=start;j<end;j++) {
        int rim=r-w_min(j,h-1-j),inset=0;
        if(rim>0) inset=r-(int)sqrt((double)r*r-(rim-.5)*(rim-.5));
        int lo=w_max(left,inset),last=w_min(right,w-inset);
        if(lo>=last) continue;
        double base=5000.0+((.5-.5*w)*dx+(j+.5-.5*h)*dy)*scale;
        unsigned *row=c->px+(size_t)(y+j)*c->w;
        for(int i=0;i<n && lo<last;i++) {
            int hi=cut_at(base,step,stop[i],lo,last);
            if(hi<=lo) continue;
            if(!i || stop[i]==stop[i-1]) flat(row+(x+lo),hi-lo,rgb[i]);
            else {
                double k=(double)PIX_ONE/(stop[i]-stop[i-1]);
                long long inc=llround(step*k);
                long long at=llround((base-stop[i-1])*k)+inc*lo;
                if(at<0) at=0;
                if(at>PIX_ONE) at=PIX_ONE;
                if(hi-lo==1) inc=0;
                pix_ramp(row+(x+lo),hi-lo,rgb[i-1],rgb[i],(int)at,(int)inc);
            }
            lo=hi;
        }
        if(lo<last) flat(row+(x+lo),last-lo,rgb[n-1]);
    }
}
