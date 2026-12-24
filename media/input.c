/* Wave's resource loader. libcurl owns TLS and HTTP. Demuxers receive an
 * AVIOContext, never a path or network protocol. No full-video download. */
#define _GNU_SOURCE
#include "stream.h"
#include "playlist.h"
#include <libavutil/mem.h>
#include <libavutil/error.h>
#include <curl/curl.h>
#include <limits.h>
#include <strings.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

#define RING (512*1024)
#define MAX_RESCAN (64*1024*1024)
#define AV_BUFFER (32*1024)
struct Stream {
    WaveShared *m;
    AVIOContext *io;
    atomic_int cancel;
    Playlist *list;
    int segmented,svg;
    int64_t range_bytes;
    int local,code,done,paused,redirect,failed,headers,ranges,kind;
    int64_t pos,size,first,end,want,skip;
    CURL *curl;
    CURLM *multi;
    int added;
    unsigned char *ring;
    char url[WAVE_URL],target[WAVE_URL],range[48],err[CURL_ERROR_SIZE];
};
static int mime(const char *p)
{
    if(!strncasecmp(p,"image/svg+xml",13)) return W_PAGE;
    if(!strncasecmp(p,"image/",6)) return W_IMAGE;
    if(!strncasecmp(p,"audio/",6) || !strncasecmp(p,"application/ogg",15)) return W_AUDIO;
    if(!strncasecmp(p,"video/",6)) return W_VIDEO;
    return W_PAGE;
}
static size_t headers(char *data,size_t size,size_t n,void *ctx)
{
    Stream *s=ctx;
    size_t len=size*n;
    if(len>16384) return 0;
    char buf[WAVE_URL+128];
    if(len>=sizeof buf) return !strncasecmp(data,"location:",9)?0:len;
    memcpy(buf,data,len);buf[len]=0;
    while(len && (buf[len-1]=='\r' || buf[len-1]=='\n' || buf[len-1]==' ' || buf[len-1]=='\t'))
        buf[--len]=0;
    if(!strncasecmp(buf,"HTTP/",5)) {
        char *p=strchr(buf,' ');
        s->code=p?atoi(p+1):0;
        s->headers=0;s->kind=W_PAGE;s->target[0]=0;s->svg=s->segmented=0;
        return size*n;
    }
    if(s->headers) return size*n; /* trailers */
    if(!len) {
        if(s->code<200) return size*n;
        s->headers=1;
        if(s->code==301 || s->code==302 || s->code==303 || s->code==307 || s->code==308) {
            s->redirect=1;
        } else if(s->m->scope==W_FETCH && ((s->code>=200 && s->code<300) ||
                                             (s->code>=400 && s->code<600))) {
            s->m->http_status=s->code;
        } else if(s->code==200) {
            if(s->want>MAX_RESCAN) return 0;
            s->skip=s->want;  /* Small server without range support. */
        } else if(s->code==206) {
            if(!s->ranges) return 0;
        } else return 0;
        return size*n;
    }
    char *v=strchr(buf,':');
    if(!v) return size*n;
    *v++=0;
    while(*v==' ' || *v=='\t') v++;
    if(!strcasecmp(buf,"location")) {
        if(strlen(v)>=sizeof s->target) return 0;
        strcpy(s->target,v);
    } else if(!strcasecmp(buf,"content-type")) {
        s->kind=mime(v);
        s->svg=!strncasecmp(v,"image/svg+xml",13);
        if(!strncasecmp(v,"application/vnd.apple.mpegurl",29) ||
           !strncasecmp(v,"application/x-mpegurl",21) ||
           !strncasecmp(v,"audio/mpegurl",13) ||
           !strncasecmp(v,"application/dash+xml",20)) {
            s->segmented=1;s->kind=W_VIDEO;
        }
        if(!strncasecmp(v,"text/plain",10)) s->m->tracks|=WT_TEXT;
    } else if(!strcasecmp(buf,"content-length") && s->code==200) {
        char *end;
        long long total=strtoll(v,&end,10);
        if(*end || total<0 || total>INT64_MAX/2) return 0;
        s->size=total;
    } else if(!strcasecmp(buf,"content-range") && s->code==206) {
        long long a,b,total;
        if(sscanf(v,"bytes %lld-%lld/%lld",&a,&b,&total)!=3 ||
           a!=s->want || b<a || total<=b || total>INT64_MAX/2) return 0;
        if(s->size>=0 && s->size!=total) return 0;
        s->size=total;
        s->ranges=1;
    }
    return size*n;
}
static size_t body(char *data,size_t size,size_t n,void *ctx)
{
    Stream *s=ctx;
    size_t len=size*n;
    if(s->m->stop || !s->headers || s->redirect) return 0;
    /* Keep already read data for backwards seeks until more space is needed.
     * Pausing curl applies backpressure, even for a chunked live response. */
    size_t skip=s->skip<(int64_t)len?(size_t)s->skip:len;
    size_t use=len-skip;
    if(s->end-s->pos+(int64_t)use>RING) {
        s->paused=1;
        return CURL_WRITEFUNC_PAUSE;
    }
    s->skip-=skip;
    data+=skip;
    size_t i=s->end%RING,first=use<RING-i?use:RING-i;
    memcpy(s->ring+i,data,first);
    memcpy(s->ring,data+first,use-first);
    s->end+=use;
    if(s->first<s->end-RING) s->first=s->end-RING;
    return len;
}
static void detach(Stream *s)
{
    if(s->added) {
        curl_multi_remove_handle(s->multi,s->curl);
        s->added=0;
    }
}
static int begin(Stream *s,int64_t offset)
{
    detach(s);
    s->want=s->pos=s->first=s->end=offset;
    s->done=s->paused=s->redirect=s->failed=s->code=s->headers=s->ranges=0;
    s->skip=0;
    s->target[0]=s->err[0]=0;
    s->m->tracks&=~WT_TEXT;
    CURL *c=s->curl;
    curl_easy_reset(c);
#define SET(name,value) do { if(curl_easy_setopt(c,CURLOPT_##name,value)!=CURLE_OK) return 0; } while(0)
    SET(URL,s->url);
    SET(PROTOCOLS_STR,"http,https");
    SET(REDIR_PROTOCOLS_STR,"http,https");
    SET(FOLLOWLOCATION,0L);
    SET(DISALLOW_USERNAME_IN_URL,1L);
    SET(PROXY,"");
    SET(SSL_VERIFYPEER,1L);
    SET(SSL_VERIFYHOST,2L);
    SET(CAINFO,"/etc/ssl/certs/ca-certificates.crt");
    SET(NOSIGNAL,1L);
    SET(CONNECTTIMEOUT_MS,9000L);
    SET(LOW_SPEED_LIMIT,64L);
    SET(LOW_SPEED_TIME,15L);
    SET(USERAGENT,"HMH-Wave/0.3 (Linux; x86_64)");
    SET(HEADERFUNCTION,headers);
    SET(HEADERDATA,s);
    SET(WRITEFUNCTION,body);
    SET(WRITEDATA,s);
    SET(ERRORBUFFER,s->err);
    if(s->m->kind==W_PAGE) {
        SET(ACCEPT_ENCODING,"");
        SET(TIMEOUT_MS,20000L);
    } else {
        if(s->range_bytes>0) snprintf(s->range,sizeof s->range,"%lld-%lld",
            (long long)offset,(long long)(offset+s->range_bytes-1));
        else snprintf(s->range,sizeof s->range,"%lld-",(long long)offset);
        SET(RANGE,s->range);
    }
#undef SET
    if(curl_multi_add_handle(s->multi,c)!=CURLM_OK) return 0;
    s->added=1;
    return 1;
}
static int pump(Stream *s)
{
    int hops=0;
    int64_t start=now_ms();
    for(;;) {
        int active,left;
        if(s->m->stop || s->cancel) return 0;
        if(s->paused && s->end-s->pos<=RING-CURL_MAX_WRITE_SIZE) {
            s->paused=0;
            if(curl_easy_pause(s->curl,CURLPAUSE_CONT)!=CURLE_OK) return 0;
        }
        if(curl_multi_perform(s->multi,&active)!=CURLM_OK) return 0;
        CURLMsg *msg;
        while((msg=curl_multi_info_read(s->multi,&left))) {
            if(msg->msg!=CURLMSG_DONE) continue;
            s->done=1;
            if(msg->data.result!=CURLE_OK || s->skip) s->failed=1;
        }
        if(s->redirect) {
            char next[WAVE_URL];
            if(++hops>6 || !s->target[0] ||
               !wave_resolve(next,s->url,s->target) ||
               (s->m->scope!=W_RESOURCE && !wave_same_origin(s->m->url,next)) ||
               (wave_origin(s->url)==W_HTTPS && wave_origin(next)!=W_HTTPS))
                return fail(s->m,"Invalid redirect or too many redirects");
            strcpy(s->url,next);
            s->size=-1;
            if(!begin(s,s->want)) return 0;
            continue;
        }
        if(s->end>s->pos) return 1;
        if(s->done || !active) {
            if(s->failed || !s->headers) {
                if(s->code>=400) fail(s->m,"HTTP %d",s->code);
                else if(*s->err) fail(s->m,"%.170s",s->err);
                else fail(s->m,"Network transfer failed");
                return 0;
            }
            return 1;
        }
        if(now_ms()-start>=250) s->m->buffering=1;
        if(curl_multi_poll(s->multi,NULL,0,80,NULL)!=CURLM_OK) return 0;
    }
}
static int read_bytes(void *opaque,uint8_t *out,int len)
{
    Stream *s=opaque;
    if(s->m->stop || s->cancel) return AVERROR_EXIT;
    if(s->local) {
        ssize_t n;
        do { n=pread(WAVE_FILE_FD,out,len,s->pos); } while(n<0 && errno==EINTR);
        if(n<0) return AVERROR(errno);
        if(n==0) return AVERROR_EOF;
        s->pos+=n;
        return n;
    }
    if(s->range_bytes>0) {
        int64_t remain=s->range_bytes-(s->pos-s->want);
        if(remain<=0) return AVERROR_EOF;
        if(remain<len) len=(int)remain;
    }
    if(s->end==s->pos && !s->done) {
        if(!pump(s)) return AVERROR(EIO);
        s->m->buffering=0;
    }
    if(s->pos==s->end) return (s->failed || s->range_bytes>0)?AVERROR(EIO):AVERROR_EOF;
    if(len>s->end-s->pos) len=(int)(s->end-s->pos);
    size_t i=s->pos%RING,n=(size_t)len<RING-i?(size_t)len:RING-i;
    memcpy(out,s->ring+i,n);
    memcpy(out+n,s->ring,(size_t)len-n);
    s->pos+=len;
    return len;
}
static const char *current_url(void *opaque)
{
    return ((Stream *)opaque)->url;
}
static int fetch_part(void *opaque,const char *url,int64_t offset,int64_t length)
{
    Stream *s=opaque;
    if(wave_origin(url)<W_HTTP ||
       (wave_origin(s->m->url)==W_HTTPS && wave_origin(url)!=W_HTTPS)) return 0;
    strcpy(s->url,url);
    s->size=-1;
    s->range_bytes=length;
    return begin(s,offset);
}
static int segmented_url(const char *url)
{
    size_t n=strcspn(url,"?#");
    return (n>=5 && !strncasecmp(url+n-5,".m3u8",5)) || (n>=4 && !strncasecmp(url+n-4,".mpd",4));
}
int stream_list_duration(Stream *s)
{
    return playlist_duration(s->list);
}
int stream_list_seek(Stream *s,int target)
{
    if(!s->list) return -1;
    if(s->io) {av_freep(&s->io->buffer);avio_context_free(&s->io);}
    return playlist_seek(s->list,target);
}
int stream_seekable(Stream *s)
{
    if(s->list) return 0;
    return s->local || (s->size>0 && (s->ranges || s->size<=MAX_RESCAN));
}
static int64_t seek_bytes(void *opaque,int64_t off,int whence)
{
    Stream *s=opaque;
    whence&=~AVSEEK_FORCE;
    if(whence==AVSEEK_SIZE) return s->size>=0?s->size:AVERROR(ENOSYS);
    int64_t base;
    if(whence==SEEK_CUR) base=s->pos;
    else if(whence==SEEK_SET) base=0;
    else if(whence==SEEK_END && s->size>=0) base=s->size;
    else return AVERROR(EINVAL);
    if(off< -base || off>INT64_MAX/2-base) return AVERROR(EINVAL);
    off+=base;
    if(s->size>=0 && off>s->size) return AVERROR(EINVAL);
    if(s->local || (s->first<=off && off<=s->end)) return s->pos=off;
    if(!stream_seekable(s)) return AVERROR(ENOSYS);
    if(off==s->size) {
        detach(s);s->done=1;s->failed=0;
        return s->pos=s->first=s->end=off;
    }
    if(!begin(s,off)) return AVERROR(EIO);
    return off;
}
static Stream *open_at(WaveShared *m,const char *url,int auxiliary)
{
    Stream *s=calloc(1,sizeof *s);
    if(!s) return NULL;
    s->m=m;
    atomic_init(&s->cancel,0);
    s->size=-1;
    strcpy(s->url,url);
    if(wave_origin(url)==W_LOCAL) {
        struct stat st;
        if(fstat(WAVE_FILE_FD,&st) || !S_ISREG(st.st_mode) || st.st_size<=0) goto error;
        s->local=1;s->size=st.st_size;
        size_t n=strcspn(s->url,"?#");
        if(n>=4 && !strncasecmp(s->url+n-4,".txt",4)) m->tracks|=WT_TEXT;
    } else {
        if(curl_global_init(CURL_GLOBAL_DEFAULT)) goto error;
        s->curl=curl_easy_init();s->multi=curl_multi_init();s->ring=malloc(RING);
        if(!s->curl || !s->multi || !s->ring || !begin(s,0) || !pump(s)) goto error;
        m->buffering=0;
        if(!auxiliary) strcpy(m->final_url,s->url);
        if(m->kind==W_PAGE && s->kind) m->result=s->kind;
        if((m->kind==W_VIDEO || m->kind==W_AUDIO) && (auxiliary || s->segmented || segmented_url(s->url))) {
            s->list=playlist_open(m,(PartIO){s,&s->cancel,current_url,fetch_part,read_bytes},auxiliary);
            if(!s->list) goto error;
        }
    }
    return s;
error:
    stream_close(s);
    return NULL;
}
Stream *stream_open(WaveShared *m)
{
    return open_at(m,m->url,0);
}
const char *stream_audio_uri(Stream *s)
{
    return s?playlist_audio(s->list):NULL;
}
Stream *stream_audio_open(WaveShared *m,const char *url)
{
    if(!url || wave_origin(url)<W_HTTP ||
       (wave_origin(m->url)==W_HTTPS && wave_origin(url)!=W_HTTPS)) return NULL;
    return open_at(m,url,1);
}
int stream_is_vector(const Stream *s)
{
    size_t n=strcspn(s->url,"?#");
    return s->svg || (n>=4 && !strncasecmp(s->url+n-4,".svg",4));
}
int stream_document(Stream *s)
{
    WaveShared *m=s->m;
    if(m->result!=W_PAGE) return 1; /* Direct resource, launch player on demand. */
    int used=0;
    int limit=(m->scope==W_FETCH || m->kind==W_IMAGE)?WAVE_FETCH_LIMIT:WAVE_DOCUMENT;
    while(used<=limit) {
        int n=read_bytes(s,(uint8_t *)m->data.html+used,limit+1-used);
        if(n==AVERROR_EOF) break;
        if(n<=0) return fail(m,"Document download interrupted");
        used+=n;
    }
    if(used>limit) return fail(m,"Response exceeds the document size limit");
    if(memchr(m->data.html,0,used)) return fail(m,"Cannot display binary data as UTF-8");
    m->doc_size=used;m->data.html[used]=0;
    return 1;
}
AVIOContext *stream_avio(Stream *s)
{
    unsigned char *b=av_malloc(AV_BUFFER);
    if(!b) return NULL;
    if(s->list) s->io=avio_alloc_context(b,AV_BUFFER,0,s->list,playlist_read,NULL,NULL);
    else s->io=avio_alloc_context(b,AV_BUFFER,0,s,read_bytes,NULL,seek_bytes);
    if(!s->io) {av_free(b);return NULL;}
    s->io->seekable=stream_seekable(s)?AVIO_SEEKABLE_NORMAL:0;
    return s->io;
}
int stream_interrupted(Stream *s)
{
    return s->cancel || s->m->stop;
}
void stream_interrupt(Stream *s,int on)
{
    s->cancel=on;
    if(!on && s->io) {
        s->io->error=0;
        s->io->eof_reached=0;
    }
}
void stream_close(Stream *s)
{
    if(!s) return;
    if(s->io) {av_freep(&s->io->buffer);avio_context_free(&s->io);}
    detach(s);
    playlist_close(s->list);
    if(s->curl) curl_easy_cleanup(s->curl);
    if(s->multi) curl_multi_cleanup(s->multi);
    if(!s->local) curl_global_cleanup();
    free(s->ring);
    free(s);
}
