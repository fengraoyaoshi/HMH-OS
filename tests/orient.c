#include "orient.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static uint8_t input[1366*768],output[1366*768],ref[1366*768];

int main(int argc,char **argv)
{
    for(unsigned i=0;i<sizeof input;i++) input[i]=(uint8_t)(i*177+i/7);
    for(int m=0;m<8;m++) {
        int t=m&1,dx=m&2?-65536:65536,dy=m&4?-65536:65536;
        int32_t matrix[9]={t?0:dx,t?dy:0,0,t?dx:0,t?0:dy,0,0,0,1<<30};
        assert(wave_orientation(matrix)==m);
        for(int b=1;b<=4;b+=3) for(int h=1;h<=36;h++) for(int w=1;w<=37;w++)
        for(int neg=0;neg<=1;neg++) {
            int ds=(t?h:w)*b+5,ss=w*b+3;
            const uint8_t *s=input+15;
            if(neg) {s+=(h-1)*ss;ss=-ss;}
            size_t n=(t?w:h)*ds+40;
            memset(output,0xf1,n);memset(ref,0xf1,n);
            for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
                int i=t?y:x,j=t?x:y;
                if(m&2) i=(t?h:w)-1-i;
                if(m&4) j=(t?w:h)-1-j;
                memcpy(ref+13+ds*j+i*b,s+y*ss+x*b,b);
            }
            wave_orient_plane(output+13,ds,s,ss,w,h,b,m);
            assert(!memcmp(ref,output,n));
        }
    }
    assert(!wave_orientation((int32_t[9]){INT_MIN,INT_MIN,0,INT_MAX,INT_MAX,0,0,0,1<<30}));
    puts("PASS: 8 display transforms, odd dimensions, negative stride, BGRA and planar tails");
    if(argc>1 && !strcmp(argv[1],"--bench")) {
        clock_t start=clock();
        for(int i=0;i<200;i++) wave_orient_plane(output,768,input,1366,1366,768,1,3);
        printf("200 quarter turns at 1366x768: %.1f ms (%u)\n",
               1000.*(clock()-start)/CLOCKS_PER_SEC,output[7]);
    }
    return 0;
}
