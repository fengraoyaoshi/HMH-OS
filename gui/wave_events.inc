/* Parent-side bridge between the Wave display tree and a per-page script
 * process. The helper cannot issue arbitrary requests or mutate WM state.
 * Copy and validate each command before applying it. Never wait for JS. */
static void script_finish(WaveUI *u)
{
    WScript *v=&u->script;
    wave_stop(&v->download);
    wave_stop(&v->request);
    if(v->pid>0) wave_kill_helper(v->pid);
    if(v->wire) munmap(v->wire,sizeof *v->wire);
    for(int i=0;i<v->count;i++) {
        v->nodes[i]->script_id=-1;
        v->nodes[i]->listeners=0;
    }
    *v=(WScript){.loaded=1};
}
static unsigned script_string(ScriptWire *s,unsigned *used,const char *value,size_t limit)
{
    if(!value || !*value || *used>=WS_DATA) return 0;
    size_t length=strnlen(value,limit);
    if(length>=WS_DATA-*used) return 0;
    unsigned offset=*used;
    memcpy(s->data+offset,value,length);
    s->data[offset+length]=0;
    *used+=length+1;
    return offset;
}
static void script_snapshot(WScript *v,WNode *n,int parent,unsigned *used)
{
    if(v->count>=WS_NODES || wave_tag(n,"#text")) return;
    ScriptWire *s=v->wire;
    int id=n->script_id=v->count++;
    v->nodes[id]=n;
    ScriptNode *row=s->dom+id;
    row->parent=parent;
    static const char *const keys[SA_COUNT]={"","id","class","","src","style","onclick",
                                            "title","value","href","hidden","lang","dir","width","height"};
    char text[WS_VALUE]={0};
    size_t length=0;
    for(WNode *c=n->first;c && length<sizeof text-1;c=c->next) {
        if(!wave_tag(c,"#text") || !c->text) continue;
        size_t size=strnlen(c->text,sizeof text-1-length);
        memcpy(text+length,c->text,size);
        length+=size;
    }
    for(int j=0;j<SA_COUNT;j++) {
        const char *val=j==SA_TAG?n->name:j==SA_TEXT?text:
                        j==SA_HIDDEN?(wave_has(n,"hidden")?"1":""):wave_attr(n,keys[j]);
        /* Never execute the prefix of a truncated inline event handler. */
        if(j==SA_CLICK && strlen(val)>=WS_VALUE) continue;
        row->attr[j]=script_string(s,used,val,WS_VALUE-1);
    }
    for(WNode *c=n->first;c && v->count<WS_NODES;c=c->next)
        script_snapshot(v,c,id,used);
}
static void script_launch(WaveUI *u)
{
    WScript *v=&u->script;
    WDocument *d=&u->doc;
    v->loaded=1;
    int fd;
    ScriptWire *s=wave_shared_map(sizeof *s,&fd);
    if(!s) return;
    unsigned used=1;
    v->wire=s;
    v->active=-1;
    for(int i=0;i<WAVE_ASSETS;i++) {
        v->seek[i]=v->volume[i]=-1;
        v->muted[i]=i<d->nassets && wave_has(d->assets[i].node,"muted");
    }
    s->chinese=lang()==LANG_ZH;
    s->abi=WS_ABI;s->width=u->width;s->height=visible(u);
    s->active=-1;
    s->url=script_string(s,&used,u->url,WAVE_URL);
    s->title=script_string(s,&used,d->title,sizeof d->title);
    for(int i=0;i<d->nscripts;i++) {
        const char *code=d->scripts[i].code;
        if(code && *code)
            s->source[s->scripts++]=script_string(s,&used,code,WS_CODE_LIMIT);
    }
    if(!s->scripts && !d->handlers) {close(fd);script_finish(u);return;}
    script_snapshot(v,d->root,-1,&used);
    s->nodes=v->count;
    atomic_init(&s->phase,JS_EVAL);
    v->pid=wave_fork_helper(fd,-1,1);
    close(fd);
    if(v->pid<=0) {script_finish(u);return;}
    v->busy=1;v->started=u->now;
}
static void script_fetch(WaveUI *u)
{
    WScript *v=&u->script;
    WDocument *d=&u->doc;
    if(!d->root || v->loaded || (!d->nscripts && !d->handlers)) return;
    if(v->download.mem) {
        WaveShared *m=v->download.mem;
        int stage=wave_stage(&v->download);
        if(stage<WS_DONE) return;
        char final[WAVE_URL];
        snprintf(final,sizeof final,"%.*s",WAVE_URL-1,m->final_url);
        int size=m->doc_size;
        if(stage==WS_DONE && m->result==W_PAGE && size>0 && size<=WS_CODE_LIMIT-d->script_bytes &&
           wave_same_origin(u->url,final)) {
            char *code=wave_string(d,m->data.html,(size_t)size);
            if(code && (int)strlen(code)==size) {
                d->script_bytes+=size;
                d->scripts[v->source-1].code=code;
            }
        }
        wave_stop(&v->download);
    }
    while(v->source<d->nscripts) {
        const char *url=d->scripts[v->source++].url;
        if(!url || !wave_same_origin(u->url,url)) continue;
        char err[192];
        if(wave_text_job(&v->download,url,0,err)) return;
    }
    script_launch(u);
}
static int script_queue(WaveUI *u,WNode *n,int type)
{
    WScript *v=&u->script;
    if(!v->wire || !n || n->script_id<0 || v->queued>=8 ||
       !(n->listeners&(1u<<type))) return 0;
    int at=(v->pending+v->queued++)%8;
    v->event[at]=type;v->target[at]=n->script_id;
    return 1;
}
static void script_watch(WaveUI *u)
{
    WScript *v=&u->script;
    if(u->playing<0) {v->active=-1;return;}
    WNode *n=u->doc.assets[u->playing].node;
    if(v->active!=u->playing) {
        v->active=u->playing;v->metadata=0;v->state=0;
        v->last_speed=100;v->last_volume=u->volume;v->data_loaded=v->media_state=0;
    }
    if(u->failed) {
        if(v->state!=JS_MEDIA_ERROR) script_queue(u,n,JS_MEDIA_ERROR);
        v->state=JS_MEDIA_ERROR;
        return;
    }
    if(u->tracks && !v->metadata) {
        v->metadata=1;
        script_queue(u,n,JS_METADATA);
    }
    if(!v->data_loaded && (u->tracks&WT_VIDEO?u->frames_presented:u->samples)) {
        v->data_loaded=1;
        script_queue(u,n,JS_DATA);
    }
    int speed=u->doc.assets[u->playing].speed;
    if(speed!=v->last_speed) {
        v->last_speed=speed;
        script_queue(u,n,JS_RATE);
    }
    if(u->volume!=v->last_volume) {
        v->last_volume=u->volume;
        script_queue(u,n,JS_VOLUME);
    }
    int state=u->finished?JS_ENDED:u->paused?JS_PAUSE:JS_PLAY;
    if(state!=v->state) {
        v->state=state;
        script_queue(u,n,state);
    }
    int playing=state!=JS_PLAY?0:u->buffering?JS_WAITING:v->data_loaded?JS_PLAYING:0;
    if(playing!=v->media_state) {
        if(playing) script_queue(u,n,playing);
        v->media_state=playing;
    }
    if(u->now-v->last_time>=250 && v->duration!=u->time_ms) {
        v->last_time=u->now;
        v->duration=u->time_ms;
        script_queue(u,n,JS_TIMEUPDATE);
    }
}
static void script_post(WaveUI *u,int type,int target)
{
    WScript *v=&u->script;
    ScriptWire *s=v->wire;
    v->gesture=type==JS_CLICK;
    s->event=type;s->target=target;
    s->active=u->playing<0?-1:u->doc.assets[u->playing].node->script_id;
    s->time_ms=u->time_ms;s->duration_ms=u->duration_ms;
    s->paused=(u->paused || u->finished || u->failed || u->playing<0);
    s->media_w=u->srcw;s->media_h=u->srch;
    s->total_frames=u->frames_decoded;s->dropped=u->frames_skipped;
    s->ended=u->finished;s->failed=u->failed;s->buffering=u->buffering;
    s->ready_state=u->failed?0:v->data_loaded?(u->buffering || u->finished?2:3):u->tracks?1:0;
    s->media_src[0]=0;
    if(u->playing>=0 && u->playing<u->doc.nassets) {
        WAsset *a=u->doc.assets+u->playing;
        const char *src=u->source?a->fallback[u->source-1]:a->src;
        if(src) snprintf(s->media_src,sizeof s->media_src,"%s",src);
    }
    s->speed=u->playing>=0?u->doc.assets[u->playing].speed:100;
    s->volume=u->volume;
    s->value[0]=0;
    if(type==JS_CHANGE) {
        int field=wave_field(u,v->nodes[target]);
        if(field>=0) memcpy(s->value,u->fields[field].value,sizeof s->value);
    }
    v->started=u->now;v->busy=1;
    s->phase=JS_EVENT;
    syscall(SYS_futex,&s->phase,FUTEX_WAKE,1,NULL,NULL,0);
}

/* A page may ask for text, never for a socket, arbitrary headers, file
 * descriptors or cross-origin reads. Recheck final URLs before delivery. */
static void request_add(WaveUI *u,int id,const char *ref)
{
    WScript *v=&u->script;
    if(v->outstanding>=4 || v->requests>=32 || id<0 || id>=32) return;
    int tail=(v->head+v->outstanding++)%4;
    v->requests++;
    v->fetch[tail].id=id;
    char *url=v->fetch[tail].url;
    if(wave_origin(u->url)<W_HTTP || !wave_resolve(url,u->doc.base,ref) ||
       !wave_same_origin(u->url,url)) *url=0;
}
static int request_tick(WaveUI *u)
{
    WScript *v=&u->script;
    if(!v->outstanding) return 0;
    int head=v->head;
    const char *url=v->fetch[head].url;
    ScriptWire *s=v->wire;
    if(*url && !v->request.mem) {
        char err[192];
        if(wave_text_job(&v->request,url,1,err)) return 0;
    }
    int stage=wave_stage(&v->request);
    if(stage<WS_DONE) return 0;
    WaveShared *m=v->request.mem;
    s->status=0;s->response[0]=s->location[0]=0;
    if(m && stage==WS_DONE && m->result==W_PAGE) {
        int size=m->doc_size,code=m->http_status;
        char resolved[WAVE_URL];
        memcpy(resolved,m->final_url,sizeof resolved);
        resolved[sizeof resolved-1]=0;
        if(size>=0 && size<=WAVE_FETCH_LIMIT && code>=200 && code<=599 &&
           wave_same_origin(u->url,resolved)) {
            memcpy(s->response,m->data.html,(size_t)size);
            s->response[size]=0;s->status=code;
            strcpy(s->location,resolved);
        }
    }
    wave_stop(&v->request);
    --v->outstanding;v->head=(head+1)%4;
    script_post(u,JS_FETCH,v->fetch[head].id);
    return 1;
}

static int script_attribute(WaveUI *u,WNode *n,int op,const char *value)
{
    WDocument *d=&u->doc;
    if(op==SC_TEXT) return wave_dom_text(d,n,value);
    if(op==SC_REMOVE) return wave_dom_move(d,n,NULL,NULL);
    if(op==SC_ATTACH) {
        char *end;
        long parent=strtol(value,&end,10);
        if(end==value || *end!=' ') return 0;
        const char *second=end+1;
        long before=strtol(second,&end,10);
        WScript *v=&u->script;
        if(end==second || *end || parent<0 || parent>=v->count || before< -1 || before>=v->count)
            return 0;
        return wave_dom_move(d,n,v->nodes[parent],before<0?NULL:v->nodes[before]);
    }
    if(op==SC_ID) return wave_dom_setattr(d,n,"id",value);
    if(op==SC_LANG) return wave_dom_setattr(d,n,"lang",value);
    if(op==SC_DIR) return wave_dom_setattr(d,n,"dir",value);
    if(op==SC_HREF && wave_tag(n,"a")) {
        char url[WAVE_URL];
        if(!wave_resolve(url,d->base,value) || wave_origin(url)<W_LOCAL) return 0;
        return wave_dom_setattr(d,n,"href",url);
    }
    if(op==SC_SHEET) {
        wave_stylesheet(d,value,strlen(value));
        return 1;
    }
    if(op==SC_CLASS) return wave_dom_setattr(d,n,"class",value);
    if(op==SC_STYLE) return wave_dom_setattr(d,n,"style",value);
    if(op==SC_HIDDEN) return wave_dom_setattr(d,n,"hidden",value);
    if(op==SC_VALUE && wave_tag(n,"input")) {
        int field=wave_field(u,n);
        if(field>=0 && field!=u->field)
            snprintf(u->fields[field].value,sizeof u->fields[field].value,"%.*s",383,value);
        return wave_dom_setattr(d,n,"value",value);
    }
    if((op==SC_SRC || op==SC_POSTER) && n->asset>=0) {
        char url[WAVE_URL];
        if(!*value || !wave_resolve(url,d->base,value) || !wave_same_origin(u->url,url)) return 0;
        int i=n->asset;
        if(!wave_dom_setattr(d,n,op==SC_SRC?"src":"poster",url)) return 0;
        if(op==SC_SRC && u->playing==i) {expand(u,0);stop_playback(u);}
        if(u->image_idx==i) {wave_stop(&u->image);u->image_idx=-1;}
        wave_clear(&u->images[i].frame);
        u->images[i]=(WImage){0};
        return 1;
    }
    return 0;
}
static void script_media(WaveUI *u,int i,int op,const char *value)
{
    WScript *v=&u->script;
    if(i<0 || u->doc.assets[i].kind==W_IMAGE) return;
    long num=strtol(value,NULL,10);
    if(num<0 || num>1000000000L) return;
    int active=u->playing==i;
    if(op==SC_RATE && num>=50 && num<=200 && !(num%25))
        set_speed(u,i,(int)num,0);
    else if(op==SC_PLAY && v->gesture) {
        if(active && u->paused) toggle_play(u,i);
        else if(!active || u->finished || u->failed) {
            if(v->muted[i]) volume(u,0);
            else if(v->volume[i]>=0) volume(u,v->volume[i]);
            play(u,i,v->seek[i]);
            v->seek[i]=-1;
        }
    } else if(op==SC_PAUSE && active && u->player.mem && !u->paused) toggle_play(u,i);
    else if(op==SC_SEEK) {
        if(active && !u->finished && u->duration_ms>0) seek_to(u,(int)num);
        else v->seek[i]=(int)num;
    } else if(op==SC_VOLUME && num<=100) {
        v->volume[i]=(int)num;
        if(active && !v->muted[i] && (v->gesture || num<=u->volume)) volume(u,(int)num);
    } else if(op==SC_MUTE && (num || v->gesture)) {
        v->muted[i]=!!num;
        if(active) volume(u,num?0:v->volume[i]>=0?v->volume[i]:u->unmute);
    }
}
static void script_apply(WaveUI *u)
{
    WScript *v=&u->script;
    ScriptWire *s=v->wire;
    u->doc.canvas_work=0;
    int commands=w_clamp(s->commands,0,WS_COMMANDS);
    static const char *const names[]={"click","timeupdate","play","pause","ended","timer",
                                       "loadedmetadata","change","fetch","loadeddata","error",
                                       "volumechange","waiting","playing","ratechange"};
    _Static_assert(sizeof names/sizeof *names==JS_EVENT_COUNT,"event table");
    for(int i=0;i<commands;i++) {
        ScriptCommand c;
        memcpy(&c,s->command+i,sizeof c);
        c.value[WS_VALUE-1]=0;
        if(c.op==SC_FETCH) {request_add(u,c.id,c.value);continue;}
        if(c.op==SC_CREATE) {
            if(c.id!=v->count || c.id>=WS_NODES) continue;
            WNode *fresh=wave_dom_create(&u->doc,c.value);
            if(!fresh) {script_finish(u);return;}
            fresh->script_id=v->count;
            v->nodes[v->count++]=fresh;
            continue;
        }
        if(c.id<0 || c.id>=v->count || c.op<0 || c.op>=SC_COUNT) continue;
        WNode *n=v->nodes[c.id];
        if(c.op==SC_CANVAS) {
            int changed=wave_canvas_apply(&u->doc,n,c.value);
            if(changed==2) u->invalid_layout=1;
            if(changed) wm_invalidate();
            continue;
        }
        if(c.op==SC_LISTEN) {
            for(int j=0;j<JS_EVENT_COUNT;j++) if(j!=JS_FETCH && j!=JS_TIMER && !strcmp(c.value,names[j])) n->listeners|=1u<<j;
        } else if(c.op==SC_TITLE) {
            snprintf(u->doc.title,sizeof u->doc.title,"%.*s",199,c.value);
        } else if((c.op>=SC_PLAY && c.op<=SC_MUTE) || c.op==SC_RATE) script_media(u,n->asset,c.op,c.value);
        else if(script_attribute(u,n,c.op,c.value)) {
            u->invalid_layout=1;
            wm_invalidate();
        }
    }
    v->busy=v->gesture=0;
    int delay=s->timer_ms;
    v->timer=delay>0?u->now+(unsigned)w_clamp(delay,10,60000):0;
    s->phase=JS_IDLE;
}
static void script_tick(WaveUI *u)
{
    WScript *v=&u->script;
    script_fetch(u);
    if(!v->wire) return;
    int phase=v->wire->phase;
    int status=0;
    pid_t result=waitpid(v->pid,&status,WNOHANG);
    if(phase==JS_HALT || result>0 || (result<0 && errno==ECHILD) ||
       (v->busy && u->now-v->started>1600)) {
        if(result>0 || (result<0 && errno==ECHILD)) v->pid=0;
        script_finish(u);
        message(u,"Page scripts stopped. Content and media remain available.");
        return;
    }
    if(phase==JS_REPLY && v->busy) script_apply(u);
    if(!v->wire || v->busy) return;
    if(u->playing>=0 && u->duration_ms>0 && v->seek[u->playing]>=0) {
        int target=v->seek[u->playing];v->seek[u->playing]=-1;
        if(!u->finished && !u->failed) seek_to(u,target);
    }
    script_watch(u);
    if(request_tick(u)) return;
    if(v->queued) {
        int at=v->pending;
        v->pending=(v->pending+1)%8;v->queued--;
        script_post(u,v->event[at],v->target[at]);
    } else if(v->timer && (int)(u->now-v->timer)>=0) {
        v->timer=0;
        script_post(u,JS_TIMER,0);
    }
}
