#include "gain.h"
#include <stdlib.h>

int pcm_reference(int16_t *p,size_t n,unsigned volume)
{
    int peak=0;
    if(volume>100) volume=100;
    for(size_t i=0;i<n;i++) {
        int x=p[i]*(int)volume/100;
        p[i]=(int16_t)x;
        if(abs(x)>peak) peak=abs(x);
    }
    return peak;
}
int pcm_gain(int16_t *p,size_t n,unsigned volume)
{
    int peak=0;
    if(volume>100) volume=100;
#if defined(HMH_ASM) && defined(__x86_64__) && defined(__ELF__)
    extern int hmh_gain8(int16_t *,size_t,unsigned,unsigned);
    if(n>=8) {
        size_t len=n&~(size_t)7;
        unsigned q=(volume<<16)/100;
        peak=hmh_gain8(p,len,volume,q>65535?65535:q);
        p+=len;
        n-=len;
    }
#endif
    if(n) {
        int tail=pcm_reference(p,n,volume);
        if(tail>peak) peak=tail;
    }
    return peak;
}
