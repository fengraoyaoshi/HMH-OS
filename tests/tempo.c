/* Numerical regression tests. The output goes to a checksum only. */
#include "tempo.h"
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
#include <string.h>

typedef struct {int64_t count;uint32_t check;} Result;
static int consume(void *ctx,const int16_t *data,int count,int64_t pos,int speed)
{
    Result *out=ctx;
    assert(count>0 && count<=TEMPO_HOP);
    assert(pos==out->count*speed/100);
    for(int i=0;i<count;i++) {
        assert(!data[2*i+1]); /* No cross-channel leakage. */
        out->check=out->check*10009u+(uint16_t)data[2*i];
    }
    out->count+=count;
    return 1;
}
static uint32_t blocks(const int16_t *data,int count,int speed,int step)
{
    Result out={0};
    Tempo t={0};
    for(int i=0;i<count;i+=step) {
        int n=count-i<step?count-i:step;
        assert(tempo_push(&t,data+i*2,n,speed,0,consume,&out));
    }
    assert(tempo_push(&t,NULL,0,speed,1,consume,&out));
    assert(out.count==((int64_t)count*100+speed/2)/speed);
    assert(tempo_push(&t,NULL,0,speed,1,consume,&out));
    assert(out.count==((int64_t)count*100+speed/2)/speed);
    return out.check;
}
int main(void)
{
    int16_t a[2048],b[2048];
    for(int i=0;i<2048;i++) {a[i]=(int16_t)(i*20371);b[i]=(int16_t)(119-i*479);}
    for(size_t n=0;n<2048;n++) {
        size_t end=2048-n;
        assert(tempo_corr(a+end,b,n)==tempo_corr_c(a+end,b,n));
        assert(tempo_corr(a,b+end,n)==tempo_corr_c(a,b+end,n));
    }
    for(int i=0;i<2048;i++) a[i]=INT16_MIN;
    assert(tempo_corr(a,a,2048)==((int64_t)2048<<28));
    for(int i=0;i<2048;i++) b[i]=INT16_MAX;
    assert(tempo_corr(a,b,2048)==tempo_corr_c(a,b,2048));
    int16_t data[19000*2]={0};
    for(int i=0;i<19000;i++) data[i*2]=(int16_t)(i*9829+1337);
    int lengths[]={1,10,238,547,720,1103,1439,1440,1441,4096,18997};
    uint32_t mark=0;
    for(int speed=50;speed<=200;speed+=25) {
        for(unsigned k=0;k<sizeof lengths/sizeof *lengths;k++) {
            int count=lengths[k];
            uint32_t ref=blocks(data,count,speed,count);
            assert(ref==blocks(data,count,speed,257));
            assert(ref==blocks(data,count,speed,1024));
            mark=mark*37+ref;
        }
    }
    Tempo invalid={0};
    assert(!tempo_push(&invalid,NULL,1,125,1,consume,NULL));
    assert(!tempo_push(&invalid,data,1,0,1,consume,NULL));
    assert(!tempo_push(&invalid,data,1,199,1,consume,NULL));
    printf("PASS: signed SSE2/C correlation, 7 speeds, block boundaries, lengths, isolated channels (%08x)\n",mark);
}
