/* Integration test with the real WM, shared-memory IPC and real decoders.
 * Run via make media-test. The test helper sends PCM to the ALSA null sink. */
#define _GNU_SOURCE
#include "wave_ui.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

extern App app_wave;
static unsigned *pixels;
static int width,height;
static Canvas screen;
static WaveUI *u;
static uint64_t t0;
static uint64_t clock_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}
static unsigned now(void) {return (unsigned)(clock_ms()-t0)+1000;}
static void step(int ms)
{
    uint64_t end=clock_ms()+ms;
    do {
        Event tick={.type=EV_TICK,.now_ms=now()};
        gui_event(&tick);
        gui_frame(tick.now_ms);
        usleep(8000);
    } while(clock_ms()<end);
}
static void snap(const char *name)
{
    char file[160];
    snprintf(file,sizeof file,"build/%s.ppm",name);
    FILE *fp=fopen(file,"wb");
    assert(fp);
    fprintf(fp,"P6\n%d %d\n255\n",width,height);
    for(int i=0;i<width*height;i++) {
        unsigned p=pixels[i];
        unsigned char a[3]={p>>16,p>>8,p};
        fwrite(a,3,1,fp);
    }
    fclose(fp);
    printf("snapshot %s, elements=%d boxes=%d doc=%d viewport=%dx%d scroll=%d\n",
           file,u->doc.nodes,u->doc.nboxes,u->doc.height,u->width,u->height-W_BAR,u->scroll);
}
static void key(int k,int mods)
{
    Event ev={.type=EV_KEY,.key=k,.mods=mods,.now_ms=now()};
    gui_event(&ev);
}
static void enter(const char *url)
{
    key('l',MOD_CTRL);
    for(const char *p=url;*p;p++) key(*p,0);
    key(K_ENTER,0);
}
static void click(int x,int y)
{
    Event ev={.type=EV_MOUSE_DOWN,.x=x,.y=y,.button=1,.now_ms=now()};
    app_wave.event(&app_wave,&ev);
    ev.type=EV_MOUSE_UP;
    app_wave.event(&app_wave,&ev);
}
static void resize_to(int w,int h)
{
    width=w;height=h;
    unsigned *p=calloc((size_t)w*h,sizeof *p);
    assert(p);
    canvas_init(&screen,p,w,h);
    if(pixels) gui_resize(&screen);
    else gui_init(&screen);
    free(pixels);
    pixels=p;
}
static void preview(void)
{
    step(540);
    assert(u->doc.nassets==2 && !u->load_error && u->images[0].frame.pixels);
    snap("wave");
    resize_to(800,600);step(100);snap("wave-800");
    resize_to(640,480);step(100);snap("wave-640");
    resize_to(1280,800);step(100);snap("wave-1280");
    set_lang(LANG_ZH);
    key(K_F5,0);step(180);
    snap("wave-zh");
    set_lang(LANG_EN);
    resize_to(1024,768);
    key(K_F5,0);step(200);
}
static void exercise(void)
{
    const WBox *b=wave_media_box(&u->doc,0);
    assert(b);
    click(b->x+b->w/2,b->y+W_BAR+b->h/2);
    step(1000);
    if(u->failed) fprintf(stderr,"Error: %s\n",u->media_error);
    assert(u->playing==0 && u->video.pixels && u->time_ms>300 && !u->failed);
    snap("wave-playing");
    key(' ',0);
    step(120);
    int pause=u->time_ms;
    step(230);
    assert(u->paused && abs(pause-u->time_ms)<70);
    snap("wave-pause");
    b=wave_media_box(&u->doc,0);
    WControls bar=wave_controls(b->x,b->y+W_BAR,b->w,b->h,1);
    click(bar.rail+(bar.rail_end-bar.rail)*2/3,bar.mid);
    step(240);
    assert(u->time_ms>3650 && u->time_ms<4200 && u->paused);
    click(bar.vol_x+bar.vol_len/2,bar.mid);
    assert(u->volume>=48 && u->volume<=52);
    key('m',0);assert(!u->volume);key('m',0);assert(u->volume>0);
    click(bar.full_x,bar.mid);
    assert(wm_fullscreen() && u->fillscreen);
    key(' ',0);step(760);snap("wave-full");
    key(K_ESC,0);step(180);
    assert(!wm_fullscreen() && !u->fillscreen);
    step(1700);
    assert(u->finished && !u->failed);
    b=wave_media_box(&u->doc,1);
    click(b->x+24,b->y+W_BAR+32-u->scroll);
    step(500);
    assert(u->playing==1 && (u->tracks&WT_OUTPUT));
    snap("wave-audio");
    key('a',0);step(140);
    assert(u->player.mem && u->player.mem->output_request==0 && !u->failed);
    assert(strstr(u->message,"No other available"));
    enter("wave:help#controls");
    step(180);
    assert(u->playing<0 && u->scroll>0 && u->doc.root);
    snap("wave-help");
    key('f',MOD_CTRL);
    for(const char *p="wave";*p;p++) key(*p,0);
    step(55);
    assert(u->finding && u->find.total>1 && u->find.index==0);
    key(K_ENTER,0);assert(u->find.index==1);
    key(K_F3,MOD_SHIFT);assert(!u->find.index);
    key('a',MOD_CTRL);
    for(const char *p="audio output";*p;p++) key(*p,0);
    step(70);
    assert(u->find.total==2 && u->find.match[0].last>u->find.match[0].first);
    key(K_ENTER,0);
    assert(u->find.index==1 && u->find.match[1].last>u->find.match[1].first);
    snap("wave-find");
    key(K_ESC,0);assert(!u->finding);
    key(K_LEFT,MOD_ALT);step(170);
    assert(!strcmp(u->url,"wave:home") && !u->scroll);
    key(K_RIGHT,MOD_ALT);step(100);
    assert(!strcmp(u->url,"wave:help#controls"));
    key('=',MOD_CTRL);step(100);
    assert(u->zoom==110 && u->doc.zoom==110);
    key('0',MOD_CTRL);
    enter("file:///usr/share/hmh/wave/ripple.mp4");
    step(6450);
    printf("Full UI playback: %d presented, %d decoded, %d skipped, duration=%d ms\n",
           u->frames_presented,u->frames_decoded,u->frames_skipped,u->duration_ms);
    assert(u->finished && !u->failed && u->frames_presented>=165 && u->frames_decoded==180);
    enter("file:///usr/share/hmh/wave/channels.opus");
    step(200);
    assert(u->playing==0 && u->player.mem);
    wm_open("clock");
    assert(!app_wave.state && !gui_web_active());
    wm_open("wave");u=app_wave.state;
    assert(!strcmp(u->url,"wave:home"));
}
static void redraw_bench(void)
{
    step(800);
    assert(u->images[0].frame.pixels && !u->loading);
    /* Keep a stable real frame, move a pointer across the image edge and
     * compare partial redraws against a fresh full-screen composite. */
    const WBox *box=wave_media_box(&u->doc,0);
    assert(box);
    WaveFrame *f=&u->images[0].frame;
    u->video=*f;
    size_t plane=(size_t)f->w*f->h*4,total=(size_t)width*height*4;
    unsigned *copy=malloc(total);
    u->video.pixels=malloc(plane);
    assert(copy && u->video.pixels);
    memcpy(u->video.pixels,f->pixels,plane);
    u->playing=0;u->duration_ms=6000;u->tracks=WT_AUDIO|WT_VIDEO|WT_OUTPUT;
    for(int move=0;move<3;move++) {
        Event hover={.type=EV_MOUSE_MOVE,.now_ms=now(),.x=move==0?210:move==1?410:40,.y=271};
        gui_event(&hover);
        for(int k=0;k<100;k++) gui_frame(now()+k*15);
        wm_invalidate();gui_frame(now());
        for(int i=0;i<12;i++) {
            unsigned stamp=now()+10+i*16;
            u->time_ms=i*435;
            for(int y=0;y<f->h;y++) u->video.pixels[(size_t)y*f->w+210]^=0x123456;
            wm_media_changed();
            assert(gui_frame(stamp));
            GuiDamage damage[2];
            assert(gui_damage_rects(damage)==1);
            assert(damage[0].w==box->w && damage[0].h==box->h);
            memcpy(copy,pixels,total);
            /* Simulate native fbdev retaining the static rows on screen
             * while the scratch pages outside the media box are unmapped. */
            size_t pitch=(size_t)width*4;
            size_t lo=damage[0].y*pitch,hi=lo+damage[0].h*pitch;
            assert(hi<=total);
            gui_shadow_trimmed(copy,lo,hi);
            memset(pixels,0,lo);
            memset((char *)pixels+hi,0,total-hi);
            wm_media_changed();
            assert(gui_frame(stamp));
            assert(gui_damage_rects(damage)==1);
            gui_shadow_restore();
            assert(!memcmp(copy,pixels,total));
            wm_invalidate();gui_frame(stamp);
            if(memcmp(copy,pixels,total)) {
                for(int k=0;k<width*height;k++) if(copy[k]!=pixels[k]) {
                    fprintf(stderr,"Mismatch at %d,%d %x != %x\n",k%width,k/width,copy[k],pixels[k]);
                    break;
                }
                abort();
            }
        }
    }
    for(int pass=0;pass<2;pass++) {
        uint64_t start=clock_ms();
        for(int i=0;i<240;i++) {
            if(pass) wm_media_changed(); else wm_invalidate();
            u->time_ms=i*25;
            assert(gui_frame(now()));
        }
        printf("render %dx%d, %dx%d region, 240 %s redraws %llu ms\n",
            width,height,box->w,box->h,pass?"partial":"full",(unsigned long long)(clock_ms()-start));
    }
    puts("PASS: 36 damaged video composites and discarded-row restores match the full WM");
    assert(gui_video_scanout(now(),copy)<0);
    wm_set_fullscreen(1);
    u->fillscreen=1;
    int fw=u->video.w,fh=u->video.h;
    unsigned *saved=u->video.pixels;
    unsigned *movie=malloc(total);
    assert(movie);
    for(int i=0;i<width*height;i++) movie[i]=0xc4012378u^(unsigned)i;
    for(int k=0;k<12;k++) {
        /* Toggle letterboxing, controls and paused overlays. No pixel
         * from a previous display buffer may bleed into the result. */
        u->video.pixels=k&1?saved:movie;
        u->video.w=k&1?fw:width;
        u->video.h=k&1?fh:height;
        u->paused=k%3==0;
        u->stats=k%4==0;
        u->time_ms=k*411;
        u->now=4000;
        u->last_input=k%3?100:3900;
        unsigned stamp=now()+k*15;
        memset(copy,0xad,total);
        memset(pixels,0xda,total);
        wm_invalidate();
        assert(gui_video_scanout(stamp,copy)==1);
        wm_invalidate();
        assert(gui_frame(stamp)==1 && !memcmp(copy,pixels,total));
    }
    u->video.pixels=saved;u->video.w=fw;u->video.h=fh;
    u->fillscreen=u->stats=u->paused=0;
    wm_set_fullscreen(0);
    assert(gui_video_scanout(now(),copy)<0 && gui_frame(now())==1);
    free(movie);
    puts("PASS: 12 native fullscreen frames, bars, controls and shadow recovery");
    free(copy);
}
static const WBox *find_action(const char *caption)
{
    for(int i=0;i<u->doc.nboxes;i++) {
        const WBox *b=u->doc.boxes+i;
        if(b->type==BOX_ACTION && !strcmp(b->text,caption)) return b;
    }
    fprintf(stderr,"missing button %s, message=%s\n",caption,u->message);
    abort();
}
static void press(const char *caption)
{
    const WBox *b=find_action(caption);
    click(b->x+b->w/2,b->y+W_BAR+b->h/2-u->scroll);
}
static void scripted(const char *url)
{
    enter(url);
    for(int i=0;i<80 && (u->loading || !u->script.wire || u->script.busy);i++) step(50);
    step(150);
    printf("DOM %s, script process=%d state=%s\n",u->doc.title,u->script.pid,u->message);
    assert(u->script.wire && !u->script.wire->exceptions && !u->player.mem);
    snap("wave-studio");
    press("Play");step(730);
    assert(u->playing==0 && !u->paused && u->video.pixels && u->time_ms>120);
    assert(find_action("Pause"));
    assert(u->doc.assets[0].caption_on && u->subtitles.count==3);
    snap("wave-interactive");
    key('c',0);step(50);assert(!u->doc.assets[0].caption_on);
    const WBox *b=wave_media_box(&u->doc,0);
    assert(b);
    click(b->x+b->w-28,b->y+W_BAR+23-u->scroll);
    step(70);assert(u->doc.assets[0].caption_on);
    press("Pause");step(150);assert(u->paused);
    WAsset *video=&u->doc.assets[0];
    assert(video->ntracks==2 && video->current_track==0);
    key('v',0);
    for(int j=0;j<70 && u->subtitles.count<1;j++) step(40);
    assert(video->current_track==1 && u->subtitles.count==3);
    assert(strstr(u->subtitles.cues[0].text,"左声道"));
    snap("wave-chinese-subtitles");
    key(']',0);assert(video->caption_delay==100);
    key('[',0);key('[',0);assert(video->caption_delay==-100);
    key('\\',0);assert(video->caption_delay==0);
    key('v',0);
    for(int j=0;j<70 && u->subtitles.count<1;j++) step(40);
    assert(!video->current_track && u->subtitles.count==3);
    assert(strstr(u->subtitles.cues[0].text,"Left"));
    puts("PASS: paused track switch, subtitle timing and reset");
    press("Jump to 3s");step(300);
    printf("JS seek time=%d volume=%d\n",u->time_ms,u->volume);
    assert(!u->paused && u->time_ms>=2850 && u->time_ms<3900);
    press("Mute");step(140);assert(!u->volume);
    press("Unmute");step(140);assert(u->volume==80);
    step(3000);assert(u->finished && !u->failed);
    assert(find_action("Replay") && !u->script.wire->exceptions);
    snap("wave-replay");
    enter("wave:home");step(80);
    assert(!u->script.wire && !u->script.pid && !u->subtitles.count && !u->captions.mem);
}
static void field_notes(void)
{
    enter("file:///usr/share/hmh/wave/field.html");
    for(int t=0;t<100;t++) {
        step(40);
        if(!u->loading && u->script.wire && !u->script.busy && u->images[0].frame.pixels) break;
    }
    snap("wave-notes");
    assert(u->script.wire && !u->script.wire->exceptions);
    assert(u->doc.vector_bytes && u->images[0].frame.pixels);
    printf("Inline SVG %zu bytes, external %dx%d\n",u->doc.vector_bytes,
           u->images[0].frame.w,u->images[0].frame.h);
    press("中文");step(150);assert(find_action("English"));
    snap("wave-notes-zh");
    resize_to(640,480);step(150);snap("wave-notes-small");
    assert(u->doc.height>u->height && !u->doc.truncated);
    resize_to(1280,800);step(180);snap("wave-notes-wide");
    press("English");step(150);assert(find_action("中文"));
    enter("wave:home");step(120);
}
static void web_page(const char *url)
{
    enter(url);
    for(int t=0;t<100 && strcmp(u->doc.title,"Passed");t++) step(60);
    printf("Web title %s, JS requests %d exceptions %d notice %s\n",u->doc.title,
           u->script.requests,u->script.wire?u->script.wire->exceptions:-1,u->message);
    snap("wave-web");
    assert(!strcmp(u->doc.title,"Passed") && u->script.wire && !u->script.wire->exceptions);
    assert(u->doc.nassets==1 && u->doc.assets[0].alternatives==1);
    key(' ',0);
    for(int t=0;t<80 && (!u->video.pixels || !u->subtitles.count);t++) step(50);
    assert(u->playing==0 && !u->failed && u->source==1 && u->video.pixels);
    assert(u->subtitles.count==3);
    assert(u->video.format==WF_YUV601 || u->video.format==WF_YUV709);
    step(750);
    snap("wave-fallback");
    for(int i=0;i<u->doc.nboxes;i++) {
        const WBox *b=u->doc.boxes+i;
        if(b->type==BOX_FIELD) {
            click(b->x+8,b->y+W_BAR+6-u->scroll);
            break;
        }
    }
    assert(u->field>=0);
    for(const char *p="hello & world";*p;p++) key(*p,0);
    key(K_ENTER,0);
    for(int t=0;t<80 && u->loading;t++) step(50);
    assert(!u->script.wire && !u->player.mem && !strcmp(u->doc.title,"Received"));
    puts("PASS: same-origin fetch, redirect policy, JSON, promises, fallback video, form and cleanup");
}
static void canvas_audio(void)
{
    enter("file:///usr/share/hmh/wave/scope.html");
    for(int i=0;i<100 && (u->loading || !u->script.wire || u->script.busy);i++) step(50);
    step(180);
    WNode *node=NULL;
    for(int i=0;i<u->doc.nboxes;i++) {
        if(u->doc.boxes[i].type==BOX_VECTOR) node=u->doc.boxes[i].node;
    }
    snap("wave-scope");
    assert(node && u->script.wire && !u->script.wire->exceptions);
    const WaveFrame *f=wave_canvas_view(node);
    assert(f && f->w==448 && f->h==254 && f->pixels[0]==0xff102f3b);
    press("Listen");step(1200);
    printf("canvas player: %d / %d ms, %d errors, %s\n",u->time_ms,u->duration_ms,
           u->script.wire?u->script.wire->exceptions:-1,u->message);
    snap("wave-scope-run");
    assert(u->playing==0 && u->player.mem && u->time_ms>850 && !u->doc.truncated);
    assert(f->pixels[122*448+72]==0xff68efd0);
    press("Pause");step(300);
    assert(u->paused);
    press("Change colors");step(220);
    assert(f->pixels[0]==0xfffae7dd);
    press("Resume");step(1800);
    snap("wave-scope-day");
    assert(!u->paused && !u->doc.truncated);
    step(3700);
    assert(u->finished && u->script.wire && !u->script.wire->exceptions);
    assert(find_action("Replay"));
    snap("wave-scope-end");
    puts("PASS: Canvas 2D audio timeline, timer, pause, colors, resume and end");
}
static void tabs_list(void)
{
    WHit hits[8];
    int n=wave_toolbar(u,hits);
    for(int i=0;i<n;i++) if(hits[i].id==ACT_TABS) {
        click(hits[i].x+5,hits[i].y+6);step(80);assert(u->menu);
        return;
    }
    assert(0);
}
static void tabbed(void)
{
    step(220);
    assert(u->ntabs==1 && u->tab==0);
    key(K_F1,0);key('=',MOD_CTRL);step(120);key(K_END,0);step(80);
    int saved=u->scroll;
    assert(u->pos==1 && u->zoom==110);
    key('t',MOD_CTRL);assert(u->ntabs==2 && u->editing && !u->pos);
    enter("file:///usr/share/hmh/wave/field.html");step(550);
    assert(u->script.pid>0 && !u->loading);
    for(int i=0;i<u->doc.nboxes;i++) {
        WBox *b=u->doc.boxes+i;
        if(!b->href || !strstr(b->href,"ripple.mp4")) continue;
        Event ev={.type=EV_MOUSE_DOWN,.x=b->x+1,.y=W_BAR+b->y+1,.button=1,.mods=MOD_CTRL,.now_ms=now()};
        app_wave.event(&app_wave,&ev);
        break;
    }
    assert(u->ntabs==3 && u->tab==1 && !u->player.mem);
    tabs_list();snap("wave-tabs");
    WTabMenu m=wave_tab_menu(u);
    click(m.x+24,m.y+2*m.row+9);step(100);
    assert(u->tab==2 && !u->script.pid && !u->player.mem && u->doc.direct);
    key(' ',0);step(1100);
    int pos=u->time_ms;
    assert(u->player.mem && pos>250);
    key(K_TAB,MOD_CTRL);step(150);
    assert(!u->player.mem && !u->script.pid && u->tab==0 && u->zoom==110);
    assert(u->scroll==saved && u->pos==1 && !strcmp(u->url,"wave:help"));
    key(K_LEFT,MOD_ALT);assert(!u->pos && !strcmp(u->url,"wave:home"));
    key(K_TAB,MOD_CTRL|MOD_SHIFT);step(100);
    assert(u->tab==2 && !u->player.mem && u->tabs[2].resume==pos);
    key(' ',0);step(500);
    assert(u->player.mem && u->time_ms>pos);
    key('w',MOD_CTRL);step(500);assert(u->tab==1 && u->script.pid>0 && u->ntabs==2);
    tabs_list();m=wave_tab_menu(u);
    click(m.x+m.width-16,m.y+9);assert(u->tab==0 && u->ntabs==1);
    for(int i=0;i<9;i++) key('t',MOD_CTRL);
    assert(u->ntabs==8 && u->tab==7);
    key('1',MOD_CTRL);assert(!u->tab);
    key('9',MOD_CTRL);assert(u->tab==7);
    resize_to(640,480);step(120);tabs_list();snap("wave-tabs-small");
    key(K_ESC,0);assert(!u->menu);
    for(int i=0;i<7;i++) key('w',MOD_CTRL);
    assert(u->tab==0 && u->ntabs==1 && u->script.pid==0);
    key('w',MOD_CTRL);
    assert(!app_wave.state);
    puts("PASS: tab sleep, history, close, media resume, keyboard and pointer");
}

static void bookmarks(void)
{
    char directory[]="build/library-XXXXXX",path[160];
    assert(mkdtemp(directory));
    setenv("WAVE_TEST_LIBRARY",directory,1);
    wave_library_load(&u->library);
    assert(u->library.storage==1 && !u->library.count);
    step(500);
    enter("file:///usr/share/hmh/wave/field.html");
    step(500);
    assert(strstr(u->doc.title,"Field notes"));
    key('l',MOD_CTRL);key('x',MOD_CTRL);
    assert(!u->address[0] && strstr(u->clipboard,"field.html"));
    key('v',MOD_CTRL);assert(!strcmp(u->url,u->address));
    key(K_ESC,0);
    key('d',MOD_CTRL);
    assert(u->library.count==1 && wave_bookmark_index(&u->library,u->url)==0);
    enter("file:///usr/share/hmh/wave/channels.opus");
    step(220);
    WHit hits[8];
    int n=wave_toolbar(u,hits);
    for(int i=0;i<n;i++) if(hits[i].id==ACT_ADDRESS)
        click(hits[i].x+hits[i].w-19,27);
    assert(u->library.count==2);
    wave_library_load(&u->library);
    assert(u->library.count==2);
    const char *quoted="https://example.test/?a=4&v='k'<x>";
    assert(wave_bookmark_change(&u->library,-1,quoted,"A book & a <script> tag"));
    key('b',MOD_CTRL);step(160);
    assert(!strcmp(u->url,"wave:bookmarks") && !u->doc.scripted);
    assert(!u->doc.nsheets && !u->doc.nassets);
    int escaped=0;
    for(int i=0;i<u->doc.nboxes;i++)
        if(u->doc.boxes[i].href && !strcmp(u->doc.boxes[i].href,quoted)) escaped++;
    assert(escaped);
    press("Remove");step(125);
    assert(u->library.count==2 && wave_bookmark_index(&u->library,quoted)<0);
    snap("wave-library");
    WLibrary fresh={0};wave_library_load(&fresh);
    assert(fresh.count==2 && !strcmp(u->library.items[0].url,fresh.items[0].url));
    assert(!wave_bookmark_change(&fresh,-1,"file:///etc/passwd","Invalid"));
    snprintf(path,sizeof path,"%s/.hmh-wave-bookmarks",directory);
    assert(!unlink(path));
    assert(!symlink("../never",path));
    wave_library_load(&fresh);
    assert(fresh.storage<0 && !wave_bookmark_change(&fresh,-1,quoted,"test"));
    assert(!unlink(path));
    FILE *bad=fopen(path,"w");assert(bad);
    fputs("unknown file\n",bad);fclose(bad);
    wave_library_load(&fresh);assert(fresh.storage<0);
    assert(!wave_bookmark_change(&fresh,-1,quoted,"new"));
    assert(!unlink(path) && !rmdir(directory));
    unsetenv("WAVE_TEST_LIBRARY");
    wave_library_load(&fresh);assert(!fresh.storage);
    assert(wave_bookmark_change(&fresh,-1,quoted,"Session"));
    enter("wave:help");step(250);
    int idx=-1;
    for(int i=0;i<u->doc.nboxes;i++)
        if(u->doc.boxes[i].type==BOX_DISCLOSURE) idx=i;
    assert(idx>=0);
    WNode *section=u->doc.boxes[idx].node;
    int closed=u->doc.height;
    u->focus_idx=idx;key(K_ENTER,0);step(180);
    assert(wave_has(section,"open") && u->doc.height>closed);
    key(' ',0);step(180);
    assert(!wave_has(section,"open") && u->doc.height==closed);
    puts("PASS: clipboard, details disclosure and keyboard activation");
    puts("PASS: explicit bookmarks, escaped titles and URLs, reload, removal, symlink and unknown file protection");
}
int main(int argc,char **argv)
{
    setbuf(stdout,NULL);
    t0=clock_ms();
    resize_to(1024,768);
    set_lang(LANG_EN);
    assert(app_find("wave")==&app_wave && app_find("web")==&app_wave);
    wm_open("wave");
    u=app_wave.state;
    assert(u && gui_web_active());
    if(argc==1 || !strcmp(argv[1],"--preview")) {
        preview();
        if(argc==1) exercise();
    } else if(!strcmp(argv[1],"--profile") && argc==3) {
        enter(argv[2]);step(350);
        key('i',0);step(1100);snap("wave-counters");
        printf("frame format=%d payload=%zu bytes vs %zu bytes packed\n",
            u->video.format,wave_payload(u->video.w,u->video.h,u->video.format),
            wave_payload(u->video.w,u->video.h,WF_BGRA));
        printf("inline %dx%d -> %dx%d\n",u->srcw,u->srch,u->video.w,u->video.h);
        key('f',0);step(1500);snap("wave-full-hd");
        key(K_ESC,0);step(3500);snap("wave-counted");
        printf("decoded=%d taken=%d painted=%d skipped=%d fps_x10=%d audio=%d\n",
               u->frames_decoded,u->frames_presented,u->painted,u->frames_skipped,u->rate_x10,u->samples);
        assert(u->finished && !u->failed && u->frames_decoded>=170 && u->painted>100);
    } else if(!strcmp(argv[1],"--tempo")) {
        const WBox *b=wave_media_box(&u->doc,0);
        assert(b);
        WControls k=wave_controls(b->x,b->y+W_BAR,b->w,b->h,1);
        assert(k.speed_x>0 && wave_control_at(k,k.speed_x,k.mid)==ACT_SPEED);
        click(k.speed_x,k.mid);
        assert(u->doc.assets[0].speed==125 && !u->player.mem);
        key('=',0);key(' ',0);step(750);
        assert(u->player.mem && u->player.mem->speed==150 && u->time_ms>500);
        int pos=u->time_ms;
        step(600);
        assert(u->time_ms-pos>650 && u->time_ms-pos<1350);
        snap("wave-speed");
        key(' ',0);step(100);
        key('-',0);key('-',0);key('-',0);
        assert(u->paused && u->player.mem->speed==75);
        click(k.rail+(k.rail_end-k.rail)/2,k.mid);step(260);
        assert(u->paused && u->time_ms>2740 && u->time_ms<3250);
        key(' ',0);step(700);
        assert(u->time_ms>3250 && u->time_ms<4000);
        key('0',0);step(200);
        assert(u->player.mem && u->player.mem->speed==100);
        key('=',0);key('=',0);key('=',0);key('=',0);
        step(1700);
        assert(u->finished && !u->failed);
        puts("PASS: video speed control, live changes, pause, seek, reset and end");
    } else if(!strcmp(argv[1],"--sidecar")) {
        enter("file:///usr/share/hmh/wave/ripple.mp4#play");
        for(int j=0;j<70 && (!u->video.pixels || u->subtitles.count<1);j++) step(40);
        assert(u->video.pixels && u->subtitles.count==3 && u->doc.assets[0].ntracks==1);
        assert(!strcmp(u->doc.assets[0].track,"file:///usr/share/hmh/wave/ripple.srt"));
        assert(strstr(u->subtitles.cues[0].text,"左声道"));
        key('c',0);assert(!u->doc.assets[0].caption_on);
        puts("PASS: direct local MP4 with a matching SubRip sidecar");
    } else if(!strcmp(argv[1],"--bookmarks")) {
        bookmarks();
    } else if(!strcmp(argv[1],"--scope")) {
        canvas_audio();
    } else if(!strcmp(argv[1],"--tabs")) {
        tabbed();
    } else if(!strcmp(argv[1],"--notes")) {
        field_notes();
    } else if(!strcmp(argv[1],"--web") && argc==3) {
        web_page(argv[2]);
    } else if(!strcmp(argv[1],"--paint")) {
        redraw_bench();
    } else if(!strcmp(argv[1],"--js")) {
        scripted(argc>2?argv[2]:"file:///usr/share/hmh/wave/studio.html");
    } else {
        for(int i=1;i<argc;i++) {
            enter(argv[i]);step(1000);
            for(int j=0;j<100 && (u->loading || u->css.mem || u->image.mem);j++) step(100);
            printf("%s: %s %s\n",u->url,u->doc.title,u->message);
            char buf[32];snprintf(buf,sizeof buf,"site-%d",i);
            snap(buf);
        }
    }
    wm_close_window();
    assert(!app_wave.state);
    free(pixels);
    puts("PASS: Wave UI");
    return 0;
}
