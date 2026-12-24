/* A deliberately small hierarchical URL resolver. HTTP(S) pages cannot
 * cross into the local file or built-in namespaces. No shell expansion. */
#include "wave_url.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include <stdint.h>

int wave_urlsafe(const char *s)
{
    if(!s || !*s || strlen(s)>=WAVE_URL) return 0;
    for(const unsigned char *p=(const unsigned char*)s; *p; p++)
        if(*p<=32 || *p==127 || *p=='\\') return 0;
    return 1;
}

int wave_origin(const char *url)
{
    if(!wave_urlsafe(url)) return W_BAD;
    if(!strncmp(url,"wave:",5)) {
        const char *s=url+5;
        int n=(int)strcspn(s,"?#");
        return ((n==4 && (!strncmp(s,"home",4) || !strncmp(s,"help",4))) ||
                (n==9 && !strncmp(s,"bookmarks",9))) ? W_BUILTIN : W_BAD;
    }
    if(!strncmp(url,"file:///data/",13) || !strncmp(url,"file:///usr/share/hmh/wave/",27))
        return W_LOCAL;
    int tls=!strncasecmp(url,"https://",8);
    if(!tls && strncasecmp(url,"http://",7)) return W_BAD;
    const char *host=url+(tls?8:7);
    size_t length=strcspn(host,"/?#");
    if(!length || length>320 || memchr(host,'@',length) || memchr(host,'%',length))
        return W_BAD;
    const char *end=host+length,*port=NULL;
    if(*host=='[') {
        const char *close=memchr(host,']',length);
        if(!close || close<=host+1) return W_BAD;
        if(close+1<end) {
            if(close[1]!=':') return W_BAD;
            port=close+2;
        }
    } else {
        const char *p=host;
        while(p<end && *p!=':') {
            if(!isalnum((unsigned char)*p) && *p!='-' && *p!='.') return W_BAD;
            ++p;
        }
        if(p==host) return W_BAD;
        if(p<end) port=p+1;
    }
    if(port) {
        if(port==end || end-port>5) return W_BAD;
        for(const char *p=port;p<end;p++) if(!isdigit((unsigned char)*p)) return W_BAD;
        long value=strtol(port,NULL,10);
        if(value<1 || value>65535) return W_BAD;
    }
    return tls?W_HTTPS:W_HTTP;
}

static int normalize(char *out,const char *raw)
{
    int kind=wave_origin(raw);
    if(!kind) return 0;
    if(kind==W_BUILTIN) { strcpy(out,raw); return 1; }
    const char *path=strstr(raw,"://")+3;
    path+=strcspn(path,"/?#");
    size_t prefix=path-raw;
    char buf[WAVE_URL+2];
    memcpy(buf,raw,prefix);
    size_t pos=prefix;
    const char *suffix=path+strcspn(path,"?#");
    if(path==suffix) buf[pos++]='/';
    while(path<suffix) {
        const char *q=path+1;
        while(q<suffix && *q!='/') q++;
        int one=q-path==2 && path[1]=='.';
        int two=q-path==3 && path[1]=='.' && path[2]=='.';
        if(two && pos>prefix) {
            do { --pos; } while(pos>prefix && buf[pos]!='/');
        }
        if(one||two) {
            if(q==suffix) buf[pos++]='/';
        } else {
            memcpy(buf+pos,path,q-path);
            pos+=q-path;
        }
        path=q;
    }
    if(pos+strlen(suffix)>=WAVE_URL) return 0;
    strcpy(buf+pos,suffix);
    if(wave_origin(buf)!=kind) return 0;
    strcpy(out,buf);
    return 1;
}

int wave_resolve(char out[WAVE_URL],const char *base,const char *ref)
{
    int from=wave_origin(base);
    if(!from || !ref || strlen(ref)>=WAVE_URL) return 0;
    char raw[WAVE_URL];
    size_t n=0;
    if(ref[strcspn(ref,"/:?#")]==':') {
        n=0;
    } else if(ref[0]=='/' && ref[1]=='/') {
        if(from<W_HTTP) return 0;
        n=from==W_HTTP?5:6;
    } else if(!*ref || *ref=='#') {
        n=strcspn(base,"#");
    } else if(*ref=='?') {
        n=strcspn(base,"?#");
    } else {
        if(from==W_BUILTIN) return 0;
        const char *p=strstr(base,"://")+3;
        p+=strcspn(p,"/?#");
        n=p-base;
        if(*ref!='/') {
            size_t end=strcspn(base,"?#");
            while(end>n && base[end-1]!='/') --end;
            if(end==n) {
                if(n+strlen(ref)+1>=WAVE_URL) return 0;
                memcpy(raw,base,n);raw[n++]='/';
                strcpy(raw+n,ref);
                return normalize(out,raw);
            }
            n=end;
        }
    }
    if(n+strlen(ref)>=sizeof raw) return 0;
    memcpy(raw,base,n);
    strcpy(raw+n,ref);
    int to=wave_origin(raw);
    if(from>=W_HTTP && to<W_HTTP) return 0;
    return normalize(out,raw);
}

int wave_file_url(char out[WAVE_URL],const char *path)
{
    static const char hex[]="0123456789ABCDEF";
    char tmp[WAVE_URL]="file://";
    size_t n=7;
    for(const unsigned char *s=(const unsigned char*)path;*s;s++) {
        if(n+3>=sizeof tmp) return 0;
        if(isalnum(*s)||strchr("/-._~",*s)) tmp[n++]=(char)*s;
        else {
            tmp[n++]='%';tmp[n++]=hex[*s>>4];tmp[n++]=hex[*s&15];
        }
    }
    tmp[n]=0;
    return normalize(out,tmp);
}

int wave_address(char out[WAVE_URL],const char *typed)
{
    if(!typed) return 0;
    while(isspace((unsigned char)*typed)) ++typed;
    size_t n=strlen(typed);
    while(n && isspace((unsigned char)typed[n-1])) --n;
    if(n==0 || n>=WAVE_URL) return 0;
    char buf[WAVE_URL];
    memcpy(buf,typed,n);buf[n]=0;
    if(*buf=='/') return wave_file_url(out,buf);
    if(wave_origin(buf)) return normalize(out,buf);
    if(strstr(buf,"://") || n+8>=WAVE_URL) return 0;
    memmove(buf+8,buf,n+1);memcpy(buf,"https://",8);
    return normalize(out,buf);
}

static int hex(int c)
{
    if(c>='0' && c<='9') return c-'0';
    if(c>='a' && c<='f') return c-'a'+10;
    if(c>='A' && c<='F') return c-'A'+10;
    return -1;
}
int wave_decode_path(char *dst,size_t cap,const char *src)
{
    size_t n=0;
    while(*src && *src!='?' && *src!='#') {
        unsigned char c=*src++;
        if(c=='%') {
            if(!src[0] || !src[1] || hex(src[0])<0 || hex(src[1])<0) return 0;
            c=hex(src[0])*16+hex(src[1]);src+=2;
        }
        if(c<32 || c==127 || c=='\\' || n+1>=cap) return 0;
        dst[n++]=(char)c;
    }
    if(n>=cap) return 0;
    dst[n]=0;
    return 1;
}
int wave_same_page(const char *a,const char *b)
{
    size_t len=strcspn(a,"#");
    return len==strcspn(b,"#") && !memcmp(a,b,len);
}
int wave_kind(const char *url)
{
    static const struct {const char *ext; int kind;} map[]={
        {".m3u8",W_VIDEO},{".mpd",W_VIDEO},{".mp4",W_VIDEO},{".m4v",W_VIDEO},{".webm",W_VIDEO},{".mkv",W_VIDEO},
        {".mov",W_VIDEO},{".avi",W_VIDEO},{".ts",W_VIDEO},{".mpg",W_VIDEO},
        {".wav",W_AUDIO},{".mp3",W_AUDIO},{".m4a",W_AUDIO},{".ogg",W_AUDIO},
        {".aac",W_AUDIO},{".flac",W_AUDIO},{".opus",W_AUDIO},{".oga",W_AUDIO},
        {".avif",W_IMAGE},{".png",W_IMAGE},{".jpg",W_IMAGE},{".jpeg",W_IMAGE},{".webp",W_IMAGE},
        {".gif",W_IMAGE},{".bmp",W_IMAGE},{NULL,W_PAGE}
    };
    size_t n=strcspn(url,"?#");
    for(int i=0;map[i].ext;i++) {
        size_t k=strlen(map[i].ext);
        if(n>=k && !strncasecmp(url+n-k,map[i].ext,k)) return map[i].kind;
    }
    return W_PAGE;
}

/* Use an exact scheme and authority match. Keep the two file roots isolated.
 * Intentionally conservative for explicit versus implicit ports. */
int wave_same_origin(const char *a,const char *b)
{
    int kind=wave_origin(a);
    if(kind<W_LOCAL || wave_origin(b)!=kind) return 0;
    if(kind==W_LOCAL) return !strncmp(a,b,13);
    const char *sa=strstr(a,"://")+3,*sb=strstr(b,"://")+3;
    size_t n=strcspn(sa,"/?#");
    return n==strcspn(sb,"/?#") && !strncasecmp(sa,sb,n);
}
