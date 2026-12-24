/* Resolve WM damage against each fbdev/DRM scanout buffer independently.
 * If a flip fails and the same address comes back, only its own pending
 * changes are copied. Unknown surfaces and long histories get a full copy. */
#include "scanout.h"
#include "pixels.h"
#include <string.h>

static int covers(GuiDamage a,GuiDamage b)
{
    return a.x<=b.x && a.y<=b.y && a.x+a.w>=b.x+b.w && a.y+a.h>=b.y+b.h;
}
static void stale(ScanBuffer *buf,GuiDamage b)
{
    if(buf->count<0 || b.w<=0 || b.h<=0) return;
    for(int i=0;i<buf->count;) {
        if(covers(buf->dirty[i],b)) return;
        if(covers(b,buf->dirty[i])) buf->dirty[i]=buf->dirty[--buf->count];
        else ++i;
    }
    if(buf->count>=4) buf->count=-1;
    else buf->dirty[buf->count++]=b;
}
/* Inverse of nearest-neighbor floor mapping. Both edges round up so even
 * a one-pixel dirty strip repaints exactly its destination footprint. */
static int edge(int x,int src,int dst)
{
    return (int)(((int64_t)x*dst+src-1)/src);
}
static void pack(uint8_t *out,const uint32_t *row,int count,int bpp)
{
    if(bpp==32) memcpy(out,row,(size_t)count*4);
    else if(bpp==24) pix_bgr24(out,row,(size_t)count);
    else pix_rgb565((uint16_t *)out,row,(size_t)count);
}
static size_t copy_box(ScanSurface d,const uint32_t *src,int sw,int sh,GuiDamage b)
{
    int l=edge(b.x,sw,d.w),r=edge(b.x+b.w,sw,d.w);
    int t=edge(b.y,sh,d.h),bottom=edge(b.y+b.h,sh,d.h);
    if(l>=r || t>=bottom) return 0;
    int bytes=d.bpp/8;
    for(int y=t;y<bottom;y++) {
        const uint32_t *row=src+(size_t)((int64_t)y*sh/d.h)*sw;
        uint8_t *out=d.pixels+(size_t)(y+d.y)*d.pitch+(size_t)(l+d.x)*bytes;
        if(sw==d.w) pack(out,row+l,r-l,d.bpp);
        else if(d.bpp==32 && d.w==2*sw) pix_double((uint32_t *)out,row+b.x,(size_t)b.w);
        else if(d.bpp==32) {
            uint32_t *p=(uint32_t *)out;
            for(int x=l;x<r;x++) *p++=row[d.xmap[x]];
        } else {
            uint32_t temp[256];
            for(int x=l;x<r;) {
                int n=r-x>256?256:r-x;
                for(int i=0;i<n;i++) temp[i]=row[d.xmap[x+i]];
                pack(out,temp,n,d.bpp);
                x+=n;out+=n*bytes;
            }
        }
    }
    return (size_t)(r-l)*(bottom-t);
}
size_t scan_present(ScanHistory *history,ScanSurface d,const uint32_t *src,
                    int sw,int sh,const GuiDamage *changes,int count)
{
    if(!history || !src || !d.pixels || sw<=0 || sh<=0 || d.w<=0 || d.h<=0 ||
       d.x<0 || d.y<0 || (d.bpp!=16 && d.bpp!=24 && d.bpp!=32) ||
       (sw!=d.w && !d.xmap) || d.pitch<((size_t)d.x+d.w)*(d.bpp/8)) return 0;
    ScanBuffer *current=NULL;
    for(int i=0;i<2;i++) {
        ScanBuffer *buf=history->back+i;
        if(!buf->pixels) continue;
        if(d.pixels==buf->pixels) current=buf;
        if(!changes || count<=0 || count>2) {buf->count=-1;continue;}
        for(int k=0;k<count;k++) {
            GuiDamage b=changes[k];
            if(b.x<0 || b.y<0 || b.x>sw || b.y>sh || b.w>sw-b.x || b.h>sh-b.y)
                buf->count=-1;
            else stale(buf,b);
        }
    }
    if(!current) {
        current=&history->back[history->back[0].pixels?1:0];
        *current=(ScanBuffer){.pixels=d.pixels,.count=-1};
    }
    size_t pixels=0;
    if(current->count<0) pixels=copy_box(d,src,sw,sh,(GuiDamage){0,0,sw,sh});
    else for(int i=0;i<current->count;i++)
        pixels+=copy_box(d,src,sw,sh,current->dirty[i]);
    current->count=0;
    return pixels;
}
