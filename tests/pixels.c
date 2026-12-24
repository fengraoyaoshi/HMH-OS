#define _GNU_SOURCE
#include "pixels.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>

static uint32_t rnd=0x8301c404;
static unsigned next(void) {
    rnd ^= rnd << 13;
    rnd ^= rnd >> 17;
    rnd ^= rnd << 5;
    return rnd;
}

static void fill(uint32_t *p, int n) {
    while(n-->0) *p++=next();
}

static double seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec*1.e-9;
}

/* End each array exactly at an unreadable page, including odd widths. */
static char *guard(long page) {
    char *p=mmap(NULL,2*page,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(p!=MAP_FAILED && mprotect(p+page,page,PROT_NONE)==0);
    return p+page;
}
static void check_edges(void) {
    long page=sysconf(_SC_PAGESIZE);
    char *dst=guard(page), *back=guard(page), *front=guard(page);
    uint32_t ref[512];
    uint16_t ref16[512];
    uint8_t ref24[1536];
    for (int n=0;n<=511;n++) {
        uint32_t *d=(uint32_t*)dst-n, *p=(uint32_t*)back-n, *q=(uint32_t*)front-n;
        unsigned col=next();
        fill(p,n);fill(q,n);
        memset(d-1,0x5a,(n+1)*4);
        int steps[]={0,1,-1,4096,-4096,1983,-5001,PIX_ONE,-PIX_ONE,INT32_MAX,INT32_MIN};
        for(size_t i=0;i<sizeof steps/sizeof *steps;i++) {
            int start=steps[i]<0?PIX_ONE+128:-2048;
            ref_ramp(ref,n,0x98ff8214,0xaa019bed,start,steps[i]);
            pix_ramp(d,n,0x98ff8214,0xaa019bed,start,steps[i]);
            assert(!memcmp(d,ref,n*4) && d[-1]==0x5a5a5a5a);
        }
        for (unsigned a=0;a<=255;a++) {
            memcpy(d,p,n*4);
            memcpy(ref,p,n*4);
            ref_tint(ref,n,col,a); pix_tint(d,n,col,a);
            assert(!memcmp(d,ref,n*4) && d[-1]==0x5a5a5a5a);
            ref_mix(ref,p,q,n,a); pix_mix(d,p,q,n,a);
            assert(!memcmp(d,ref,n*4) && d[-1]==0x5a5a5a5a);
            if((a%31)==0) {
                memcpy(d,p,n*4);
                pix_mix(d,d,q,n,a);
                assert(!memcmp(d,ref,n*4));
                memcpy(d,q,n*4);
                pix_mix(d,p,d,n,a);
                assert(!memcmp(d,ref,n*4));
            }
        }
        for(unsigned t=0;t<=256;t+=(n<20?1:13)) {
            for(int photo=0;photo<2;photo++) {
                fill(d,n);
                memcpy(ref,d,n*4);
                ref_present(ref,p,q,n,t,photo);
                pix_present(d,p,q,n,t,photo);
                assert(!memcmp(ref,d,n*4) && d[-1]==0x5a5a5a5a);
            }
        }
        uint8_t *triples=(uint8_t *)dst-3*n;
        triples[-1]=81;
        ref_bgr24(ref24,p,n);
        pix_bgr24(triples,p,n);
        assert(triples[-1]==81 && !memcmp(triples,ref24,n*3));
        const uint8_t *alpha=(uint8_t *)front-n;
        memcpy(d,p,n*4);memcpy(ref,p,n*4);
        d[-1]=0x22334455;
        ref_glyph(ref,alpha,n,col);pix_glyph(d,alpha,n,col);
        assert(!memcmp(ref,d,n*4) && d[-1]==0x22334455);
        uint16_t *z=(uint16_t*)dst-n;
        z[-1]=0x7474;
        ref_rgb565(ref16,p,n);pix_rgb565(z,p,n);
        assert(!memcmp(ref16,z,n*2) && z[-1]==0x7474);
        p=(uint32_t*)back-n/2-1;q=(uint32_t*)front-n/2-1;
        for(int odd=0;odd<2;odd++){
            d[-1]=0x41414141;
            ref_expand(ref,p,odd?q:NULL,n);pix_expand(d,p,odd?q:NULL,n);
            assert(!memcmp(d,ref,n*4) && d[-1]==0x41414141);
        }
    }
    munmap(dst-page,2*page);munmap(front-page,2*page);munmap(back-page,2*page);
    puts("PASS: widths 0..511, all 256 alpha values, guards, aliases, row parity, 24-bit BGR, gradients and glyphs");
}
static void sampler(void) {
    long page=sysconf(_SC_PAGESIZE);
    char *dst=guard(page), *src=guard(page), *taps=guard(page);
    uint32_t ref[512];
    for(int n=0;n<=511;n++) {
        int sw=2+next()%510;
        PixTap *map=(PixTap*)taps-n;
        uint32_t *p=(uint32_t*)src-sw,*d=(uint32_t*)dst-n;
        fill(p,sw);
        for(int i=0;i<n;i++)
            map[i]=(PixTap){i%3==0?(unsigned)sw-2:next()%(sw-1),i%5==0?256:next()%257};
        d[-1]=0xac210df6;
        ref_resample(ref,p,map,n);pix_resample(d,p,map,n);
        assert(!memcmp(ref,d,n*4) && d[-1]==0xac210df6);
    }
    munmap(dst-page,2*page);munmap(src-page,2*page);munmap(taps-page,2*page);
    puts("PASS: horizontal BGRA filtering including the final source pixel");
}
static void exhaustive(void) {
    uint32_t p[256],q[256],d[256];
    for(unsigned x=0;x<256;x++) {
        for(unsigned i=0;i<256;i++) {
            p[i]=(x<<16)|(i<<8)|x;
            q[i]=(i<<16)|(x<<8)|i;
        }
        for(unsigned a=0;a<256;a++) {
            pix_mix(d,p,q,256,a);
            for(unsigned i=0;i<256;i++) {
                uint32_t b=(x*(255-a)+i*a)/255, g=(i*(255-a)+x*a)/255;
                assert(d[i]==((b<<16)|(g<<8)|b));
            }
        }
    }
    puts("PASS: all 16,777,216 single-channel alpha combinations");
}

static void matrices(void)
{
    uint8_t y[514],u[257],v[257];
    uint32_t a[516],b[516];
    for(int hd=0;hd<2;hd++) {
        for(int i=0;i<514;i++) y[i]=(uint8_t)i;
        for(int cb=0;cb<256;cb++) {
            memset(u,cb,sizeof u);
            for(int cr=0;cr<256;cr++) {
                memset(v,cr,sizeof v);
                ref_yuv420(a,y,u,v,0,256,hd);
                pix_yuv420(b,y,u,v,0,256,hd);
                assert(!memcmp(a,b,256*sizeof *a));
            }
        }
        for(int i=0;i<257;i++) {u[i]=(uint8_t)(7*i);v[i]=(uint8_t)(3*i+11);}
        for(int x=0;x<3;x++) for(int n=0;n<=512;n++) {
            memset(a,17,sizeof a);memset(b,17,sizeof b);
            ref_yuv420(a+1,y,u,v,x,n,hd);
            pix_yuv420(b+1,y,u,v,x,n,hd);
            assert(!memcmp(a,b,sizeof a));
        }
        memset(u,128,sizeof u);memset(v,128,sizeof v);
        pix_yuv420(b,y,u,v,0,256,hd);
        assert(b[16]==0 && b[235]==0xffffff && b[255]==0xffffff);
    }
    puts("PASS: 33,554,432 YCbCr inputs, both 601/709 matrices, odd clips and guarded tails");
}
static int compare(const void *a,const void *b) {
    double x=*(const double*)a, y=*(const double*)b;
    return (x>y)-(x<y);
}
static void benchmark(void) {
    const int w=1280,h=800,repeat=8,runs=7;
    uint32_t *p=malloc(w*h*4),*q=malloc(w*h*4),*d=malloc(w*h*4);
    uint16_t *rgb=malloc(w*h*2);
    assert(p&&q&&d&&rgb);
    fill(p,w*h);fill(q,w*h);fill(d,w*h);
    PixTap map[w];
    for(int i=0;i<w;i++) map[i]=(PixTap){i*3/4,(i*192)%256};
    const char *name[]={"tint","mix","rgb565","expand","sample","video","photo","bgr24","coverage","yuv420","gradient"};
    for(int op=0;op<11;op++) {
        double val[2][runs];
        for(int r=0;r<runs;r++)for(int k=0;k<2;k++){
            int fast=(k+r)%2;
            double start=seconds();
            for(int j=0;j<repeat;j++)for(int y=0;y<h;y++){
                int i=y*w;
                switch(op){
                case 0: (fast?pix_tint:ref_tint)(d+i,w,0xe3a802,116);break;
                case 1: (fast?pix_mix:ref_mix)(d+i,p+i,q+i,w,163);break;
                case 2: (fast?pix_rgb565:ref_rgb565)(rgb+i,p+i,w);break;
                case 3: (fast?pix_expand:ref_expand)(d+i,p+i,(y&1)?q+i:NULL,w);break;
                case 4: (fast?pix_resample:ref_resample)(d+i,p+i,map,w);break;
                case 7: (fast?pix_bgr24:ref_bgr24)((uint8_t *)d+i*3,p+i,w);break;
                case 8: (fast?pix_glyph:ref_glyph)(d+i,(const uint8_t *)p+i,w,0x5fee31);break;
                case 10: (fast?pix_ramp:ref_ramp)(d+i,w,0xfbe1ba,0x04124d,y*330,783);break;
                case 9: (fast?pix_yuv420:ref_yuv420)(d+i,(uint8_t *)p+i,(uint8_t *)q+i,(uint8_t *)q+i+w/2,0,w,1);break;
                case 5: case 6: (fast?pix_present:ref_present)(d+i,p+i,q+i,w,137,op==6);break;
                }
            }
            val[fast][r]=(seconds()-start)*1000/repeat;
        }
        for(int k=0;k<2;k++)qsort(val[k],runs,sizeof(double),compare);
        printf("%s 1280x800 ms/pass: C %.3f selected %.3f ratio %.2fx\n",name[op],
            val[0][runs/2],val[1][runs/2],val[0][runs/2]/val[1][runs/2]);
    }
    free(p);free(q);free(d);free(rgb);
}

int main(int argc,char **argv) {
    check_edges();sampler();exhaustive();matrices();
    if(argc>1 && !strcmp(argv[1],"--bench"))benchmark();
    return 0;
}
