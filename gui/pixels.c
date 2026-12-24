#include "pixels.h"

/* Keep the division and round-down order identical to gui.c, even for
 * fully transparent/opaque spans. The spare high byte is always cleared. */
static inline uint32_t over(uint32_t d, uint32_t s, unsigned a)
{
    unsigned b = 255 - a;
    unsigned r = (((s >> 16) & 255)*a + ((d >> 16) & 255)*b)/255;
    unsigned g = (((s >> 8) & 255)*a + ((d >> 8) & 255)*b)/255;
    unsigned blue = ((s & 255)*a + (d & 255)*b)/255;
    return r << 16 | g << 8 | blue;
}

void ref_tint(uint32_t *d, size_t n, uint32_t rgb, unsigned a)
{
    for (size_t i=0; i<n; i++) d[i] = over(d[i], rgb, a);
}

void ref_mix(uint32_t *d, const uint32_t *b, const uint32_t *f, size_t n, unsigned a)
{
    for (size_t i=0; i<n; i++) d[i] = over(b[i], f[i], a);
}

void ref_rgb565(uint16_t *d, const uint32_t *s, size_t n)
{
    for (size_t i=0; i<n; i++) {
        uint32_t c = s[i];
        d[i] = ((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31);
    }
}

static inline uint32_t half(uint32_t a, uint32_t b)
{
    return (a & b) + (((a ^ b) & 0xfefefefeu) >> 1);
}

void ref_expand(uint32_t *d, const uint32_t *p, const uint32_t *q, size_t n)
{
    for (size_t i=0; i<n; i++) {
        size_t x=i>>1;
        uint32_t top = i&1 ? half(p[x],p[x+1]) : p[x];
        d[i] = q ? half(top, i&1 ? half(q[x],q[x+1]) : q[x]) : top;
    }
}

#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
#define ROWS_SSE2
extern void hmh_resample2(uint32_t *,const uint32_t *,const PixTap *,size_t);
/* SysV AMD64. Assembly handles only whole groups. No runtime CPUID
 * needed for SSE2 on x86-64. No MMX state or extra memory allocation. */
extern void hmh_tint4(uint32_t *, size_t, uint32_t, unsigned);
extern void hmh_mix4(uint32_t *, const uint32_t *, const uint32_t *, size_t, unsigned);
extern void hmh_rgb8(uint16_t *, const uint32_t *, size_t);
extern void hmh_expand8(uint32_t *, const uint32_t *, const uint32_t *, size_t);
#endif

void pix_tint(uint32_t *d, size_t n, uint32_t rgb, unsigned a)
{
#ifdef ROWS_SSE2
    if (n>=4) {
        size_t len=n&~(size_t)3;
        hmh_tint4(d,len,rgb,a);
        d+=len; n-=len;
    }
#endif
    if (n) ref_tint(d,n,rgb,a);
}

void pix_mix(uint32_t *d, const uint32_t *b, const uint32_t *f, size_t n, unsigned a)
{
#ifdef ROWS_SSE2
    if (n>=4) {
        size_t len=n&~(size_t)3;
        hmh_mix4(d,b,f,len,a);
        d+=len; b+=len; f+=len; n-=len;
    }
#endif
    if (n) ref_mix(d,b,f,n,a);
}

void pix_rgb565(uint16_t *d, const uint32_t *s, size_t n)
{
#ifdef ROWS_SSE2
    if (n>=8) {
        size_t len=n&~(size_t)7;
        hmh_rgb8(d,s,len);
        d+=len; s+=len; n-=len;
    }
#endif
    if (n) ref_rgb565(d,s,n);
}

void pix_expand(uint32_t *d, const uint32_t *p, const uint32_t *q, size_t n)
{
#ifdef ROWS_SSE2
    if (n>=8) {
        size_t len=n&~(size_t)7;
        hmh_expand8(d,p,q,len);
        d+=len; p+=len/2; if (q) q+=len/2;
        n-=len;
    }
#endif
    if (n) ref_expand(d,p,q,n);
}

void ref_resample(uint32_t *d,const uint32_t *src,const PixTap *map,size_t n)
{
    for(size_t i=0;i<n;i++) {
        const uint32_t *p=src+map[i].idx;
        unsigned t=map[i].t,a=p[0],b=p[1];
        unsigned rb=((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)>>8;
        unsigned ag=(((a>>8)&0xff00ff)*(256-t)+((b>>8)&0xff00ff)*t);
        d[i]=(rb&0x00ff00ff)|(ag&0xff00ff00);
    }
}
void pix_resample(uint32_t *d,const uint32_t *src,const PixTap *map,size_t n)
{
#ifdef ROWS_SSE2
    if(n>=2) {
        size_t len=n&~(size_t)1;
        hmh_resample2(d,src,map,len);
        d+=len;map+=len;n-=len;
    }
#endif
    if(n) ref_resample(d,src,map,n);
}

static inline uint32_t lerp_bgra(uint32_t a,uint32_t b,unsigned t)
{
    unsigned rb=((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)>>8;
    unsigned ag=(((a>>8)&0xff00ff)*(256-t)+((b>>8)&0xff00ff)*t);
    return (rb&0x00ff00ff)|(ag&0xff00ff00);
}
void ref_present(uint32_t *d,const uint32_t *a,const uint32_t *b,size_t n,unsigned t,int photo)
{
    for(size_t i=0;i<n;i++) {
        unsigned bgra=t?lerp_bgra(a[i],b[i],t):a[i];
        unsigned opacity=bgra>>24;
        if(photo && opacity<255) bgra=lerp_bgra(d[i],bgra,opacity);
        d[i]=bgra&0xffffff;
    }
}
void pix_present(uint32_t *d,const uint32_t *a,const uint32_t *b,size_t n,unsigned t,int photo)
{
#ifdef ROWS_SSE2
    extern void hmh_present4(uint32_t *,const uint32_t *,const uint32_t *,size_t,unsigned,int);
    if(n>=4) {
        size_t len=n&~(size_t)3;
        hmh_present4(d,a,b,len,t,photo);
        d+=len;a+=len;b+=len;n-=len;
    }
#endif
    if(n) ref_present(d,a,b,n,t,photo);
}

void ref_bgr24(uint8_t *d,const uint32_t *src,size_t n)
{
    for(size_t i=0;i<n;i++) {
        uint32_t c=src[i];
        d[3*i]=(uint8_t)c;
        d[3*i+1]=(uint8_t)(c>>8);
        d[3*i+2]=(uint8_t)(c>>16);
    }
}
void pix_bgr24(uint8_t *d,const uint32_t *src,size_t n)
{
#ifdef ROWS_SSE2
    extern void hmh_bgr8(uint8_t *,const uint32_t *,size_t);
    if(n>=8) {
        size_t size=n&~(size_t)7;
        hmh_bgr8(d,src,size);
        d+=3*size;src+=size;n-=size;
    }
#endif
    if(n) ref_bgr24(d,src,n);
}
void ref_glyph(uint32_t *d,const uint8_t *mask,size_t n,uint32_t color)
{
    for(size_t i=0;i<n;i++) d[i]=over(d[i],color,mask[i]);
}
void pix_glyph(uint32_t *d,const uint8_t *mask,size_t n,uint32_t color)
{
#ifdef ROWS_SSE2
    extern void hmh_glyph4(uint32_t *,const uint8_t *,size_t,uint32_t);
    if(n>=4) {
        size_t size=n&~(size_t)3;
        hmh_glyph4(d,mask,size,color);
        d+=size;mask+=size;n-=size;
    }
#endif
    if(n) ref_glyph(d,mask,n,color);
}

/* Q13 coefficients. Luma is scaled by 255/219 and chroma by 255/224.
 * 601 uses Kr=.299, Kb=.114. 709 uses Kr=.2126, Kb=.0722. */
static unsigned channel(int v)
{
    return v<=0?0:v>=(255<<13)?255:(unsigned)v>>13;
}
void ref_yuv420(uint32_t *dst,const uint8_t *y,const uint8_t *u,const uint8_t *v,
                size_t x,size_t n,int hd)
{
    for(size_t i=0;i<n;i++,x++) {
        int l=9539*((int)y[x]-16)+4096;
        int cb=(int)u[x/2]-128,cr=(int)v[x/2]-128;
        unsigned r=channel(l+(hd?14686:13075)*cr);
        unsigned g=channel(l-(hd?1747:3209)*cb-(hd?4366:6660)*cr);
        unsigned b=channel(l+(hd?17305:16525)*cb);
        dst[i]=(r<<16)|(g<<8)|b;
    }
}
void pix_yuv420(uint32_t *dst,const uint8_t *y,const uint8_t *u,const uint8_t *v,
                size_t x,size_t n,int hd)
{
#ifdef ROWS_SSE2
    extern void hmh_yuv8(uint32_t *,const uint8_t *,const uint8_t *,const uint8_t *,
                         size_t,int);
    if(n && (x&1)) {
        ref_yuv420(dst++,y,u,v,x,1,hd);
        ++x;--n;
    }
    size_t vec=n&~(size_t)7;
    if(vec) {
        hmh_yuv8(dst,y+x,u+x/2,v+x/2,vec,hd);
        x+=vec;dst+=vec;n-=vec;
    }
#endif
    ref_yuv420(dst,y,u,v,x,n,hd);
}

void pix_double(uint32_t *dst,const uint32_t *src,size_t count)
{
#ifdef ROWS_SSE2
    extern void hmh_double4(uint32_t *,const uint32_t *,size_t);
    size_t n=count&~(size_t)3;
    if(n) {
        hmh_double4(dst,src,n);
        dst+=2*n;src+=n;count-=n;
    }
#endif
    for(size_t i=0;i<count;i++) dst[2*i]=dst[2*i+1]=src[i];
}

static void ramp_tail(uint32_t *d,size_t n,uint32_t a,uint32_t b,int64_t phase,int step)
{
    for(size_t i=0;i<n;i++,phase+=step) {
        unsigned t=phase<=0?0:phase>=PIX_ONE?256u:(unsigned)(phase>>12);
        d[i]=lerp_bgra(a,b,t)&0xffffff;
    }
}
void ref_ramp(uint32_t *d,size_t n,uint32_t a,uint32_t b,int phase,int step)
{
    ramp_tail(d,n,a,b,phase,step);
}
void pix_ramp(uint32_t *d,size_t n,uint32_t a,uint32_t b,int phase,int step)
{
#ifdef ROWS_SSE2
    extern void hmh_ramp4(uint32_t *,size_t,uint32_t,uint32_t,int,int);
    if(n>=4 && n<=INT32_MAX) {
        size_t bulk=n&~(size_t)3;
        int64_t last=phase+(int64_t)step*(bulk-1);
        if(last>=INT32_MIN && last<=INT32_MAX) {
            hmh_ramp4(d,bulk,a,b,phase,step);
            ramp_tail(d+bulk,n-bulk,a,b,last+step,step);
            return;
        }
    }
#endif
    ramp_tail(d,n,a,b,phase,step);
}
