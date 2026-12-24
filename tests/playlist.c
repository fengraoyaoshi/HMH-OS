/* In-memory playlist state machine. Every fetch is recorded and never
 * leaves this process. The integration suite separately checks real HTTP. */
#define _GNU_SOURCE
#include "playlist.h"
#include "stream.h"
#include <assert.h>
#include <libavutil/error.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static const char origin[]="https://media.test/catalog/one.mpd";
static WaveShared m;
typedef struct {
    atomic_int cancel;
    char url[WAVE_URL];
    const char *data;
    int calls;
    int64_t start,len;
} Fixture;
static Fixture f;
int stream_pixel_limit(void) {return 1280*720;}
int64_t now_ms(void) {return 0;}
int fail(WaveShared *shared,const char *fmt,...)
{
    (void)shared;(void)fmt;
    return 0;
}
static const char *current(void *opaque) {return ((Fixture *)opaque)->url;}
static int fetch(void *opaque,const char *url,int64_t start,int64_t len)
{
    Fixture *v=opaque;
    assert(wave_origin(url)==W_HTTPS);
    strcpy(v->url,url);v->calls++;
    v->start=start;v->len=len;
    v->data="M";
    return 1;
}
static int take(void *opaque,uint8_t *dest,int n)
{
    Fixture *v=opaque;
    int k=(int)strlen(v->data);
    if(!k) return AVERROR_EOF;
    if(k>n) k=n;
    if(k>17) k=17; /* cross tag, entity, URL and number boundaries */
    memcpy(dest,v->data,(size_t)k);
    v->data+=k;
    return k;
}
static Playlist *parse_text(const char *text,int audio)
{
    strcpy(f.url,origin);f.data=text;f.calls=0;f.cancel=0;
    return playlist_open(&m,(PartIO){&f,&f.cancel,current,fetch,take},audio);
}
static void read_check(Playlist *list,const char *uri)
{
    unsigned char out[8];
    assert(playlist_read(list,out,sizeof out)==1 && out[0]=='M');
    assert(!strcmp(f.url,uri));
}
static const char mpd[]=
    "<?xml version='1.0'?><x:MPD type='static' mediaPresentationDuration='PT6S'>"
    "<BaseURL>../movie/</BaseURL><Period><AdaptationSet contentType='video'>"
    "<SegmentTemplate initialization='i-$RepresentationID$.mp4' media='$Time$-$Bandwidth$-$$.m4s?a=1&amp;b=2'"
    " timescale='90000' presentationTimeOffset='9000000000'>"
    "<SegmentTimeline><S t='9000000000' d='90000' r='1'/><S d='180000' r='-1'/></SegmentTimeline>"
    "</SegmentTemplate><Representation id='tooLarge' width='1920' height='1080' bandwidth='3000000'/>"
    "<Representation id='ready' width='960' height='540' bandwidth='500000'><BaseURL>hd/</BaseURL></Representation>"
    "</AdaptationSet><AdaptationSet mimeType='audio/mp4'><Representation id='a'>"
    "<BaseURL>stereo.mp4</BaseURL><SegmentList timescale='1' duration='3'>"
    "<Initialization range='0-79'/><SegmentURL mediaRange='80-179'/><SegmentURL mediaRange='180-249'/>"
    "</SegmentList></Representation></AdaptationSet></Period></x:MPD>";
static void verify(void)
{
    Playlist *p=parse_text(mpd,0);
    assert(p && playlist_duration(p)==6000 && !strcmp(playlist_audio(p),origin));
    read_check(p,"https://media.test/movie/hd/i-ready.mp4");
    read_check(p,"https://media.test/movie/hd/9000000000-500000-$.m4s?a=1&b=2");
    assert(playlist_seek(p,3999)==2000);
    read_check(p,"https://media.test/movie/hd/i-ready.mp4");
    read_check(p,"https://media.test/movie/hd/9000180000-500000-$.m4s?a=1&b=2");
    read_check(p,"https://media.test/movie/hd/9000360000-500000-$.m4s?a=1&b=2");
    unsigned char tmp[4];
    assert(playlist_read(p,tmp,sizeof tmp)==AVERROR_EOF);
    playlist_close(p);
    p=parse_text(mpd,1);
    assert(p && !playlist_audio(p));
    assert(playlist_seek(p,3500)==3000);
    read_check(p,"https://media.test/movie/stereo.mp4");
    assert(f.start==0 && f.len==80);
    read_check(p,"https://media.test/movie/stereo.mp4");
    assert(f.start==180 && f.len==70);
    playlist_close(p);
    p=parse_text("#EXTM3U\n#EXTINF:1.4,\na.ts\n#EXTINF:2.2,\nb.ts\n#EXT-X-ENDLIST\n",0);
    assert(p && playlist_duration(p)==3600 && playlist_seek(p,1401)==1400);
    read_check(p,"https://media.test/catalog/b.ts");
    f.cancel=1;
    assert(playlist_read(p,tmp,sizeof tmp)==AVERROR_EXIT);
    playlist_close(p);
    assert(!parse_text("<MPD><ContentProtection /></MPD>",0));
    assert(!parse_text("#EXTM3U\n#EXTINF:1,\nhttp://media.test/not-tls\n#EXT-X-ENDLIST\n",0));
}
int main(int argc,char **argv)
{
    m.kind=W_VIDEO;m.maxw=1920;m.maxh=1080;
    verify();
    int n=argc>1?atoi(argv[1]):3000;
    srand(1);
    for(int i=0;i<n;i++) {
        char input[sizeof mpd];memcpy(input,mpd,sizeof mpd);
        for(int j=0;j<=i%9;j++) input[rand()%(sizeof mpd-1)]=(char)(rand()%128);
        Playlist *p=parse_text(input,i&1);
        if(p) {
            assert(playlist_duration(p)>0);
            assert(playlist_seek(p,i*71)>=0);
            playlist_close(p);
        }
    }
    printf("PASS: HLS and DASH addressing, ranges, nested URLs, selection, seeks, %d mutated manifests\n",n);
    return 0;
}
