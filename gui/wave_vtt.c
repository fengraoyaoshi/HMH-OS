/* A bounded WebVTT / SubRip reader. Times remain integer milliseconds. Cue markup
 * is reduced to plain text. A cue is never HTML or executable content. */
#include "wave_vtt.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>

void wave_vtt_free(WVtt *v)
{
    free(v->text);free(v->cues);
    *v=(WVtt){0};
}
static int space(int c) {return c==' ' || c=='\t';}
static const char *skip_space(const char *s)
{
    while(space(*s)) s++;
    return s;
}
static char *line(char **p)
{
    char *s=*p;
    if(!s || !*s) return NULL;
    char *e=s+strcspn(s,"\r\n");
    if(*e) {
        char cr=*e;
        *e++=0;
        if(cr=='\r' && *e=='\n') e++;
    }
    *p=e;
    return s;
}
static int number(const char **p,int low,int high)
{
    int n=0;
    const char *start=*p;
    while(isdigit((unsigned char)**p)) {
        if(*p-start>=high) return -1;
        n=10*n+*(*p)++-'0';
    }
    return *p-start>=low?n:-1;
}
static int stamp(const char **p,int srt)
{
    const char *s=*p,*first=s;
    int a=number(&s,srt?1:2,6);
    int n=(int)(s-first);
    if(a<0 || *s!=':') return -1;
    ++s;
    int b=number(&s,2,2);
    if(b<0 || b>=60) return -1;
    int h=0,m=a,sec=b;
    if(*s==':') {
        ++s;
        h=a;m=b;sec=number(&s,2,2);
        if(h>596 || sec<0 || sec>=60) return -1;
    } else if(srt || n!=2 || m>=60) return -1;
    if(*s!=(srt?',':'.')) return -1;
    ++s;
    int ms=number(&s,3,3);
    if(ms<0) return -1;
    long long total=((h*60LL+m)*60+sec)*1000+ms;
    *p=s;
    return total<=INT_MAX?(int)total:-1;
}
static int timing(const char *s,int *start,int *end,int srt)
{
    s=skip_space(s);
    *start=stamp(&s,srt);
    if(*start<0 || !space(*s)) return 0;
    s=skip_space(s);
    if(strncmp(s,"-->",3) || !space(s[3])) return 0;
    s=skip_space(s+3);
    *end=stamp(&s,srt);
    return *end>*start && (!*s || space(*s));
}
static void plain(char **out,const char *s,char *limit)
{
    char *d=*out;
    while(*s && d<limit) {
        if(*s=='<') {
            const char *end=strchr(s,'>');
            if(end) {s=end+1;continue;}
        }
        if(*s=='&') {
            static const char *const entity[]={"&amp;","&lt;","&gt;","&nbsp;","&lrm;","&rlm;"};
            static const char value[]={'&','<','>',' ',0,0};
            int found=0;
            for(int i=0;i<6;i++) {
                size_t n=strlen(entity[i]);
                if(!strncmp(s,entity[i],n)) {
                    if(value[i]) *d++=value[i];
                    s+=n;found=1;break;
                }
            }
            if(found) continue;
        }
        *d++=*s=='\t'?' ':*s;
        s++;
    }
    *out=d;
}
static int compare(const void *l,const void *r)
{
    const WCue *a=l,*b=r;
    if(a->start!=b->start) return a->start<b->start?-1:1;
    return a->text<b->text?-1:a->text>b->text?1:0;
}
static int parse_track(WVtt *v,const char *data,size_t len,int srt)
{
    wave_vtt_free(v);
    if(!data || len<6 || len>WV_MAX_BYTES || memchr(data,0,len)) return 0;
    v->text=malloc(len+1);
    if(!v->text) return 0;
    memcpy(v->text,data,len);
    v->text[len]=0;
    char *cursor=v->text;
    if(!strncmp(cursor,"\xef\xbb\xbf",3)) cursor+=3;
    char *s;
    if(!srt) {
        s=line(&cursor);
        if(!s || strncmp(s,"WEBVTT",6) || (s[6] && !space(s[6])) || strstr(s,"-->")) goto bad;
        while((s=line(&cursor)) && *skip_space(s)) {}
    }
    size_t capacity=0;
    while(v->count<WV_MAX_CUES && (s=line(&cursor))) {
        if(!*skip_space(s)) continue;
        if((!strncmp(s,"NOTE",4) && (!s[4] || space(s[4]))) ||
           !strcmp(s,"STYLE") || !strcmp(s,"REGION")) {
            while((s=line(&cursor)) && *skip_space(s)) {}
            continue;
        }
        if(!strstr(s,"-->")) {
            s=line(&cursor);
            if(!s || !*skip_space(s)) continue;
        }
        int start=0,end=0;
        if(!timing(s,&start,&end,srt)) {
            while((s=line(&cursor)) && *skip_space(s)) {}
            continue;
        }
        char *text=cursor,*dst=text;
        size_t remain=(size_t)(v->text+len-text);
        char *limit=text+(remain<WV_MAX_LINE-1?remain:WV_MAX_LINE-1);
        while((s=line(&cursor)) && *skip_space(s)) {
            if(dst>text && dst<limit) *dst++='\n';
            plain(&dst,s,limit);
        }
        if(dst==text) continue;
        *dst=0;
        if((size_t)v->count>=capacity) {
            size_t next=capacity?capacity*2:32;
            WCue *buf=realloc(v->cues,next*sizeof *buf);
            if(!buf) goto bad;
            v->cues=buf;capacity=next;
        }
        v->cues[v->count++]=(WCue){start,end,0,text};
    }
    if(v->count<1) goto bad;
    qsort(v->cues,v->count,sizeof *v->cues,compare);
    int latest=0;
    for(int i=0;i<v->count;i++) {
        if(v->cues[i].end>latest) latest=v->cues[i].end;
        v->cues[i].latest=latest;
    }
    return 1;
bad:
    wave_vtt_free(v);
    return 0;
}
int wave_vtt_load(WVtt *v,const char *data,size_t len)
{
    return parse_track(v,data,len,0);
}
int wave_srt_load(WVtt *v,const char *data,size_t len)
{
    return parse_track(v,data,len,1);
}
int wave_vtt_at(const WVtt *v,int ms,const char **lines,int limit)
{
    int left=0,right=v->count;
    while(left<right) {
        int mid=left+(right-left)/2;
        if(v->cues[mid].start<=ms) left=mid+1;
        else right=mid;
    }
    int n=0;
    for(int i=left-1;i>=0 && v->cues[i].latest>ms && n<limit;i--)
        if(v->cues[i].end>ms) lines[n++]=v->cues[i].text;
    return n;
}
