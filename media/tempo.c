/* Waveform-similarity overlap-add. All offsets are stereo sample frames.
 * Rate changes move the nominal input hop. The +/-5 ms alignment search
 * affects only this window, avoiding accumulated time drift. The 1x route
 * never touches this code. */
#include "tempo.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

int64_t tempo_corr_c(const int16_t *a,const int16_t *b,size_t n)
{
    int64_t dot=0;
    for(size_t i=0;i<n;i++) dot+=(a[i]>>1)*(b[i]>>1);
    return dot;
}
#ifdef HMH_ASM
extern int64_t hmh_corr8(const int16_t *,const int16_t *,size_t);
#endif
int64_t tempo_corr(const int16_t *a,const int16_t *b,size_t n)
{
#ifdef HMH_ASM
    size_t k=n&~(size_t)7;
    if(k) return hmh_corr8(a,b,k)+tempo_corr_c(a+k,b+k,n-k);
#endif
    return tempo_corr_c(a,b,n);
}

static double similarity(const Tempo *t,int offset,int expected,double energy)
{
    const int16_t *b=t->pending+offset*2;
    int64_t cross=tempo_corr(t->history,b,2*TEMPO_FADE);
    double magnitude=tempo_corr(b,b,2*TEMPO_FADE);
    double similarity=cross/sqrt(energy*magnitude+1.0);
    /* Prefer timing accuracy if several alignments sound equally close. */
    return similarity-0.018*abs(offset-expected)/TEMPO_SEARCH;
}
static int align_window(const Tempo *t,int nominal,int limit)
{
    int center=nominal>limit?limit:nominal;
    if(!t->emitted || center<0) return 0;
    int first=center>TEMPO_SEARCH?center-TEMPO_SEARCH:0;
    int last=center+TEMPO_SEARCH<limit?center+TEMPO_SEARCH:limit;
    double e=tempo_corr(t->history,t->history,2*TEMPO_FADE);
    if(e<16000.) return center;
    int best=center;
    double score=similarity(t,best,center,e);
    if(score>.99999) return best;
    for(int k=first;k<=last;k+=4) {
        double now=similarity(t,k,center,e);
        if(now>score) {best=k;score=now;}
    }
    int coarse=best;
    for(int k=coarse-3;k<=coarse+3;k++) {
        if(k<first || k>last || k==coarse) continue;
        double now=similarity(t,k,center,e);
        if(now>score) {best=k;score=now;}
    }
    return best;
}
static int emit(Tempo *t,int count,int nominal,TempoWriter send,void *ctx)
{
    int window=count+TEMPO_FADE;
    int need=t->used>=nominal+window?window:(count>TEMPO_FADE?count:TEMPO_FADE);
    int start=t->used>=need?align_window(t,nominal,t->used-need):0;
    int remaining=t->used-start;
    const int16_t *src=t->pending+2*start;
    for(int i=0;i<count;i++) {
        int pos=i<remaining?i:remaining-1;
        for(int ch=0;ch<2;ch++) {
            int y=src[2*pos+ch];
            if(t->emitted && i<TEMPO_FADE) {
                int old=t->history[2*i+ch];
                y=(old*(TEMPO_FADE-i)+y*i)/TEMPO_FADE;
            }
            t->output[2*i+ch]=(int16_t)y;
        }
    }
    if(!send(ctx,t->output,count,t->emitted*t->speed/100,t->speed)) return 0;
    if(remaining>=window)
        memcpy(t->history,src+2*count,sizeof t->history);
    else {
        /* Only a short final window may lack lookahead. Keep the remaining
         * samples in channel order, without reading past the last frame. */
        int available=remaining-count;
        if(available<0) available=0;
        if(available) memcpy(t->history,src+2*count,(size_t)available*4);
        for(int i=available;i<TEMPO_FADE;i++)
            memcpy(t->history+2*i,src+2*(remaining-1),4);
    }
    t->emitted+=count;
    return 1;
}
int tempo_push(Tempo *t,const int16_t *input,int count,int speed,int finish,TempoWriter send,void *ctx)
{
    if(!t || !send || count<0 || (count && !input) || speed<50 || speed>200 ||
       speed%25 || (t->speed && t->speed!=speed)) return 0;
    t->speed=speed;
    for(;;) {
        int64_t pos=t->emitted*speed/100;
        int discard=(int)(pos-t->start)-TEMPO_HOP-TEMPO_SEARCH;
        if(discard>0) {
            if(discard>t->used) return 0;
            t->used-=discard;
            t->start+=discard;
            memmove(t->pending,t->pending+discard*2,(size_t)t->used*4);
        }
        if(count && t->used<TEMPO_CAPACITY) {
            int n=TEMPO_CAPACITY-t->used;
            if(n>count) n=count;
            if(n<=0) return 0;
            memcpy(t->pending+t->used*2,input,(size_t)n*4);
            input+=2*n;
            t->used+=n;count-=n;
        }
        int offset=(int)(pos-t->start);
        if(offset<0) return 0;
        int take=TEMPO_HOP;
        if(t->used-offset<TEMPO_HOP+TEMPO_FADE+TEMPO_SEARCH) {
            if(count) return 0;
            if(!finish) return 1;
            int64_t left=((t->start+t->used)*100+speed/2)/speed-t->emitted;
            if(left<=0) return 1;
            if(left<take) take=(int)left;
        }
        if(t->used<1 || !emit(t,take,offset,send,ctx)) return 0;
    }
}
