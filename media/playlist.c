/* Wave's unencrypted HLS loader. Select one variant and its default audio.
 * Resolve a master variant, then feed TS or fMP4 bytes through the same
 * bounded HTTP reader as progressive video. Keep no decoded segment files. */
#define _GNU_SOURCE
#include "playlist.h"
#include "stream.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <libavutil/error.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <limits.h>
#include <math.h>
#include <unistd.h>

#define LIST_LIMIT (256*1024)
#define MAX_PARTS 4096
typedef struct {
    char *url;
    int64_t offset,length;
    int start;
} Part;
struct Playlist {
    WaveShared *m;
    PartIO io;
    Part *part,init;
    int used,capacity,index,init_sent,reading;
    size_t url_bytes;
    int64_t sequence,next;
    int ended,duration,reload,auxiliary;
    char base[WAVE_URL],audio[WAVE_URL];
};
static void clear_parts(Playlist *l)
{
    for(int i=0;i<l->used;i++) free(l->part[i].url);
    l->used=0;l->url_bytes=0;
    free(l->init.url);
    l->init=(Part){0};
}
void playlist_close(Playlist *l)
{
    if(l) {
        clear_parts(l);
        free(l->part);
        free(l);
    }
}
static int absolute(Playlist *l,char out[WAVE_URL],const char *ref)
{
    if(!ref || !*ref || !wave_resolve(out,l->base,ref) || wave_origin(out)<W_HTTP) return 0;
    return wave_origin(l->base)!=W_HTTPS || wave_origin(out)==W_HTTPS;
}
static int attribute(const char *s,const char *key,char *out,size_t cap)
{
    size_t k=strlen(key);
    while(*s) {
        s+=strspn(s,", \t");
        const char *start=s;
        s+=strcspn(s,"=,");
        if(*s!='=') return 0;
        int match=(size_t)(s-start)==k && !strncasecmp(start,key,k);
        ++s;
        int quote=*s=='"';
        if(quote) ++s;
        const char *v=s;
        s+=strcspn(s,quote?"\"":",");
        if(quote && *s!='"') return 0;
        if(match) {
            size_t n=s-v;
            if(!n || n>=cap) return 0;
            memcpy(out,v,n);out[n]=0;
            return 1;
        }
        if(quote) ++s;
    }
    return 0;
}
static int range_of(const char *s,int64_t *offset,int64_t *length)
{
    char *p;
    long long size=strtoll(s,&p,10);
    if(p==s || size<1 || size>(1LL<<32)) return 0;
    if(*p=='@') {
        const char *v=p+1;
        long long pos=strtoll(v,&p,10);
        if(p==v || pos<0 || pos>INT64_MAX/4) return 0;
        *offset=pos;
    }
    if(*p || *offset>INT64_MAX/3) return 0;
    *length=size;
    return 1;
}
static int save_part(Playlist *l,const char *url,int duration,int64_t offset,int64_t length)
{
    l->url_bytes+=strlen(url)+1;
    if(l->used==MAX_PARTS || l->url_bytes>2u*1024*1024 || l->duration>INT_MAX/2-duration)
        return fail(l->m,"Playlist too long for Wave");
    if(l->used==l->capacity) {
        int cap=l->capacity?l->capacity*2:16;
        Part *p=realloc(l->part,(size_t)cap*sizeof *p);
        if(!p) return 0;
        l->part=p;l->capacity=cap;
    }
    Part p={.url=strdup(url),.offset=offset,.length=length,.start=l->duration};
    if(!p.url) return 0;
    l->part[l->used++]=p;
    l->duration+=duration;
    return 1;
}
/* Prefer the highest resolution fitting the display. Fall back to the
 * smallest larger variant on high-DPI-only playlists. */
static int64_t variant_rank(Playlist *l,int w,int h,int64_t bps)
{
    if(!w || !h) return 2000000000LL+bps;
    if(w*h>stream_pixel_limit()) return 20000000LL-(int64_t)w*h;
    if(w<=l->m->maxw && h<=l->m->maxh) return 4000000000LL+(int64_t)w*h*1000+bps/10000;
    return 1000000000LL-(int64_t)w*h;
}
#include "dash.inc"
static int64_t score(Playlist *l,const char *attributes)
{
    char res[40],bitrate[32];
    long long bps=0;
    if(attribute(attributes,"BANDWIDTH",bitrate,sizeof bitrate)) {
        bps=strtoll(bitrate,NULL,10);
        if(bps<0 || bps>1000000000) return -1;
    }
    if(!attribute(attributes,"RESOLUTION",res,sizeof res)) return 2000000000LL+bps;
    int w,h;
    if(sscanf(res,"%dx%d",&w,&h)!=2 || w<1 || h<1 || w>4096 || h>2304) return -1;
    return variant_rank(l,w,h,bps);
}
/* EXT-X-MEDIA can follow the selected variant. Retain references into the
 * manifest only until parsing ends, then keep one resolved URI. A rendition
 * without a URI explicitly refers to the multiplexed audio in the variant. */
static int rendition(Playlist *l,const char *group,const char *const *rows,int count)
{
    int best=-1;
    char chosen[WAVE_URL]={0};
    for(int i=0;i<count;i++) {
        char id[128],type[24],ref[WAVE_URL],value[32];
        const char *row=rows[i];
        if(!attribute(row,"TYPE",type,sizeof type) || strcmp(type,"AUDIO") ||
           !attribute(row,"GROUP-ID",id,sizeof id) || strcmp(group,id)) continue;
        int rank=0;
        if(attribute(row,"AUTOSELECT",value,sizeof value) && !strcmp(value,"YES")) rank=1;
        if(attribute(row,"DEFAULT",value,sizeof value) && !strcmp(value,"YES")) rank=2;
        if(rank<=best) continue;
        if(attribute(row,"URI",ref,sizeof ref)) {
            if(!absolute(l,chosen,ref)) return fail(l->m,"Blocked HLS audio address");
        } else {
            if(strstr(row,"URI=")) return fail(l->m,"Invalid HLS audio address");
            *chosen=0;
        }
        best=rank;
    }
    if(best<0) return fail(l->m,"HLS audio group not found");
    strcpy(l->audio,chosen);
    return 1;
}
const char *playlist_audio(const Playlist *l)
{
    return l && *l->audio?l->audio:NULL;
}
static int parse(Playlist *l,char *text,char variant[WAVE_URL])
{
    char *s=text,*line;
    char group[128]={0},selected[128]={0};
    const char *rows[64];
    int nrows=0;
    int have_header=0,pending=0,ms=0,master=0;
    int64_t offset=0,length=0,previous=0,best=-1,value=0;
    l->ended=0;l->sequence=0;l->reload=2000;l->duration=0;
    *variant=0;
    if(!strncmp(s,"\xef\xbb\xbf",3)) s+=3;
    while((line=strsep(&s,"\r\n"))) {
        line+=strspn(line," \t");
        size_t n=strlen(line);
        while(n && isspace((unsigned char)line[n-1])) line[--n]=0;
        if(!*line) continue;
        if(!have_header) {
            if(strcmp(line,"#EXTM3U")) return fail(l->m,"Invalid HLS header");
            have_header=1;
            continue;
        }
        char *colon=strchr(line,':');
        const char *v=colon?colon+1:"";
        if(*line=='#') {
            if(colon) *colon=0;
            if(!strcmp(line,"#EXT-X-STREAM-INF")) {
                master=1;pending=1;value=score(l,v);
                if(!attribute(v,"AUDIO",group,sizeof group)) group[0]=0;
            } else if(!strcmp(line,"#EXT-X-MEDIA")) {
                if(nrows<64) rows[nrows++]=v;
            } else if(!strcmp(line,"#EXT-X-MEDIA-SEQUENCE")) {
                l->sequence=strtoll(v,NULL,10);
                if(l->sequence<0 || l->sequence>INT64_MAX/2) return 0;
            } else if(!strcmp(line,"#EXT-X-TARGETDURATION")) {
                long t=strtol(v,NULL,10);
                if(t>0 && t<=60) l->reload=(int)t*500;
            } else if(!strcmp(line,"#EXT-X-KEY") || !strcmp(line,"#EXT-X-SESSION-KEY")) {
                char method[16];
                if(!attribute(v,"METHOD",method,sizeof method) || strcmp(method,"NONE"))
                    return fail(l->m,"Protected playlists need a compatible player");
            } else if(!strcmp(line,"#EXTINF")) {
                double sec=strtod(v,NULL);
                if(!isfinite(sec) || sec<=0 || sec>86400) return fail(l->m,"Invalid segment duration");
                ms=(int)(sec*1000+.5);
            } else if(!strcmp(line,"#EXT-X-BYTERANGE")) {
                offset=previous;
                if(!range_of(v,&offset,&length)) return fail(l->m,"Invalid segment range");
            } else if(!strcmp(line,"#EXT-X-MAP")) {
                char ref[WAVE_URL],url[WAVE_URL],range[80];
                if(!attribute(v,"URI",ref,sizeof ref) || !absolute(l,url,ref))
                    return fail(l->m,"Invalid HLS initialization resource");
                if(l->init.url && strcmp(l->init.url,url)) return fail(l->m,"Multiple HLS initialization maps");
                if(!l->init.url && !(l->init.url=strdup(url))) return 0;
                if(attribute(v,"BYTERANGE",range,sizeof range) &&
                   !range_of(range,&l->init.offset,&l->init.length)) return 0;
            } else if(!strcmp(line,"#EXT-X-ENDLIST")) l->ended=1;
            continue;
        }
        char url[WAVE_URL];
        if(!absolute(l,url,line)) return fail(l->m,"Blocked HLS resource address");
        if(pending) {
            if(value>best) {strcpy(variant,url);strcpy(selected,group);best=value;}
            pending=0;
            continue;
        }
        if(!ms || master) return fail(l->m,"Missing HLS segment timing");
        if(!save_part(l,url,ms,offset,length)) return 0;
        previous=offset+length;
        offset=length=ms=0;
    }
    if(master && !*variant) return fail(l->m,"No supported HLS variant");
    if(master && *selected && !rendition(l,selected,rows,nrows)) return 0;
    if(!master && !l->used) return fail(l->m,"Empty media playlist");
    return 1;
}
static int manifest(Playlist *l,int live)
{
    char *buf=malloc(LIST_LIMIT+1);
    if(!buf) return 0;
    int result=0;
    for(int level=0;level<4;level++) {
        clear_parts(l);
        int used=0;
        while(used<LIST_LIMIT) {
            int n=l->io.read(l->io.opaque,(uint8_t *)buf+used,LIST_LIMIT-used);
            if(n==AVERROR_EOF) break;
            if(n<=0) goto out;
            used+=n;
        }
        if(used>=LIST_LIMIT || memchr(buf,0,used)) break;
        buf[used]=0;
        strcpy(l->base,l->io.current(l->io.opaque));
        const char *start=buf;
        if(!strncmp(start,"\xef\xbb\xbf",3)) start+=3;
        if(!live && *space_skip(start)=='<') {
            result=dash_manifest(l,start);
            break;
        }
        char variant[WAVE_URL];
        if(!parse(l,buf,variant)) break;
        if(!*variant) {
            if(live) {
                int64_t offset=l->next-l->sequence;
                l->index=offset<=0?0:offset>=l->used?l->used:(int)offset;
            } else l->index=!l->ended && l->used>3?l->used-3:0;
            result=1;break;
        }
        if(!l->io.fetch(l->io.opaque,variant,0,0)) break;
    }
out:
    free(buf);
    return result;
}
Playlist *playlist_open(WaveShared *m,PartIO io,int auxiliary)
{
    Playlist *l=calloc(1,sizeof *l);
    if(!l) return NULL;
    l->m=m;l->io=io;l->auxiliary=auxiliary;
    if(!manifest(l,0)) {
        fail(m,"Cannot read media playlist");
        playlist_close(l);
        return NULL;
    }
    return l;
}
int playlist_duration(Playlist *l)
{
    return l && l->ended?l->duration:0;
}
int playlist_seek(Playlist *l,int ms)
{
    if(!l || !l->ended || !l->used) return -1;
    int index=0;
    while(index+1<l->used && l->part[index+1].start<=ms) index++;
    l->index=index;
    l->reading=l->init_sent=0;
    return l->part[index].start;
}
int playlist_read(void *opaque,uint8_t *buf,int size)
{
    Playlist *l=opaque;
    int64_t limit=now_ms()+30000;
    while(!l->m->stop && !*l->io.cancel) {
        if(l->reading) {
            int rc=l->io.read(l->io.opaque,buf,size);
            if(rc!=AVERROR_EOF) return rc;
            l->reading=0;
        }
        if(l->index>=l->used) {
            if(l->ended) return AVERROR_EOF;
            if(now_ms()>limit) return AVERROR(ETIMEDOUT);
            l->m->buffering=1;
            for(int ms=0;ms<l->reload && !l->m->stop && !*l->io.cancel;ms+=50) usleep(50000);
            if(*l->io.cancel) return AVERROR_EXIT;
            if(!l->io.fetch(l->io.opaque,l->base,0,0) || !manifest(l,1)) return AVERROR(EIO);
            continue;
        }
        Part *part;
        if(!l->init_sent && l->init.url) {
            part=&l->init;l->init_sent=1;
        } else {
            part=l->part+l->index++;
            l->next=l->sequence+l->index;
        }
        if(!l->io.fetch(l->io.opaque,part->url,part->offset,part->length)) return AVERROR(EIO);
        l->m->buffering=0;
        l->reading=1;
    }
    return AVERROR_EXIT;
}
