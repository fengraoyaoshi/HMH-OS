/* HMH Wave, a native, single-window HTML and media browser.
 * All network, file parsing by codecs and audio I/O run outside the WM. */
#define _GNU_SOURCE
#include "wave_ui.h"
#include <errno.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdio.h>
#include <unistd.h>
#include "wave_pages.inc"

extern App app_wave;
static int visible(WaveUI *u) {return w_max(1,u->height-W_BAR);}
static int max_scroll(WaveUI *u) {return w_max(0,u->doc.height-visible(u));}
static void scroll_to(WaveUI *u,int target)
{
    u->scroll=w_clamp(target,0,max_scroll(u));
    u->hover[0]=0;
    wm_invalidate();
}
static void message(WaveUI *u,const char *s)
{
    snprintf(u->message,sizeof u->message,"%s",s);
    u->notice_until=u->now+4200;
    wm_invalidate();
}
static void load_error(WaveUI *u,const char *s)
{
    u->loading=0;u->load_error=1;
    message(u,s);
}
static void expand(WaveUI *u,int on)
{
    if(!!on==u->fillscreen) return;
    if(on) {
        u->previous_fullscreen=wm_fullscreen();
        wm_set_fullscreen(1);
    } else wm_set_fullscreen(u->previous_fullscreen);
    u->fillscreen=!!on;
    u->last_input=u->now;
    u->drag=0;
    wm_invalidate();
}
static void stop_playback(WaveUI *u)
{
    wave_clear(&u->video);
    wave_stop(&u->player);
    wave_stop(&u->captions);
    wave_vtt_free(&u->subtitles);
    u->source=u->caption_requested=0;
    if(u->eco && u->playing>=0 && u->playing<u->doc.nassets) {
        WImage *poster=u->images+u->playing;
        if(!poster->frame.pixels && u->doc.assets[u->playing].poster)
            poster->tried=poster->failed=0;
    }
    u->playing=-1;
    u->frames_presented=u->frames_decoded=u->frames_skipped=0;
    u->painted=u->painted_id=u->rate_x10=u->rate_frames=u->srcw=u->srch=0;
    u->source_fps=u->samples=u->underruns=0;
    u->video_codec[0]=u->audio_codec[0]=0;
    u->rate_since=0;
    u->paused=u->failed=u->finished=0;
    u->tracks=u->time_ms=u->duration_ms=u->level=u->buffering=0;
    u->media_error[0]=0;
}
static void script_finish(WaveUI *u);
static void reset_page(WaveUI *u)
{
    script_finish(u);
    u->script.loaded=0;
    expand(u,0);
    stop_playback(u);
    wave_stop(&u->page);wave_stop(&u->image);wave_stop(&u->css);
    for(int i=0;i<WAVE_ASSETS;i++) wave_clear(&u->images[i].frame);
    memset(u->images,0,sizeof u->images);
    memset(u->fields,0,sizeof u->fields);
    wave_release(&u->doc);
    u->finding=u->find.total=u->find.index=0;
    u->css_idx=u->scroll=u->editing=u->loading=u->load_error=u->drag=0;
    u->image_idx=u->last_asset=u->field=u->focus_idx=-1;
    u->message[0]=u->hover[0]=0;
    u->notice_until=0;
}
/* Match the color conversion to the on-screen box when possible. A
 * fullscreen transition changes the next frame, without reopening media. */
static void request_video_size(WaveUI *u)
{
    if(!u->player.mem || u->playing<0) return;
    int w=u->width,h=u->height;
    if(!u->fillscreen) {
        const WBox *b=wave_media_box(&u->doc,u->playing);
        if(!b) return;
        w=b->w;h=b->h-46;
    }
    if(w>=96 && h>=54)
        u->player.mem->viewport=(w_min(w,WAVE_W)<<16)|w_min(h,WAVE_H);
}
static void play_source(WaveUI *u,int idx,int start_ms,int source)
{
    if(idx<0 || idx>=u->doc.nassets) return;
    WAsset *a=&u->doc.assets[idx];
    if(a->kind!=W_AUDIO && a->kind!=W_VIDEO) return;
    stop_playback(u);
    u->playing=u->last_asset=idx;
    u->script.active=-1;
    if(!a->src) {
        u->failed=1;
        snprintf(u->media_error,sizeof u->media_error,"Unsupported media address");
        return;
    }
    WTab *tab=u->tabs+u->tab;
    if(start_ms<0 && tab->resume && !strcmp(tab->media,a->src)) start_ms=tab->resume;
    tab->resume=0;u->waking=0;
    int w=w_clamp(wm_screen_width(),640,u->eco?1280:WAVE_W);
    int h=w_clamp(wm_screen_height(),360,u->eco?720:WAVE_H);
    do {
        u->source=source;
        const char *url=source?a->fallback[source-1]:a->src;
        int gain=wave_has(a->node,"muted")?0:u->volume;
        if(wave_start_output(&u->player,url,a->kind,w,h,gain,start_ms,u->preferred_output,a->speed,u->media_error)) {
            u->volume=gain;
            request_video_size(u);
            u->media_error[0]=0;
            wm_invalidate();
            return;
        }
    } while(++source<=a->alternatives);
    u->failed=1;
    wm_invalidate();
}
static void play(WaveUI *u,int idx,int start_ms)
{
    play_source(u,idx,start_ms,0);
}
static void toggle_play(WaveUI *u,int idx)
{
    if(idx<0) {
        for(int i=0;i<u->doc.nassets;i++) {
            if(u->doc.assets[i].kind!=W_IMAGE && wave_media_box(&u->doc,i)) {idx=i;break;}
        }
    }
    if(idx<0) return;
    if(u->playing!=idx || !u->player.mem || u->finished || u->failed) play(u,idx,-1);
    else {
        u->paused=!u->paused;
        u->rate_since=0;
        u->player.mem->pause=u->paused;
        u->last_input=u->now;
        wm_invalidate();
    }
}
static void seek_to(WaveUI *u,int ms)
{
    if(u->playing<0 || u->duration_ms<=0) return;
    if(!(u->tracks&WT_SEEK)) {message(u,"Seeking is unavailable for this stream");return;}
    int target=w_clamp(ms,0,w_max(0,u->duration_ms-80));
    if(u->finished || !u->player.mem) play(u,u->playing,target);
    else {
        WaveShared *m=u->player.mem;
        wave_retain(&u->video);
        wave_seek(m,target);
        u->time_ms=target;
    }
    wm_invalidate();
}
static void volume(WaveUI *u,int next)
{
    u->volume=w_clamp(next,0,100);
    if(u->volume) u->unmute=u->volume;
    if(u->player.mem) u->player.mem->volume=u->volume;
    wm_invalidate();
}
static void set_speed(WaveUI *u,int idx,int value,int notify)
{
    if(idx<0 || idx>=u->doc.nassets || u->doc.assets[idx].kind==W_IMAGE) return;
    int speed=w_clamp(value,50,200);
    if(speed%25) return;
    u->doc.assets[idx].speed=speed;
    if(idx==u->playing && u->player.mem) u->player.mem->speed=speed;
    if(notify) {
        char note[80];
        snprintf(note,sizeof note,lang()==LANG_ZH?"播放速度  %d.%02d×":"Playback speed  %d.%02dx",
                 speed/100,speed%100);
        message(u,note);
    }
    wm_invalidate();
}
static void player_tick(WaveUI *u)
{
    WaveShared *m=u->player.mem;
    if(!m) return;
    request_video_size(u);
    int stage=wave_stage(&u->player);
    int taken=wave_borrow(&u->player,&u->video);
    int ms=w_clamp(m->time_ms,0,1073741823),length=w_clamp(m->duration_ms,0,1073741823);
    int tracks=m->tracks,level=w_clamp(m->level,0,32768);
    int output=m->output_request;
    if(output==2) {
        char label[148];
        int id=w_clamp(m->route,1,65536)-1;
        u->preferred_output=id+1;
        snprintf(label,sizeof label,"ALSA %d.%d   /   %.63s",id/256,id%256,m->output_name);
        message(u,label);
        m->output_request=0;
    } else if(output==3) {
        message(u,lang()==LANG_ZH?"没有其他可用的音频输出":"No other available audio output");
        m->output_request=0;
    }
    if(taken<0) {
        u->failed=1;
        snprintf(u->media_error,sizeof u->media_error,"Not enough memory for video");
    }
    u->frames_decoded=m->decoded;
    u->frames_skipped=m->skipped;
    u->samples=m->samples;u->underruns=m->underruns;
    if(tracks && !u->tracks) {
        u->srcw=w_clamp(m->input_w,0,8192);u->srch=w_clamp(m->input_h,0,8192);
        snprintf(u->video_codec,sizeof u->video_codec,"%.23s",m->video_codec);
        snprintf(u->audio_codec,sizeof u->audio_codec,"%.23s",m->audio_codec);
        u->source_fps=w_clamp(m->source_fps_x100,0,100000);
    }
    if(taken>0) {
        if(u->eco && !u->frames_presented) {
            /* Do not retain the poster behind a decoded frame. It can arrive
             * late over HTTP, so cancel an in-flight request as well. */
            if(u->image_idx==u->playing) {
                wave_stop(&u->image);
                u->image_idx=-1;
            }
            wave_clear(&u->images[u->playing].frame);
        }
        u->frames_presented++;
        u->srcw=w_clamp(m->input_w,0,8192);u->srch=w_clamp(m->input_h,0,8192);
        WAsset *a=&u->doc.assets[u->playing];
        if(a->w!=u->video.w || a->h!=u->video.h) {
            a->w=u->video.w;a->h=u->video.h;u->invalid_layout=1;
        }
    }
    if(taken || stage>=WS_DONE || u->tracks!=tracks || u->duration_ms!=length ||
       u->buffering!=m->buffering || ms/100!=u->time_ms/100 ||
       (abs(level-u->level)>800 && u->now-u->last_change>=60)) {
        if(u->drag!=ACT_SEEK) u->time_ms=ms;
        u->duration_ms=length;
        u->tracks=tracks;
        u->level=level;
        u->buffering=m->buffering;
        u->last_change=u->now;
        if(u->invalid_layout || u->fillscreen || stage>=WS_DONE || u->failed) wm_invalidate();
        else wm_media_changed();
    }
    WAsset *asset=&u->doc.assets[u->playing];
    if(stage==WS_FAILED && !u->frames_presented && !m->samples &&
       u->source<asset->alternatives) {
        play_source(u,u->playing,-1,u->source+1);
        return;
    }
    if(stage==WS_DONE && asset->loop && (u->frames_presented || m->samples)) {
        play_source(u,u->playing,-1,u->source);
        return;
    }
    if(stage==WS_FAILED) {
        snprintf(u->media_error,sizeof u->media_error,"%.*s",191,m->error);
        u->failed=1;
    }
    if(stage>=WS_DONE || u->failed) {
        wave_retain(&u->video);
        wave_stop(&u->player);
        u->finished=!u->failed;
        u->paused=0;u->level=0;
    }
}
void wave_viewport(WaveUI *u)
{
    int w=wm_client_width(),h=wm_client_height();
    if(w!=u->width || h!=u->height) {
        u->width=w;u->height=h;u->invalid_layout=1;
    }
    if(!u->doc.root || !u->invalid_layout || u->fillscreen) return;
    u->invalid_layout=0;
    int last_y=u->scroll;
    WNode *focus=NULL,*pin=NULL;
    int focus_type=-1;
    if(u->focus_idx>=0 && u->focus_idx<u->doc.nboxes) {
        const WBox *b=u->doc.boxes+u->focus_idx;
        focus=b->node;focus_type=b->type;
    }
    int offset=0;
    if(u->scroll>0 && u->restore_scroll<0) {
        for(int i=0;i<u->doc.nboxes;i++) {
            const WBox *b=u->doc.boxes+i;
            if(b->y>=last_y && b->node && b->node->y>=0) {
                pin=b->node;offset=pin->y-last_y;break;
            }
        }
    }
    u->doc.view_height=visible(u);
    wave_layout(&u->doc,w,u->zoom);
    if(u->finding) wave_find(&u->find,&u->doc);
    if(u->restore_scroll>=0) {
        last_y=u->restore_scroll;
        u->restore_scroll=-1;
    } else if(pin) last_y=pin->y-offset;
    u->scroll=w_clamp(last_y,0,max_scroll(u));
    u->focus_idx=-1;
    if(focus) for(int i=0;i<u->doc.nboxes;i++) {
        const WBox *b=u->doc.boxes+i;
        if(b->node==focus && b->type==focus_type) {
            u->focus_idx=i;break;
        }
    }
}
static void fragment(WaveUI *u)
{
    const char *hash=strchr(u->url,'#');
    if(!hash) return;
    char id[WAVE_URL];
    if(wave_decode_path(id,sizeof id,hash+1)) scroll_to(u,wave_anchor(&u->doc,id));
}
static void ready(WaveUI *u)
{
    u->loading=0;u->load_error=0;
    u->invalid_layout=1;
    wave_viewport(u);
    if(!u->scroll) fragment(u);
    if(u->doc.truncated) message(u,"Page partially shown. Wave reached a document limit.");
    wm_invalidate();
}
static int builtin(WaveUI *u)
{
    if(!strncmp(u->url,"wave:bookmarks",14)) return wave_library_page(u);
    int home=!strncmp(u->url,"wave:home",9),zh=lang()==LANG_ZH;
    const char *style=home?home_style:help_style;
    const char *body=home?(zh?home_zh:home_en):(zh?help_zh:help_en);
    char *html=malloc(strlen(style)+strlen(body)+1);
    if(!html) return 0;
    strcpy(html,style);strcat(html,body);
    int ok=wave_parse(&u->doc,u->url,html,0);
    free(html);
    return ok;
}
/* Only probe sidecars for a direct local video. No sibling requests on
 * the network or subresource probes on behalf of a page. */
static void local_subtitles(WaveUI *u)
{
    if(wave_origin(u->url)!=W_LOCAL || !u->doc.nassets) return;
    WAsset *a=&u->doc.assets[0];
    size_t n=strcspn(u->url,"?#");
    const char *end=u->url+n;
    while(end>u->url && end[-1]!='.' && end[-1]!='/') --end;
    if(end<=u->url || end[-1]!='.' || (size_t)(end-u->url)+4>WAVE_URL) return;
    char path[WAVE_URL];
    memcpy(path,u->url,(size_t)(end-u->url));
    for(int i=0;i<2;i++) {
        memcpy(path+(end-u->url),i?"srt":"vtt",4);
        if(!wave_local_file(path)) continue;
        const char *track=wave_string(&u->doc,path,strlen(path));
        if(!track) break;
        a->labels[a->ntracks]=i?"SRT":"WebVTT";
        a->tracks[a->ntracks++]=track;
        if(!a->track) {a->track=track;a->caption_on=1;}
    }
}
static void direct(WaveUI *u,int kind)
{
    if(!wave_direct(&u->doc,u->url,kind)) {load_error(u,"Cannot display this file");return;}
    if(kind==W_VIDEO) local_subtitles(u);
    ready(u);
    if(kind!=W_IMAGE && !u->waking) play(u,0,-1);
}
static void update_location(WaveUI *u,const char *url)
{
    strcpy(u->url,url);
    if(!u->editing) strcpy(u->address,url);
    if(u->pos>=0) strcpy(u->history[u->pos].url,url);
}
static void load_page(WaveUI *u,const char *url,int scroll,int force)
{
    char copy[WAVE_URL];
    int origin=wave_origin(url);
    if(!origin) {message(u,"Invalid or blocked URL");return;}
    strcpy(copy,url);
    u->editing=0;u->field=-1;
    if(!force && u->doc.root && !u->load_error && wave_same_page(copy,u->url)) {
        update_location(u,copy);
        if(scroll>0 || !strchr(copy,'#')) scroll_to(u,scroll);
        else fragment(u);
        return;
    }
    reset_page(u);
    u->menu=0;
    u->waking=force==2;
    if(!u->waking) u->tabs[u->tab].resume=0;
    update_location(u,copy);
    u->restore_scroll=scroll;
    int kind=wave_kind(copy);
    if(origin==W_BUILTIN) {
        if(builtin(u)) ready(u); else load_error(u,"Unable to open this page");
    } else if(kind!=W_PAGE) direct(u,kind);
    else {
        char err[192]={0};
        if(wave_start(&u->page,copy,W_PAGE,0,0,0,-1,0,err)) u->loading=1;
        else load_error(u,err);
    }
    wm_invalidate();
}
static void navigate(WaveUI *u,const char *url)
{
    if(!wave_origin(url)) {message(u,"Blocked or unsupported address");return;}
    char copy[WAVE_URL];
    strcpy(copy,url);
    if(u->pos>=0) {
        u->history[u->pos].scroll=u->scroll;
        if(!strcmp(copy,u->url)) {load_page(u,copy,u->scroll,1);return;}
    }
    if(u->pos==W_HISTORY-1) {
        memmove(u->history,u->history+1,sizeof(Visit)*(W_HISTORY-1));u->pos--;
    }
    u->pos++;u->count=u->pos+1;
    u->history[u->pos].scroll=0;
    load_page(u,copy,0,0);
}
static void history(WaveUI *u,int delta)
{
    int next=u->pos+delta;
    if(next<0 || next>=u->count) return;
    u->history[u->pos].scroll=u->scroll;
    u->pos=next;
    load_page(u,u->history[next].url,u->history[next].scroll,0);
}
static char *copy_document(WaveShared *m)
{
    int len=m->doc_size;
    if(len<0 || len>WAVE_DOCUMENT) return NULL;
    char *html=malloc((size_t)len+1);
    if(html) {memcpy(html,m->data.html,len);html[len]=0;}
    return html;
}
static void page_tick(WaveUI *u)
{
    WaveShared *m=u->page.mem;
    if(!m) return;
    int status=wave_stage(&u->page);
    if(status<WS_DONE) return;
    char final[WAVE_URL];
    snprintf(final,sizeof final,"%.*s",WAVE_URL-1,m->final_url);
    if(status==WS_FAILED) {
        char error[192];
        snprintf(error,sizeof error,"%.*s",191,m->error);
        load_error(u,error);
    } else if(!wave_origin(final) || (wave_origin(u->url)>=W_HTTP && wave_origin(final)<W_HTTP))
        load_error(u,"Blocked redirect");
    else {
        update_location(u,final);
        int kind=m->result;
        if(kind!=W_PAGE) direct(u,kind);
        else {
            char *html=copy_document(m);
            if(html && wave_parse(&u->doc,u->url,html,(m->tracks&WT_TEXT)!=0)) ready(u);
            else load_error(u,"Cannot parse document");
            free(html);
        }
    }
    wave_stop(&u->page);
}

#include "wave_events.inc"

static void toggle_captions(WaveUI *u,int idx)
{
    if(idx<0 || idx>=u->doc.nassets || !u->doc.assets[idx].track) {
        message(u,"No caption track on this video");
        return;
    }
    WAsset *asset=&u->doc.assets[idx];
    asset->caption_on=!asset->caption_on;
    if(idx==u->playing && !u->subtitles.count && !u->captions.mem) u->caption_requested=0;
    wm_invalidate();
}
static void change_captions(WaveUI *u,int key)
{
    if(u->playing<0 || u->playing>=u->doc.nassets) return;
    WAsset *a=u->doc.assets+u->playing;
    if(!a->ntracks) {message(u,"No caption track on this video");return;}
    char note[160];
    if(key=='v') {
        wave_stop(&u->captions);
        wave_vtt_free(&u->subtitles);
        u->caption_requested=0;
        int index=a->current_track=(a->current_track+1)%a->ntracks;
        a->track=a->tracks[index];
        a->caption_delay=0;
        snprintf(note,sizeof note,"CC  %d / %d   %.96s",index+1,a->ntracks,a->labels[index]);
    } else {
        a->caption_delay=key=='\\'?0:w_clamp(a->caption_delay+(key==']'?100:-100),-10000,10000);
        snprintf(note,sizeof note,"CC  %+d ms",a->caption_delay);
    }
    a->caption_on=1;
    message(u,note);
}
static int caption_file(WVtt *out,const char *url,const char *data,size_t len)
{
    size_t n=strcspn(url,"?#");
    if(n>=4 && !strncasecmp(url+n-4,".srt",4)) return wave_srt_load(out,data,len);
    return wave_vtt_load(out,data,len);
}
static void captions_tick(WaveUI *u)
{
    if(u->playing<0 || u->failed) {wave_stop(&u->captions);return;}
    WAsset *asset=&u->doc.assets[u->playing];
    if(!asset->track || !asset->caption_on) {
        if(u->captions.mem) {wave_stop(&u->captions);u->caption_requested=0;}
        return;
    }
    if(!u->caption_requested) {
        u->caption_requested=1;
        char err[192];
        if(!wave_same_origin(u->url,asset->track) ||
           !wave_text_job(&u->captions,asset->track,0,err)) {
            message(u,"Unable to load a same-origin caption track");
            return;
        }
    }
    WaveShared *m=u->captions.mem;
    if(!m) return;
    int stage=wave_stage(&u->captions);
    if(stage<WS_DONE) return;
    char final[WAVE_URL];
    snprintf(final,sizeof final,"%.*s",WAVE_URL-1,m->final_url);
    int size=m->doc_size;
    if(stage!=WS_DONE || m->result!=W_PAGE || !wave_same_origin(u->url,final) ||
       size<=0 || size>WV_MAX_BYTES || !caption_file(&u->subtitles,asset->track,m->data.html,(size_t)size))
        message(u,"Cannot read subtitle track");
    wave_stop(&u->captions);
    wm_invalidate();
}
static void styles_tick(WaveUI *u)
{
    if(u->css.mem) {
        int stage=wave_stage(&u->css);
        if(stage<WS_DONE) return;
        if(stage==WS_DONE && u->css.mem->result==W_PAGE) {
            char *css=copy_document(u->css.mem);
            if(css) {wave_stylesheet(&u->doc,css,strlen(css));free(css);}
            u->invalid_layout=1;
            wm_invalidate();
        }
        wave_stop(&u->css);
    }
    while(u->css_idx<u->doc.nsheets) {
        char err[192];
        const char *url=u->doc.sheets[u->css_idx++];
        if(wave_start(&u->css,url,W_PAGE,0,0,0,-1,0,err)) break;
    }
}
static int image_visible(WaveUI *u,int i,int extra)
{
    const WBox *b=wave_media_box(&u->doc,i);
    return b && b->y+b->h>u->scroll-extra && b->y<u->scroll+visible(u)+extra;
}
static size_t image_bytes(const WaveFrame *f) {return (size_t)f->w*f->h*4;}
static int room(WaveUI *u,size_t bytes)
{
    for(int i=0;i<u->doc.nassets;i++) bytes+=image_bytes(&u->images[i].frame);
    while(bytes>(u->eco?4*1024*1024:W_IMG_BUDGET)) {
        int idx=-1;
        for(int i=0;i<u->doc.nassets;i++) {
            if(!u->images[i].frame.pixels || image_visible(u,i,0)) continue;
            if(idx<0 || u->images[i].last<u->images[idx].last) idx=i;
        }
        if(idx<0) return 0;
        bytes-=image_bytes(&u->images[idx].frame);
        wave_clear(&u->images[idx].frame);
        u->images[idx].tried=0;
    }
    return 1;
}
static void images_tick(WaveUI *u)
{
    if(u->fillscreen) return;
    WaveShared *m=u->image.mem;
    if(m) {
        int idx=u->image_idx;
        int stage=wave_stage(&u->image);
        if(stage<WS_DONE) {
            if(image_visible(u,idx,420)) return;
            wave_stop(&u->image);
            u->images[idx].tried=0;
        } else {
            WImage *im=u->images+idx;
            WAsset *a=u->doc.assets+idx;
            if(stage==WS_DONE && m->w>0 && m->w<=WAVE_W && m->h>0 && m->h<=WAVE_H &&
               room(u,(size_t)m->w*m->h*4) && wave_take(&u->image,&im->frame)>0) {
                im->last=u->now;
                if(idx!=u->playing || !u->video.pixels) {
                    a->w=im->frame.w;a->h=im->frame.h;
                    u->invalid_layout=1;
                }
            } else if(a->kind==W_IMAGE && !im->fallback && a->src &&
                      im->candidate && strcmp(im->candidate,a->src)) {
                im->fallback=1;im->tried=0;
            } else im->failed=1;
            wave_stop(&u->image);
            wm_invalidate();
        }
        u->image_idx=-1;
    }
    if(u->invalid_layout) wave_viewport(u);
    for(int i=0;i<u->doc.nassets;i++) {
        WAsset *a=&u->doc.assets[i];
        WImage *im=&u->images[i];
        if(u->eco && i==u->playing && u->video.pixels) continue;
        if((im->tried && !a->picture) || !image_visible(u,i,72)) continue;
        const WBox *b=wave_media_box(&u->doc,i);
        int display_width=b?b->w:u->width;
        const char *candidate=a->kind==W_IMAGE?wave_picture(a,u->width,display_width):a->poster;
        if(candidate!=im->candidate) {
            /* Only upgrade a pending choice after reflow or viewport change.
             * A failed first source retries the ordinary src exactly once. */
            im->candidate=candidate;im->fallback=im->tried=im->failed=0;
        }
        if(im->tried) continue;
        const char *url=im->fallback?a->src:candidate;
        im->tried=1;
        if(!url) {im->failed=1;continue;}
        int w=w_clamp(display_width*(u->eco?1:2),256,u->eco?1024:1440);
        char err[192];
        if(wave_start(&u->image,url,W_IMAGE,w,u->eco?768:1080,0,-1,0,err)) {
            u->image_idx=i;break;
        }
        if(a->kind==W_IMAGE && !im->fallback && a->src && strcmp(url,a->src)) {
            im->fallback=1;
            if(wave_start(&u->image,a->src,W_IMAGE,w,u->eco?768:1080,0,-1,0,err)) {
                u->image_idx=i;break;
            }
        }
        im->failed=1;wm_invalidate();
    }
}
int wave_field(WaveUI *u,WNode *node)
{
    for(int i=0;i<W_FIELDS;i++) {
        if(u->fields[i].node==node) return i;
        if(!u->fields[i].node) {
            u->fields[i].node=node;
            snprintf(u->fields[i].value,sizeof u->fields[i].value,"%s",wave_attr(node,"value"));
            return i;
        }
    }
    return -1;
}
static WNode *form_of(WNode *n)
{
    while(n && !wave_tag(n,"form")) n=n->parent;
    return n;
}
static int append_query(char *url,const char *s)
{
    static const char hex[]="0123456789ABCDEF";
    size_t i=strlen(url);
    for(const unsigned char *p=(const unsigned char *)s;*p;p++) {
        if(i+3>=WAVE_URL) return 0;
        if(isalnum(*p) || strchr("-._~",*p)) url[i++]=(char)*p;
        else if(*p==' ') url[i++]='+';
        else {url[i++]='%';url[i++]=hex[*p>>4];url[i++]=hex[*p&15];}
    }
    url[i]=0;
    return 1;
}
static void submit_form(WaveUI *u,WNode *button)
{
    WNode *form=form_of(button);
    if(!form || (*wave_attr(form,"method") && strcasecmp(wave_attr(form,"method"),"get"))) {
        message(u,"Wave supports simple GET search forms only");return;
    }
    char url[WAVE_URL];
    if(!wave_resolve(url,u->doc.base,wave_attr(form,"action")) || wave_origin(url)<W_HTTP) {
        message(u,"Unsupported form address");return;
    }
    url[strcspn(url,"?#")]=0;
    int has=0;
    for(int i=0;i<u->doc.nboxes;i++) {
        WBox *b=u->doc.boxes+i;
        WNode *n=b->node;
        if((b->type!=BOX_FIELD && (b->type!=BOX_ACTION || n!=button)) ||
           form_of(n)!=form || wave_has(n,"disabled") || !*wave_attr(n,"name")) continue;
        int field=b->type==BOX_FIELD?wave_field(u,n):-1;
        const char *value=field<0?wave_attr(n,"value"):u->fields[field].value;
        if(strlen(url)+1>=WAVE_URL) goto long_query;
        strcat(url,has?"&":"?");has=1;
        if(!append_query(url,wave_attr(n,"name")) || strlen(url)+1>=WAVE_URL) goto long_query;
        strcat(url,"=");
        if(!append_query(url,value)) goto long_query;
    }
    navigate(u,url);
    return;
long_query:
    message(u,"Search address too long");
}
static void edit_address(WaveUI *u)
{
    if(u->fillscreen) expand(u,0);
    u->finding=0;u->editing=1;u->selected=1;u->field=-1;
    u->caret=(int)strlen(u->address);
    u->focus_idx=-1;
    wm_invalidate();
}
static void blur(WaveUI *u)
{
    if(u->field>=0) script_queue(u,u->fields[u->field].node,JS_CHANGE);
    u->finding=0;u->editing=0;u->selected=0;u->field=-1;
    strcpy(u->address,u->url);
}
#include "wave_tabs.inc"
static void find_jump(WaveUI *u,int direction)
{
    WFind *s=&u->find;
    if(!s->total) return;
    s->index=(s->index+direction+s->total)%s->total;
    const WBox *first=u->doc.boxes+s->match[s->index].first;
    const WBox *last=u->doc.boxes+s->match[s->index].last;
    if(first->y<u->scroll+8 || last->y+last->h>u->scroll+visible(u)-8)
        scroll_to(u,first->y-visible(u)/3);
    wm_invalidate();
}
static void find_open(WaveUI *u)
{
    blur(u);
    if(u->fillscreen) expand(u,0);
    u->finding=1;u->focus_idx=-1;
    u->selected=1;u->caret=(int)strlen(u->find.query);
    wave_find(&u->find,&u->doc);
    find_jump(u,0);
    wm_invalidate();
}
static int prev_byte(const char *s,int i)
{
    if(i>0) i--;
    while(i>0 && ((unsigned char)s[i]&0xc0)==0x80) --i;
    return i;
}
static int next_byte(const char *s,int i)
{
    if(s[i]) i++;
    while(((unsigned char)s[i]&0xc0)==0x80) ++i;
    return i;
}
static void edit_key(WaveUI *u,const Event *e)
{
    char *s=u->finding?u->find.query:u->editing?u->address:u->fields[u->field].value;
    int cap=u->finding?(int)sizeof u->find.query:u->editing?WAVE_URL:(int)sizeof u->fields[0].value;
    int len=(int)strlen(s);
    int k=e->key;
    if(k==K_ESC) {blur(u);return;}
    if(k==K_ENTER) {
        if(u->finding) {find_jump(u,(e->mods&MOD_SHIFT)?-1:1);return;}
        if(!u->editing) {submit_form(u,u->fields[u->field].node);return;}
        char url[WAVE_URL];
        if(wave_address(url,s)) navigate(u,url);
        else message(u,"Enter an HTTP(S) URL or a file path under /data/");
        return;
    }
    if(e->mods&MOD_CTRL) {
        int cmd=k>='A' && k<='Z'?k+32:k;
        if(cmd=='a') {u->selected=1;u->caret=len;return;}
        if(cmd=='c' || cmd=='x') {
            if(!u->selected) return;
            memcpy(u->clipboard,s,(size_t)len+1);
            if(cmd=='c') return;
            u->caret=u->selected=0;*s=0;
        } else if(cmd=='v') {
            int add=(int)strlen(u->clipboard);
            if(!add) return;
            int i=u->selected?0:w_clamp(u->caret,0,len);
            int tail=u->selected?0:len-i;
            if(i+add+tail>=cap) {
                message(u,lang()==LANG_ZH?"文字超出输入框的长度限制":"Text is too long for this field");
                return;
            }
            if(tail) memmove(s+i+add,s+i,(size_t)tail);
            memcpy(s+i,u->clipboard,(size_t)add);s[i+add+tail]=0;
            u->selected=0;u->caret=i+add;
        } else return;
        if(u->finding) {
            u->find.index=0;
            wave_find(&u->find,&u->doc);
            find_jump(u,0);
        }
        return;
    }
    if(k==K_HOME || k==K_END || k==K_LEFT || k==K_RIGHT) {
        if(k==K_HOME || (u->selected && k==K_LEFT)) u->caret=0;
        else if(k==K_END || u->selected) u->caret=len;
        else if(k==K_LEFT) u->caret=prev_byte(s,u->caret);
        else u->caret=next_byte(s,u->caret);
        u->selected=0;
        return;
    }
    if(e->mods&(MOD_CTRL|MOD_ALT)) return;
    if((k<32 || k>126) && k!=K_BACKSPACE && k!=K_DELETE) return;
    if(u->selected) {u->caret=len=0;*s=0;u->selected=0;}
    int i=u->caret;
    if(k==K_BACKSPACE && i>0) {
        int start=prev_byte(s,i);
        memmove(s+start,s+i,(size_t)len-i+1);u->caret=start;
    } else if(k==K_DELETE && i<len) {
        int end=next_byte(s,i);
        memmove(s+i,s+end,(size_t)len-end+1);
    } else if(k>=32 && k<=126 && len+1<cap) {
        memmove(s+i+1,s+i,(size_t)len-i+1);
        s[i]=(char)k;u->caret++;
    }
    if(u->finding) {
        u->find.index=0;
        wave_find(&u->find,&u->doc);
        find_jump(u,0);
    }
}

static void bookmark(WaveUI *u)
{
    if(wave_origin(u->url)==W_BUILTIN) {navigate(u,"wave:bookmarks");return;}
    int idx=wave_bookmark_index(&u->library,u->url),zh=lang()==LANG_ZH;
    if(idx<0 && u->library.count==W_BOOKMARKS) {
        message(u,zh?"收藏夹已满，按 Ctrl+B 管理":"Bookmark limit reached. Use Ctrl+B to manage.");
        return;
    }
    if(!wave_bookmark_change(&u->library,idx,u->url,u->doc.title)) {
        message(u,zh?"无法更新收藏夹，原文件未更改":"Could not update bookmarks. Original file preserved.");
    } else if(idx>=0) message(u,zh?"已移除收藏":"Bookmark removed");
    else if(!u->library.storage) message(u,zh?"临时收藏成功，关闭 Wave 后失效":"Saved until Wave closes. Ctrl+B opens bookmarks.");
    else message(u,zh?"已收藏，按 Ctrl+B 查看":"Bookmark saved. Ctrl+B opens bookmarks.");
}
static int toolbar_at(WaveUI *u,int x,int y)
{
    WHit hits[8];
    int n=wave_toolbar(u,hits);
    for(int i=0;i<n;i++) {
        WHit b=hits[i];
        if(x>=b.x && x<b.x+b.w && y>=b.y && y<b.y+b.h) {
            if(b.id==ACT_ADDRESS && b.w>=185 && !u->editing && x>=b.x+b.w-36)
                return ACT_BOOKMARK;
            return b.id;
        }
    }
    return ACT_NONE;
}
static void toolbar(WaveUI *u,int id)
{
    if(id==ACT_FIND) {find_open(u);return;}
    if(id==ACT_PREVIOUS || id==ACT_NEXT) {find_jump(u,id==ACT_NEXT?1:-1);return;}
    if(id!=ACT_ADDRESS) blur(u);
    switch(id) {
    case ACT_ADDRESS:edit_address(u);break;
    case ACT_BOOKMARK:bookmark(u);break;
    case ACT_TABS:u->menu=!u->menu;wm_invalidate();break;
    case ACT_HOME:navigate(u,"wave:home");break;
    case ACT_HELP:navigate(u,"wave:help");break;
    case ACT_BACK:history(u,-1);break;
    case ACT_FORWARD:history(u,1);break;
    case ACT_RELOAD:
        if(u->loading) {wave_stop(&u->page);load_error(u,"Loading stopped");}
        else load_page(u,u->url,u->scroll,1);
        break;
    }
}
static void drag_media(WaveUI *u,WControls k,int x,int id,int release)
{
    if(id==ACT_VOLUME && k.vol_len>0)
        volume(u,(x-k.vol_x)*100/k.vol_len);
    if(id==ACT_SEEK && u->duration_ms>0 && k.rail_end>k.rail) {
        int len=k.rail_end-k.rail;
        int pos=(int)((int64_t)w_clamp(x-k.rail,0,len)*u->duration_ms/len);
        if(release) seek_to(u,pos);
        else u->time_ms=pos;
    }
}
static void media_event(WaveUI *u,int idx,WControls k,int x,int y)
{
    if(idx<0 || idx>=u->doc.nassets) return;
    if(u->doc.assets[idx].track && k.w>=180 && x>=k.x+k.w-56 && y<k.y+45 && y>=k.y) {
        toggle_captions(u,idx);
        return;
    }
    int id=wave_control_at(k,x,y);
    if(id==ACT_SPEED) {
        int next=u->doc.assets[idx].speed+25;
        set_speed(u,idx,next>200?50:next,1);
    }
    else if(id==ACT_MUTE) volume(u,u->volume?0:u->unmute);
    else if(id==ACT_FULL) {
        if(idx!=u->playing) play(u,idx,-1);
        expand(u,!u->fillscreen);
    } else if(id==ACT_VOLUME || (id==ACT_SEEK && idx==u->playing && u->duration_ms>0)) {
        u->drag=id;u->drag_idx=idx;
        drag_media(u,k,x,id,0);
    } else toggle_play(u,idx);
}
static void activate(WaveUI *u,const WBox *b,int x,int y,int key)
{
    if(!b) return;
    if(b->type==BOX_DISCLOSURE) {
        if(wave_dom_setattr(&u->doc,b->node,"open",wave_has(b->node,"open")?"0":"1")) {
            u->invalid_layout=1;
            wm_invalidate();
        }
        return;
    }
    if(b->type==BOX_ACTION && !strncmp(u->url,"wave:bookmarks",14)) {
        int idx=atoi(wave_attr(b->node,"value"));
        if(idx>=0 && wave_bookmark_change(&u->library,idx,"",""))
            load_page(u,u->url,u->scroll,1);
        else message(u,lang()==LANG_ZH?"无法更新收藏夹":"Could not update bookmarks");
        return;
    }
    if(!wave_has(b->node,"disabled") && b->type!=BOX_FIELD &&
       script_queue(u,wave_listener(b->node,JS_CLICK),JS_CLICK)) return;
    if(b->type==BOX_FIELD && !wave_has(b->node,"disabled")) {
        u->field=wave_field(u,b->node);
        if(u->field>=0) {
            u->selected=1;
            u->caret=(int)strlen(u->fields[u->field].value);
        }
    } else if(b->type==BOX_ACTION && !wave_has(b->node,"disabled") &&
              strcasecmp(wave_attr(b->node,"type"),"button")) submit_form(u,b->node);
    else if(b->type==BOX_MEDIA && u->doc.assets[b->asset].kind!=W_IMAGE) {
        int video=u->doc.assets[b->asset].kind==W_VIDEO;
        int top=b->y+W_BAR-u->scroll;
        if(key) toggle_play(u,b->asset);
        else media_event(u,b->asset,wave_controls(b->x,top,b->w,b->h,video),x,y);
    } else if(b->href) navigate(u,b->href);
    else if(b->type==BOX_MEDIA) {
        const char *url=u->doc.assets[b->asset].src;
        if(url && strcmp(url,u->url)) navigate(u,url);
    }
}
static void focus_next(WaveUI *u,int backwards)
{
    int from=u->focus_idx;
    blur(u);
    for(int i=1;i<=u->doc.nboxes;i++) {
        int n=u->doc.nboxes;
        int idx=((from<0 && backwards?0:from)+(backwards?-i:i)+n)%n;
        WBox *b=u->doc.boxes+idx;
        if(!b->href && b->type<BOX_MEDIA && !wave_listener(b->node,JS_CLICK)) continue;
        if(b->href && idx>0 && u->doc.boxes[idx-1].href==b->href) continue;
        u->focus_idx=idx;
        if(b->y<u->scroll || b->y+b->h>u->scroll+visible(u))
            scroll_to(u,b->y-18);
        return;
    }
    edit_address(u);
}
static void keyboard(WaveUI *u,const Event *e)
{
    int k=e->key;
    int c=k>='A' && k<='Z'?k+32:k;
    if(u->menu) {
        u->menu=0;wm_invalidate();
        if(k==K_ESC) return;
    }
    if(e->mods&MOD_CTRL) {
        if(c=='b') {navigate(u,"wave:bookmarks");return;}
        if(c=='d') {bookmark(u);return;}
        if(c=='t') {tab_add(u,"wave:home",1);return;}
        if(c=='w') {tab_close(u,u->tab);return;}
        if(k==K_TAB) {
            tab_select(u,(u->tab+u->ntabs+((e->mods&MOD_SHIFT)?-1:1))%u->ntabs);
            return;
        }
        if(c>='1' && c<='8') {tab_select(u,c-'1');return;}
        if(c=='9') {tab_select(u,u->ntabs-1);return;}
    }
    if((e->mods&MOD_CTRL) && c=='f') {find_open(u);return;}
    if(k==K_F3 || ((e->mods&MOD_CTRL) && c=='g')) {
        if(!u->finding) find_open(u);
        else find_jump(u,(e->mods&MOD_SHIFT)?-1:1);
        return;
    }
    if((e->mods&MOD_CTRL) && c=='l') {edit_address(u);return;}
    if((e->mods&MOD_ALT) && (k==K_LEFT || k==K_RIGHT)) {
        history(u,k==K_LEFT?-1:1);return;
    }
    if(k==K_F5 || ((e->mods&MOD_CTRL) && c=='r')) {toolbar(u,ACT_RELOAD);return;}
    if(k==K_TAB) {focus_next(u,e->mods&MOD_SHIFT);return;}
    if(u->editing || u->finding || u->field>=0) {edit_key(u,e);return;}
    if(e->mods&MOD_CTRL) {
        if(c=='c') {
            snprintf(u->clipboard,sizeof u->clipboard,"%s",*u->hover?u->hover:u->url);
            message(u,lang()==LANG_ZH?"地址已复制到 Wave 剪贴板":"Address copied within Wave");
        } else if(c=='+' || c=='=' || c=='-' || c=='0') {
            u->zoom=c=='0'?100:w_clamp(u->zoom+(c=='-'?-10:10),60,200);
            u->invalid_layout=1;
        }
        return;
    }
    if(u->focus_idx>=0 && u->focus_idx<u->doc.nboxes &&
       (k==K_ENTER || (k==' ' && u->doc.boxes[u->focus_idx].type==BOX_DISCLOSURE))) {
        activate(u,&u->doc.boxes[u->focus_idx],0,0,1);return;
    }
    if(k==K_ESC) {
        if(u->fillscreen) expand(u,0);
        else if(u->loading) toolbar(u,ACT_RELOAD);
        else u->focus_idx=-1;
    } else if(k==K_F1) navigate(u,"wave:help");
    else if(c==' ' || c=='k') toggle_play(u,u->playing);
    else if(c=='i') {u->stats=!u->stats;wm_invalidate();}
    else if(c=='-' || c=='=' || c=='+' || c=='0') {
        int idx=u->playing;
        if(idx<0) for(int i=0;i<u->doc.nassets;i++) {
            if(u->doc.assets[i].kind!=W_IMAGE && wave_media_box(&u->doc,i)) {idx=i;break;}
        }
        if(idx>=0) set_speed(u,idx,c=='0'?100:u->doc.assets[idx].speed+(c=='-'?-25:25),1);
    }
    else if(c=='c') toggle_captions(u,u->playing);
    else if(c=='v' || c=='[' || c==']' || c=='\\') change_captions(u,c);
    else if(c=='a') {
        if(u->player.mem && (u->tracks&WT_OUTPUT)) u->player.mem->output_request=1;
        else message(u,lang()==LANG_ZH?"请先播放带声音的媒体":"Start audio playback first");
    }
    else if(c=='m') volume(u,u->volume?0:u->unmute);
    else if(c=='f' && u->playing>=0 && u->doc.assets[u->playing].kind==W_VIDEO)
        expand(u,!u->fillscreen);
    else if((k==K_LEFT || k==K_RIGHT) && u->playing>=0)
        seek_to(u,u->time_ms+(k==K_LEFT?-5000:5000));
    else if(k==K_UP || k==K_DOWN) {
        if(u->fillscreen || (e->mods&MOD_SHIFT)) volume(u,u->volume+(k==K_UP?5:-5));
        else scroll_to(u,u->scroll+(k==K_UP?-44:44));
    } else if(k==K_HOME) scroll_to(u,0);
    else if(k==K_END) scroll_to(u,max_scroll(u));
    else if(k==K_PGUP || k==K_PGDN) scroll_to(u,u->scroll+(k==K_PGUP?-1:1)*visible(u)*9/10);
    else if(k==K_BACKSPACE) history(u,-1);
}
static void pointer(WaveUI *u,const Event *e)
{
    int x=e->x,y=e->y;
    u->mx=x;u->my=y;
    if(u->menu) {
        if(e->type==EV_MOUSE_DOWN && e->button==1) tab_click(u,x,y);
        return;
    }
    if(u->drag && (e->type==EV_MOUSE_MOVE || e->type==EV_MOUSE_UP)) {
        if(u->drag==ACT_SCROLL) {
            int h=visible(u);
            int size=w_max(28,(int)((int64_t)h*h/u->doc.height));
            int pos=y-W_BAR-u->drag_idx;
            scroll_to(u,(int)((int64_t)pos*max_scroll(u)/w_max(1,h-size)));
        } else {
            const WBox *b=wave_media_box(&u->doc,u->drag_idx);
            if(b) {
                int video=u->doc.assets[u->drag_idx].kind==W_VIDEO;
                WControls k=u->fillscreen?wave_controls(0,0,u->width,u->height,1):
                    wave_controls(b->x,b->y+W_BAR-u->scroll,b->w,b->h,video);
                drag_media(u,k,x,u->drag,e->type==EV_MOUSE_UP);
            }
        }
        if(e->type==EV_MOUSE_UP) u->drag=0;
        return;
    }
    if(e->type==EV_WHEEL) {
        if(u->fillscreen) volume(u,u->volume-e->delta*4);
        else scroll_to(u,u->scroll+e->delta*64);
        return;
    }
    u->hover[0]=0;
    const WBox *b=y>=W_BAR?wave_hit(&u->doc,x,y-W_BAR+u->scroll):NULL;
    if(e->type==EV_MOUSE_MOVE) {
        if(!u->fillscreen && b && b->href) snprintf(u->hover,sizeof u->hover,"%s",b->href);
        return;
    }
    if(e->type!=EV_MOUSE_DOWN || e->button!=1) return;
    u->focus_idx=-1;
    if(u->fillscreen) {media_event(u,u->playing,wave_controls(0,0,u->width,u->height,1),x,y);return;}
    if(y<W_BAR) {toolbar(u,toolbar_at(u,x,y));return;}
    blur(u);
    if(x>=u->width-11 && max_scroll(u)>0) {
        int h=visible(u);
        int size=w_max(28,(int)((int64_t)h*h/u->doc.height));
        int top=(int)((int64_t)u->scroll*(h-size)/max_scroll(u));
        if(y-W_BAR>=top && y-W_BAR<=top+size) {
            u->drag=ACT_SCROLL;u->drag_idx=y-W_BAR-top;
        } else scroll_to(u,u->scroll+(y-W_BAR<top?-h:h));
        return;
    }
    if((e->mods&MOD_CTRL) && b && b->href) {tab_add(u,b->href,0);return;}
    activate(u,b,x,y,0);
}
static void event(App *a,const Event *e)
{
    WaveUI *u=a->state;
    if(!u) return;
    u->now=u->last_input=e->now_ms;
    wave_viewport(u);
    if(e->type==EV_KEY) keyboard(u,e);
    else pointer(u,e);
}
static void tick(App *a,unsigned now)
{
    WaveUI *u=a->state;
    if(!u) return;
    unsigned prev=u->now;
    u->now=now;
    /* Background ticks do not invalidate the entire page. */
    int caret=(u->editing || u->finding || u->field>=0) && !u->selected;
    int waiting=u->player.mem && !u->failed && !u->finished && (!u->tracks || u->buffering);
    if((caret && (((now/500)^(prev/500))&1u)) ||
       ((u->loading || waiting) && now/100!=prev/100) ||
       (*u->message && (int)(u->notice_until-prev)>0 && (int)(u->notice_until-now)<=0) ||
       (u->fillscreen && prev-u->last_input<=2300 && now-u->last_input>2300))
        wm_invalidate();
    if(u->fillscreen && !wm_fullscreen()) {u->fillscreen=0;u->invalid_layout=1;}
    wave_viewport(u);
    page_tick(u);
    player_tick(u);
    captions_tick(u);
    styles_tick(u);
    script_tick(u);
    images_tick(u);
}
int wave_notification_fd(void)
{
    WaveUI *u=app_wave.state;
    return u && u->player.mem?u->player.notify:-1;
}
int wave_busy(void)
{
    WaveUI *u=app_wave.state;
    return u && (u->script.busy || u->script.outstanding || u->captions.mem || u->script.download.mem || u->script.queued ||
                 (u->script.timer && (int)(u->script.timer-u->now)<=250) || u->page.mem || u->image.mem || u->css.mem ||
                 (u->player.mem && (!u->paused || u->player.mem->output_request)) || u->drag);
}
int wave_hide_pointer(void)
{
    WaveUI *u=app_wave.state;
    return u && u->fillscreen && u->player.mem && u->tracks && !u->paused &&
           !u->drag && !u->buffering && u->now-u->last_input>2300 && u->my<u->height-56;
}
int wave_full_video(void)
{
    WaveUI *u=app_wave.state;
    return u && u->fillscreen && u->playing>=0 && u->playing<u->doc.nassets &&
           u->doc.assets[u->playing].kind==W_VIDEO && u->video.pixels;
}
int wave_paint_damage(Canvas *c,GuiDamage *bounds)
{
    WaveUI *u=app_wave.state;
    if(!u || u->menu || u->playing<0 || u->invalid_layout || u->fillscreen ||
       u->loading || u->load_error || u->editing || u->field>=0 || *u->hover ||
       (*u->message && (int)(u->notice_until-u->now)>0)) return 0;
    const WBox *b=wave_media_box(&u->doc,u->playing);
    if(!b) return 0;
    canvas_clip(c,c->ox,c->oy+W_BAR,u->width,visible(u));
    canvas_clip(c,c->ox+b->x,c->oy+b->y-u->scroll+W_BAR,b->w,b->h);
    if(c->cx0>=c->cx1 || c->cy0>=c->cy1) return 0;
    *bounds=(GuiDamage){c->cx0,c->cy0,c->cx1-c->cx0,c->cy1-c->cy0};
    wave_paint(u,c);
    return 1;
}
static void draw(App *a,Canvas *c)
{
    WaveUI *u=a->state;
    if(!u) {rect(c,0,0,wm_client_width(),wm_client_height(),theme.panel);return;}
    wave_viewport(u);
    wave_paint(u,c);
}
static void close_app(App *a)
{
    WaveUI *u=a->state;
    if(!u) return;
    reset_page(u);
    for(int i=0;i<u->ntabs;i++) free(u->tabs[i].visits);
    wave_font_free();
    free(u);
    a->state=NULL;
}
static int init(App *a)
{
    if(a->state) close_app(a);
    WaveUI *u=a->state=calloc(1,sizeof *u);
    if(!u) return -1;
    u->history=u->tabs[0].visits=calloc(W_HISTORY,sizeof(Visit));
    if(!u->history) {free(u);a->state=NULL;return -1;}
    wave_library_load(&u->library);
    u->ntabs=1;
    u->eco=getenv("HMH_ECO")!=NULL;
    u->zoom=100;u->volume=u->unmute=80;
    u->pos=u->playing=u->field=u->focus_idx=u->image_idx=-1;
    u->mx=u->my=-1;
    const char *arg=wm_launch_arg();
    char url[WAVE_URL];
    if(!*arg || !wave_address(url,arg)) strcpy(url,"wave:home");
    navigate(u,url);
    images_tick(u);
    return 0;
}
App app_wave={"wave","Wave",RGB(48,162,248),init,draw,event,tick,close_app,NULL,0};
