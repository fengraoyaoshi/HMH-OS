/* Clear, single-period, static MPDs. Reuse the bounded document arena,
 * never load external XML entities, stylesheets or scripts. Node names
 * here are case-sensitive and keep the spelling used in an MPD. */
#include "wave_doc.h"
#define DASH_TICKS (INT64_MAX/16)
static const char *space_skip(const char *s)
{
    return s+strspn(s," \r\n\t");
}
static char *xml_value(WDocument *d,const char *text,size_t len)
{
    if(len>8192) return NULL;
    char *v=wave_string(d,text,len);
    if(!v) return NULL;
    char *p=v,*q=v;
    while(*p) {
        if(*p!='&') {*q++=*p++;continue;}
        static const struct {const char *name;char value;} entities[]={
            {"&amp;",'&'},{"&lt;",'<'},{"&gt;",'>'},{"&quot;",'"'},{"&apos;",'\''},{NULL,0}
        };
        int i=0;
        for(;entities[i].name;i++) {
            size_t n=strlen(entities[i].name);
            if(!strncmp(p,entities[i].name,n)) {p+=n;*q++=entities[i].value;break;}
        }
        if(!entities[i].name) return NULL;
    }
    *q=0;
    return v;
}
static const char *xml_name(const char *s)
{
    while(isalnum((unsigned char)*s) || *s==':' || *s=='-' || *s=='_' || *s=='.') s++;
    return s;
}
static int xml_tree(WDocument *d,const char *s)
{
    if(!strncmp(s,"\xef\xbb\xbf",3)) s+=3;
    WNode *at=NULL;
    const char *names[WAVE_DEPTH];
    size_t lengths[WAVE_DEPTH];
    int depth=0;
    while(*(s=space_skip(s))) {
        if(!strncmp(s,"<?",2) || !strncmp(s,"<!--",4)) {
            int comment=s[1]=='!';
            s=strstr(s+(comment?4:2),comment?"-->":"?>");
            if(!s) return 0;
            s+=comment?3:2;continue;
        }
        if(*s!='<') {
            const char *end=strchr(s,'<');
            if(!at || !end) return 0;
            if(wave_tag(at,"BaseURL")) {
                const char *q=end;
                while(q>s && isspace((unsigned char)q[-1])) --q;
                if(at->text || !(at->text=xml_value(d,s,q-s))) return 0;
            }
            s=end;
            continue;
        }
        ++s;
        int close=*s=='/';
        if(close) ++s;
        const char *tag=s;
        s=xml_name(s);
        size_t n=s-tag;
        if(!n || n>96) return 0; /* DTDs and other declarations are unsupported. */
        if(close) {
            if(!at || !depth || lengths[depth-1]!=n || memcmp(tag,names[depth-1],n)) return 0;
            s=space_skip(s);
            if(*s!='>') return 0;
            s++;at=at->parent;depth--;continue;
        }
        if(depth==WAVE_DEPTH || d->nodes++>=WAVE_NODES || (!at && d->root)) return 0;
        WNode *node=wave_alloc(d,sizeof *node);
        if(!node) return 0;
        const char *colon=memchr(tag,':',n);
        const char *name=colon?colon+1:tag;
        if(s==name) return 0;
        if((size_t)(s-name)<sizeof node->name) memcpy(node->name,name,s-name);
        if(wave_tag(node,"ContentProtection")) return -1;
        if(!at) d->root=node;
        else {
            if(at->last) at->last->next=node;
            else at->first=node;
            at->last=node;
            node->parent=at;
        }
        int count=0;
        while(*(s=space_skip(s)) && *s!='/' && *s!='>') {
            const char *key=s;
            s=xml_name(s);
            size_t k=s-key;
            if(!k || k>96 || ++count>48) return 0;
            s=space_skip(s);
            if(*s!='=') return 0;
            s=space_skip(s+1);
            if(*s!='\'' && *s!='"') return 0;
            char quote=*s++;
            const char *v=s;
            s=strchr(s,quote);
            if(!s || memchr(v,'<',s-v)) return 0;
            WAttr *a=wave_alloc(d,sizeof *a);
            if(!a || !(a->name=wave_string(d,key,k)) || wave_has(node,a->name) ||
               !(a->value=xml_value(d,v,(size_t)(s-v)))) return 0;
            a->next=node->attrs;node->attrs=a;
            ++s;
        }
        if(*s=='/') {
            if(s[1]!='>') return 0;
            s+=2;
        } else {
            if(*s!='>') return 0;
            names[depth]=tag;lengths[depth++]=n;
            s++;at=node;
        }
    }
    return !depth && wave_tag(d->root,"MPD");
}
static WNode *dash_next(WNode *node,const char *tag)
{
    while(node && !wave_tag(node,tag)) node=node->next;
    return node;
}
static WNode *dash_child(WNode *node,const char *tag)
{
    return node?dash_next(node->first,tag):NULL;
}
static const char *dash_prop(WNode *node,WNode *fallback,const char *key)
{
    return wave_attr(wave_has(node,key)?node:fallback,key);
}
static int64_t dash_int(const char *s,int64_t fallback)
{
    if(!*s) return fallback;
    if(*s<'0' || *s>'9') return -1;
    char *p;
    long long n=strtoll(s,&p,10);
    return *p || n<0 || n>DASH_TICKS?-1:n;
}
/* Wall-clock durations are converted once. Segment sample times below stay
 * as integers, including very large $Time$ values and fractional AAC frames. */
static int dash_ms(const char *s)
{
    if(strncmp(s,"PT",2)) return 0;
    s+=2;
    double seconds=0;
    while(*s) {
        char *p;
        double v=strtod(s,&p);
        if(!isfinite(v) || v<0 || v>INT_MAX || p==s) return 0;
        if(*p=='H') seconds+=v*3600;
        else if(*p=='M') seconds+=v*60;
        else if(*p=='S') seconds+=v;
        else return 0;
        s=p+1;
    }
    return seconds>INT_MAX/2000?0:(int)(seconds*1000+.5);
}
static int dash_base(Playlist *l,WNode *node)
{
    WNode *b=dash_child(node,"BaseURL");
    if(!b) return 1;
    char url[WAVE_URL];
    if(!absolute(l,url,b->text)) return 0;
    strcpy(l->base,url);
    return 1;
}
static int dash_range(const char *range,int64_t *offset,int64_t *length)
{
    *offset=*length=0;
    if(!*range) return 1;
    char *p;
    long long a=strtoll(range,&p,10);
    if(p==range || *p!='-' || a<0 || a>DASH_TICKS) return 0;
    int64_t b=dash_int(p+1,-1);
    if(b<a || b-a>=(1LL<<32)) return 0;
    *offset=a;*length=b-a+1;
    return 1;
}
static int dash_expand(char out[WAVE_URL],const char *templ,WNode *rep,
                       int64_t number,int64_t tick,int media)
{
    size_t n=0;
    int sequence=0;
    for(const char *s=templ;*s;) {
        if(n>=WAVE_URL-1) return 0;
        if(*s!='$') {out[n++]=*s++;continue;}
        ++s;
        if(*s=='$') {out[n++]='$';s++;continue;}
        const char *end=strchr(s,'$');
        if(!end) return 0;
        if(end-s==16 && !memcmp(s,"RepresentationID",16)) {
            const char *id=wave_attr(rep,"id");
            size_t k=strlen(id);
            if(!k || n+k>=WAVE_URL) return 0;
            memcpy(out+n,id,k);n+=k;
        } else {
            int64_t v;
            if(!strncmp(s,"Bandwidth",9)) {
                v=dash_int(wave_attr(rep,"bandwidth"),-1);s+=9;
            } else if(!strncmp(s,"Time",4)) {v=tick;s+=4;sequence=1;}
            else if(!strncmp(s,"Number",6)) {v=number;s+=6;sequence=1;}
            else return 0;
            int width=0;
            if(s!=end) {
                if(end-s<4 || s[0]!='%' || s[1]!='0') return 0;
                s+=2;
                while(s<end && *s>='0' && *s<='9') {
                    width=10*width+*s++-'0';
                    if(width>20) return 0;
                }
                if(s!=end-1 || *s!='d') return 0;
            }
            if(v<0) return 0;
            int size=snprintf(out+n,WAVE_URL-n,"%0*lld",width,(long long)v);
            if(size<=0 || (size_t)size>=WAVE_URL-n) return 0;
            n+=(size_t)size;
        }
        s=end+1;
    }
    out[n]=0;
    return n && sequence==media;
}
static int dash_url(Playlist *l,const char *name,const char *range,int duration)
{
    char url[WAVE_URL];
    int64_t offset,length;
    if(!dash_range(range,&offset,&length)) return 0;
    if(!*name && length) strcpy(url,l->base);
    else if(!absolute(l,url,name)) return fail(l->m,"Blocked DASH resource address");
    if(!duration) {
        l->init=(Part){.url=strdup(url),.offset=offset,.length=length};
        return l->init.url!=NULL;
    }
    return save_part(l,url,duration,offset,length);
}
static int dash_track(Playlist *l,WNode *rep,int end_ms)
{
    WNode *set=rep->parent;
    if(!dash_base(l,set) || !dash_base(l,rep)) return 0;
    WNode *tpl=dash_child(rep,"SegmentTemplate");
    WNode *list=dash_child(rep,"SegmentList");
    int use_list=!!list || (!tpl && dash_child(set,"SegmentList"));
    WNode *info=use_list?list:tpl;
    WNode *outer=dash_child(set,use_list?"SegmentList":"SegmentTemplate");
    if(!info && !outer) return fail(l->m,"DASH needs a segment template or list");
#define PROP(key) dash_prop(info,outer,key)
    int64_t scale=dash_int(PROP("timescale"),1);
    int64_t num=dash_int(PROP("startNumber"),1);
    int64_t origin=dash_int(PROP("presentationTimeOffset"),0);
    if(scale<=0 || scale>1000000000 || num<0 || origin<0 || *PROP("eptDelta")) return 0;
    const char *media=PROP("media");
    int64_t step=dash_int(PROP("duration"),0);
    WNode *seg=NULL;
    char name[WAVE_URL];
    if(use_list) {
        WNode *init=dash_child(info,"Initialization");
        if(!init) init=dash_child(outer,"Initialization");
        if(init && !dash_url(l,wave_attr(init,"sourceURL"),wave_attr(init,"range"),0)) return 0;
        seg=dash_child(info,"SegmentURL");
        if(!seg) seg=dash_child(outer,"SegmentURL");
        if(!seg) return 0;
    } else if(*PROP("initialization")) {
        if(!dash_expand(name,PROP("initialization"),rep,0,0,0) || !dash_url(l,name,"",0)) return 0;
    }
#undef PROP
    WNode *timeline=dash_child(info,"SegmentTimeline");
    if(!timeline) timeline=dash_child(outer,"SegmentTimeline");
    WNode *s=dash_child(timeline,"S");
    if(timeline && !s) return 0;
    if(!timeline && (!end_ms || step<=0)) return 0;
    int64_t clock=timeline?0:origin;
    int64_t end=origin+((int64_t)end_ms*scale+999)/1000;
    do {
        int64_t repeats=0;
        WNode *next=NULL;
        if(s) {
            next=dash_next(s->next,"S");
            step=dash_int(wave_attr(s,"d"),0);
            int64_t t=dash_int(wave_attr(s,"t"),clock);
            if(step<=0 || t<0 || (l->used && t!=clock)) return 0;
            clock=t;
            const char *r=wave_attr(s,"r");
            if(!strcmp(r,"-1")) {
                int64_t stop=next?dash_int(wave_attr(next,"t"),-1):end;
                if(stop<=clock || (!next && !end_ms)) return 0;
                repeats=(stop-clock-1)/step;
            } else repeats=dash_int(r,0);
        } else repeats=(end-clock-1)/step;
        if(repeats<0 || repeats>=MAX_PARTS-l->used) return 0;
        for(int64_t i=0;i<=repeats;i++) {
            if(clock>DASH_TICKS || step>DASH_TICKS-clock) return 0;
            int64_t tick=clock;
            clock+=step;
            if(clock<=origin) {++num;continue;}
            if(end_ms && tick>=end) break;
            int64_t delta=clock-origin;
            if(delta>(int64_t)(INT_MAX/2000)*scale) return 0;
            int stop=(int)((delta*1000+scale/2)/scale);
            if(end_ms && stop>end_ms) stop=end_ms;
            int ms=stop-l->duration;
            if(ms<=0) return 0;
            if(use_list) {
                if(!seg || !dash_url(l,wave_attr(seg,"media"),wave_attr(seg,"mediaRange"),ms)) return 0;
                seg=dash_next(seg->next,"SegmentURL");
            } else if(!dash_expand(name,media,rep,num,tick,1) || !dash_url(l,name,"",ms)) return 0;
            ++num;
        }
        s=next;
    } while(s);
    /* With a nominal SegmentList duration the encoder may put the final
     * partial audio block in a real, explicitly named trailing fragment.
     * Read it at EOF, without creating a seek target beyond the period. */
    if(!timeline && use_list && seg && end_ms && l->duration==end_ms) {
        if(dash_next(seg->next,"SegmentURL") ||
           !dash_url(l,wave_attr(seg,"media"),wave_attr(seg,"mediaRange"),1)) return 0;
    }
    l->ended=1;
    if(!l->used || (end_ms && l->duration+250<end_ms)) return 0;
    if(end_ms) l->duration=end_ms;
    return 1;
}
static int dash_select(Playlist *l,WNode *root)
{
    const char *type=wave_attr(root,"type");
    if(*type && strcmp(type,"static")) return fail(l->m,"Live DASH is unavailable");
    WNode *period=dash_child(root,"Period");
    if(!period || dash_next(period->next,"Period") || dash_ms(wave_attr(period,"start")))
        return fail(l->m,"Expected one DASH period starting at zero");
    int duration=dash_ms(wave_attr(period,"duration"));
    if(!duration) duration=dash_ms(wave_attr(root,"mediaPresentationDuration"));
    WNode *video=NULL,*audio=NULL;
    int64_t best=-1,highest=-1;
    for(WNode *set=period->first;set;set=set->next) {
        if(!wave_tag(set,"AdaptationSet")) continue;
        for(WNode *rep=set->first;rep;rep=rep->next) {
            if(!wave_tag(rep,"Representation")) continue;
            const char *kind=dash_prop(rep,set,"contentType"),*mime=dash_prop(rep,set,"mimeType");
            int64_t rate=dash_int(wave_attr(rep,"bandwidth"),0);
            if(rate<0 || rate>1000000000) continue;
            if(!strcmp(kind,"audio") || !strncmp(mime,"audio/",6)) {
                if(rate>highest) {audio=rep;highest=rate;}
            } else if(!strcmp(kind,"video") || !strncmp(mime,"video/",6)) {
                int64_t w=dash_int(dash_prop(rep,set,"width"),0);
                int64_t h=dash_int(dash_prop(rep,set,"height"),0);
                if(w<0 || h<0 || w>4096 || h>2304) continue;
                int64_t rank=variant_rank(l,(int)w,(int)h,rate);
                if(rank>best) {video=rep;best=rank;}
            }
        }
    }
    int main_video=!l->auxiliary && l->m->kind!=W_AUDIO && video;
    WNode *rep=main_video?video:audio;
    if(!rep) return fail(l->m,"No playable DASH representation");
    /* The audio worker re-reads the static MPD with its own ring and ranges.
     * Keep the manifest URL before applying any of the nested BaseURLs. */
    if(main_video && audio) strcpy(l->audio,l->base);
    if(!dash_base(l,root) || !dash_base(l,period)) return 0;
    return dash_track(l,rep,duration);
}
static int dash_manifest(Playlist *l,const char *text)
{
    WDocument *d=calloc(1,sizeof *d);
    if(!d) return 0;
    int rc=xml_tree(d,text);
    int ok=rc>0 && !d->truncated && dash_select(l,d->root);
    wave_release(d);free(d);
    if(!ok) return fail(l->m,rc<0?"Protected DASH streams are unsupported":"Invalid or unsupported DASH manifest");
    return 1;
}
