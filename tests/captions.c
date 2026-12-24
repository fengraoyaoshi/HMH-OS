#include "wave_vtt.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
static WVtt track;
static const char *lines[4];
static int load(const char *data) {return wave_vtt_load(&track,data,strlen(data));}
int main(void)
{
    assert(load("\xef\xbb\xbfWEBVTT some cues\r\n\r\n"
                "NOTE ignore these\r\n00:00.500 --> 00:02.000\r\nno\r\n\r\n"
                "first\r\n00:00.500 --> 00:02.000 align:center\r\n"
                "<b>A</b> &amp; <v Joe>B</v>\r\nTwo lines\r\n\r\n"
                "00:00:01.000 --> 00:00:01.100\nOverlay\n\n"
                "00:00.900 --> 00:00.800\ninvalid\n\n"
                "00:01.900 --> 00:02.300\n&lt;text&gt;"));
    assert(track.count==3);
    assert(!wave_vtt_at(&track,499,lines,4));
    assert(wave_vtt_at(&track,500,lines,4)==1 && !strcmp(lines[0],"A & B\nTwo lines"));
    assert(wave_vtt_at(&track,1000,lines,4)==2 && !strcmp(lines[0],"Overlay"));
    assert(wave_vtt_at(&track,1100,lines,4)==1);
    assert(wave_vtt_at(&track,2090,lines,4)==1 && !strcmp(lines[0],"<text>"));
    assert(wave_vtt_at(&track,1950,lines,4)==2);
    assert(!wave_vtt_at(&track,2300,lines,4));
    assert(!load("WEBVTT\n\n0 --> 600\nno"));
    assert(!load("WEBVTT\n\n00:60.000 --> 99:60.000\nbad"));
    assert(!load("WEBVTT\n\n999:00:00.000 --> 999:00:01.000\nno"));
    assert(!load("WEBVTT other --> thing\n\n00:00.000 --> 00:00.001\nX"));
    assert(!wave_vtt_load(&track,"WEBVTT\0garbage",14));
    assert(!wave_vtt_load(&track,"WEBVTT",WV_MAX_BYTES+1));
    const char sub[]="\xef\xbb\xbf" "1\r\n00:00:00,216 --> 00:00:00,990\r\n"
                     "<i>Left</i>\r\nOne\r\n\r\n2\r\n00:00:00,980 --> 00:00:01,620\r\n右声道\r\n";
    assert(!load(sub));
    assert(wave_srt_load(&track,sub,strlen(sub)) && track.count==2);
    assert(wave_vtt_at(&track,215,lines,4)==0);
    assert(wave_vtt_at(&track,216,lines,4)==1 && !strcmp(lines[0],"Left\nOne"));
    assert(wave_vtt_at(&track,989,lines,4)==2 && !strcmp(lines[0],"右声道"));
    assert(wave_vtt_at(&track,1620,lines,4)==0);
    const char bad[]="1\n03:601:00,001 --> 00:00:12,001\ninvalid";
    assert(!wave_srt_load(&track,bad,sizeof bad-1));
    for(int i=1;i<10000;i++) {
        char buf[1024]="WEBVTT\n\n00:00.000 --> 00:01.000\n";
        int n=5+i%1019;
        for(int j=32;j<n;j++) buf[j]=(char)(1+rand()%254);
        if(i%3==0) buf[rand()%n]=(char)(1+rand()%254);
        if(wave_vtt_load(&track,buf,(size_t)n)) wave_vtt_at(&track,i,lines,4);
        memcpy(buf,"3\n00:00:00,010 --> 00:00:01,900\n",32);
        if(i%2) buf[rand()%n]=(char)(1+rand()%254);
        if(wave_srt_load(&track,buf,(size_t)n)) wave_vtt_at(&track,i,lines,4);
    }
    wave_vtt_free(&track);
    puts("PASS: SubRip and WebVTT timing, UTF-8 BOM, CRLF, overlapping cues, markup and malformed input");
}
