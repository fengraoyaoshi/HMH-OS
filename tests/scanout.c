/* Alternate two padded scanout buffers, sometimes presenting repeatedly
 * to the same target to model a failed page flip. Compare every byte, even
 * in the unused letterbox and pitch padding, with a fresh scalar image. */
#include "scanout.h"
#include "pixels.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static unsigned state=123;
static unsigned rnd(void)
{
    state=state*1664525u+1013904223u;
    return state;
}
static void convert(uint8_t *dst,int bpp,unsigned rgb)
{
    if(bpp==16) {
        uint16_t q=((rgb>>8)&0xf800)|((rgb>>5)&0x07e0)|((rgb>>3)&31);
        memcpy(dst,&q,2);
    } else if(bpp==32) memcpy(dst,&rgb,4);
    else {dst[0]=rgb;dst[1]=rgb>>8;dst[2]=rgb>>16;}
}
static void test(int w,int h,int bpp)
{
    enum { SW=29,SH=17 };
    uint32_t logical[SW*SH]={0};
    int xmap[80];
    assert(w<=80);
    for(int x=0;x<w;x++) xmap[x]=x*SW/w;
    int bytes=bpp/8,pitch=((w+9)*bytes+15)&~15;
    size_t size=(size_t)pitch*(h+10);
    uint8_t *pool=malloc(3*size),*ref=pool+2*size;
    assert(pool);
    memset(pool,0xa6,3*size);
    ScanHistory history={0};
    ScanSurface target={pool,(size_t)pitch,3,2,w,h,bpp,xmap};
    size_t changed=0;
    for(int t=0;t<320;t++) {
        int slot=t%21<8?0:t%2;
        target.pixels=pool+size*slot;
        GuiDamage boxes[2];
        int count=t%71==0?0:1+t%2;
        if(!count) for(int i=0;i<SW*SH;i++) logical[i]=rnd()&0xffffff;
        for(int j=0;j<count;j++) {
            int x=rnd()%SW,y=rnd()%SH;
            int dx=1+rnd()%(SW-x),dy=1+rnd()%(SH-y);
            if(t%4==1) dx=dy=1;
            boxes[j]=(GuiDamage){x,y,dx,dy};
            for(int a=y;a<y+dy;a++) for(int b=x;b<x+dx;b++) logical[a*SW+b]=rnd()&0xffffff;
        }
        changed+=scan_present(&history,target,logical,SW,SH,boxes,count);
        for(int y=0;y<h;y++) for(int x=0;x<w;x++)
            convert(ref+(2+y)*pitch+(x+3)*bytes,bpp,logical[(y*SH/h)*SW+x*SW/w]);
        assert(!memcmp(target.pixels,ref,size));
    }
    assert(changed<(size_t)w*h*320);
    free(pool);
}
static void bench(void)
{
    const int sw=960,sh=540,dw=2*sw,dh=2*sh;
    uint32_t *img=calloc((size_t)sw*sh,4);
    uint8_t *targets=calloc(2u*dw*dh,4);
    int map[1920];
    for(int i=0;i<dw;i++) map[i]=i/2;
    assert(img && targets);
    for(int i=0;i<sw*sh;i++) img[i]=rnd();
    ScanSurface out={targets,4u*dw,0,0,dw,dh,32,map};
    GuiDamage rect={147,100,480,270};
    ScanHistory state={0};
    for(int mode=0;mode<2;mode++) {
        size_t pixels=0;
        clock_t start=clock();
        for(int i=0;i<120;i++) {
            out.pixels=targets+(i&1)*4u*dw*dh;
            pixels+=scan_present(&state,out,img,sw,sh,&rect,mode);
        }
        printf("scanout 960x540 to 1920x1080, %s, 120 frames, %zu pixels, %.2f ms\n",
               mode?"480x270 damage":"full",pixels,1000.*(clock()-start)/CLOCKS_PER_SEC);
    }
    free(img);free(targets);
}
int main(int argc,char **argv)
{
    for(int b=16;b<=32;b+=8) {
        test(29,17,b);test(15,11,b);test(58,34,b);test(64,41,b);test(29,35,b);test(2,1,b);
    }
    puts("PASS: 5,760 scanouts, repeated and rotating buffers, scaled RGB565, BGR24, XRGB8888");
    if(argc>1 && !strcmp(argv[1],"--bench")) bench();
    return 0;
}
