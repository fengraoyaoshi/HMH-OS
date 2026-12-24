#define _GNU_SOURCE
#include "gain.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec+ts.tv_nsec*1.e-9;
}
static int16_t a[65536],b[65536],orig[65536];
int main(int argc,char **argv)
{
    for(int i=0;i<65536;i++) orig[i]=(int16_t)(i-32768);
    for(unsigned v=0;v<=100;v++) {
        memcpy(a,orig,sizeof a);memcpy(b,orig,sizeof b);
        int expected=pcm_reference(a,65536,v);
        int peak=pcm_gain(b,65536,v);
        assert(expected==(int)(32768*v/100) && peak==expected);
        assert(!memcmp(a,b,sizeof a));
    }
    long page=sysconf(_SC_PAGESIZE);
    char *mem=mmap(NULL,page*2,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(mem!=MAP_FAILED && mprotect(mem+page,page,PROT_NONE)==0);
    for(size_t n=0;n<200;n++) {
        int16_t *p=(int16_t *)(mem+page)-n;
        p[-1]=151;
        for(unsigned v=0;v<109;v++) {
            for(size_t i=0;i<n;i++) p[i]=a[i]=(int16_t)(i*18783+v*135);
            assert(pcm_reference(a,n,v)==pcm_gain(p,n,v));
            assert(p[-1]==151 && !memcmp(a,p,n*2));
        }
    }
    munmap(mem,page*2);
    puts("PASS: all 65536 PCM16 values at 101 volume settings and guarded tails");
    if(argc>1 && !strcmp(argv[1],"--bench")) {
        double t[2]={0};
        for(int i=0;i<1400;i++) {
            int fast=(i%4==1 || i%4==2);
            memcpy(a,orig,sizeof a);
            double s=now();
            int peak=(fast?pcm_gain:pcm_reference)(a,65536,(i%91)+10);
            t[fast]+=now()-s;
            assert(peak>0);
        }
        printf("PCM gain/peak 65536 samples: C %.2f us, selected %.2f us, ratio %.2fx\n",
               t[0]*1e6/700,t[1]*1e6/700,t[0]/t[1]);
    }
    return 0;
}
