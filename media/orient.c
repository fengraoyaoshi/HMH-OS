#include "orient.h"
#include <string.h>

int wave_orientation(const int32_t matrix[9])
{
    /* Only orthogonal rotations/reflections. A skew, perspective transform or
     * arbitrary camera angle must not be mistaken for a quarter-turn. */
    int64_t a=matrix[0],b=matrix[1],c=matrix[3],d=matrix[4];
    if(matrix[2] || matrix[5] || matrix[8]<=0) return 0;
    if(b && c && a*a<=b*b/4096 && d*d<=c*c/4096)
        return TURN_XY | (c<0?MIRROR_X:0) | (b<0?MIRROR_Y:0);
    if(a && d && b*b<=a*a/4096 && c*c<=d*d/4096)
        return (a<0?MIRROR_X:0) | (d<0?MIRROR_Y:0);
    return 0;
}

#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
void hmh_transpose8(uint8_t *,ptrdiff_t,const uint8_t *,ptrdiff_t);
#endif

void wave_orient_plane(uint8_t *dst,ptrdiff_t ds,const uint8_t *src,ptrdiff_t ss,
                       int w,int h,int bytes,int mode)
{
    if(w<=0 || h<=0 || (bytes!=1 && bytes!=4)) return;
    int tx=mode&TURN_XY,rx=mode&MIRROR_X,ry=mode&MIRROR_Y;
    /* Reverse entire row traversals, never the components within a pixel. */
    if(ry) {dst+=(tx?w-1:h-1)*ds;ds=-ds;}
    if(tx && rx) {src+=(h-1)*ss;ss=-ss;}
    if(!tx && !rx) {
        for(int y=0;y<h;y++) memcpy(dst+y*ds,src+y*ss,(size_t)w*bytes);
        return;
    }
    int tiled_w=0,tiled_h=0;
#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
    if(tx && bytes==1) {
        tiled_h=h&~7;tiled_w=w&~7;
        for(int y=0;y<tiled_h;y+=8)
            for(int x=0;x<tiled_w;x+=8)
                hmh_transpose8(dst+x*ds+y,ds,src+y*ss+x,ss);
    }
#endif
    for(int y=0;y<h;y++) {
        const uint8_t *row=src+y*ss;
        for(int x=y<tiled_h?tiled_w:0;x<w;x++) {
            uint8_t *to=tx?dst+x*ds+y*bytes:dst+y*ds+(w-1-x)*bytes;
            if(bytes==1) *to=row[x];
            else memcpy(to,row+x*4,4);
        }
    }
}
