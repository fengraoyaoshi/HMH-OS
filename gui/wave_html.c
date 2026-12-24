/* A bounded, error-tolerant HTML reader. Document data is arena-owned,
 * display lists are rebuilt on resize without reparsing the network input. */
#define _GNU_SOURCE
#include "wave_doc.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

struct WBlock {
    WBlock *next;
    size_t used,size;
    _Alignas(max_align_t) char bytes[];
};
void *wave_alloc(WDocument *d,size_t size)
{
    const size_t align=_Alignof(max_align_t);
    if(!size || size>WAVE_ARENA) {d->truncated=1;return NULL;}
    size=(size+align-1)&~(align-1);
    WBlock *b=d->arena;
    if(!b || size>b->size-b->used) {
        size_t room=size>16384?size:16384;
        if(room>WAVE_ARENA-d->reserved || !(b=calloc(1,sizeof *b+room))) {
            d->truncated=1;
            return NULL;
        }
        d->reserved+=room;
        b->size=room;b->next=d->arena;d->arena=b;
    }
    void *ptr=b->bytes+b->used;
    b->used+=size;
    return ptr;
}
char *wave_string(WDocument *d,const char *s,size_t n)
{
    if(n>WAVE_DOCUMENT) {d->truncated=1;return NULL;}
    char *p=wave_alloc(d,n+1);
    if(p) {memcpy(p,s,n);p[n]=0;}
    return p;
}
void wave_release(WDocument *d)
{
    WBlock *b=d->arena;
    while(b) {WBlock *next=b->next;free(b);b=next;}
    free(d->boxes);
    *d=(WDocument){0};
}
static WNode *new_node(WDocument *d,WNode *parent,const char *name)
{
    if(d->nodes>=WAVE_NODES) {d->truncated=1;return NULL;}
    WNode *n=wave_alloc(d,sizeof *n);
    if(!n) return NULL;
    d->nodes++;
    n->parent=parent;
    n->asset=n->script_id=-1;
    n->y=-1;
    snprintf(n->name,sizeof n->name,"%s",name);
    if(parent) {
        n->previous=parent->last;
        if(parent->last) parent->last->next=n;
        else parent->first=n;
        parent->last=n;
    }
    return n;
}
static WAttr *get_attr(const WNode *n,const char *name)
{
    for(WAttr *a=n?n->attrs:NULL;a;a=a->next) if(!strcmp(a->name,name)) return a;
    return NULL;
}
const char *wave_attr(const WNode *n,const char *name)
{
    if(n && n->open_override && !strcmp(name,"open")) return n->open_override==2?"1":"";
    if(n && n->hidden_override && !strcmp(name,"hidden")) return n->hidden_override==2?"1":"";
    WAttr *a=get_attr(n,name);
    return a?a->value:"";
}
int wave_has(const WNode *n,const char *name)
{
    if(n && n->open_override && !strcmp(name,"open")) return n->open_override==2;
    if(n && n->hidden_override && !strcmp(name,"hidden")) return n->hidden_override==2;
    return get_attr(n,name)!=NULL;
}
int wave_tag(const WNode *n,const char *name) {return n && !strcmp(n->name,name);}
int wave_token(const char *s,const char *word)
{
    size_t n=strlen(word);
    if(!n) return 0;
    while(*s) {
        s+=strspn(s," \t\r\n\f");
        size_t k=strcspn(s," \t\r\n\f");
        if(k==n && !memcmp(s,word,n)) return 1;
        s+=k;
    }
    return 0;
}
static int entity(const char *s,size_t n)
{
    static const struct {const char *name;int cp;} map[]={
        {"amp",38},{"lt",60},{"gt",62},{"apos",39},{"quot",34},{"nbsp",160},
        {"AMP",38},{"LT",60},{"GT",62},{"QUOT",34},{"copy",169},{"reg",174},
        {"bull",8226},{"hellip",8230},{"mdash",8212},{"ndash",8211},{"laquo",171},
        {"raquo",187},{"lsquo",8216},{"rsquo",8217},{"ldquo",8220},{"rdquo",8221},
        {"middot",183},{"trade",8482},{"euro",8364},{"rarr",8594},{"larr",8592},
        {"times",215},{"ensp",32},{"emsp",32},{"thinsp",32},{"deg",176},{NULL,0}
    };
    if(n>=2 && s[0]=='#') {
        int radix=10,cp=0;
        size_t i=1;
        if(s[i]=='x'||s[i]=='X') {i++;radix=16;}
        if(i==n) return 0;
        for(;i<n;i++) {
            int c=tolower((unsigned char)s[i]);
            int digit=isdigit(c)?c-'0':c>='a' && c<='f'?c-'a'+10:16;
            if(digit>=radix) return 0;
            cp=cp*radix+digit;
            if(cp>0x10ffff) return 0xfffd;
        }
        if(!cp || (cp>=0xd800 && cp<=0xdfff)) return 0xfffd;
        return cp;
    }
    for(int i=0;map[i].name;i++) if(strlen(map[i].name)==n && !memcmp(map[i].name,s,n))
        return map[i].cp;
    return 0;
}
static int encode(char *q,int cp)
{
    int n=cp<128?1:cp<2048?2:cp<65536?3:4;
    for(int j=n-1;j>0;j--) {q[j]=(char)(128|(cp&63));cp>>=6;}
    q[0]=(char)((n==1?0:n==2?192:n==3?224:240)|cp);
    return n;
}
static char *unescape(WDocument *d,const char *s,size_t len)
{
    char *str=wave_string(d,s,len);
    if(!str) return NULL;
    char *p=str,*q=str;
    while(*p) {
        if(*p=='&') {
            size_t n=1;
            while(n<16 && p[n] && (isalnum((unsigned char)p[n]) || p[n]=='#')) n++;
            int cp=p[n]==';'?entity(p+1,n-1):0;
            if(cp) {q+=encode(q,cp);p+=n+1;continue;}
        }
        *q++=*p++;
    }
    *q=0;
    return str;
}
static void lower(char *s)
{
    for(;*s;s++) *s=(char)tolower((unsigned char)*s);
}
static int name_char(unsigned char c)
{
    return isalnum(c) || c==':' || c=='-' || c=='_';
}
static const char *skip(const char *s)
{
    while(isspace((unsigned char)*s)) s++;
    return s;
}
/* Parse attributes without allocating unknown event handlers or data blobs. */
const char *wave_attributes(WDocument *d,WNode *n,const char *s,int *closed)
{
    int count=0;
    while(*s) {
        s=skip(s);
        if(!*s) break;
        if(*s=='>') return s+1;
        if(*s=='/' && s[1]=='>') {*closed=1;return s+2;}
        if(!name_char(*s)) {s++;continue;}
        const char *k=s;
        while(name_char(*s)) s++;
        size_t len=s-k;
        const char *v="";
        size_t size=0;
        s=skip(s);
        if(*s=='=') {
            s=skip(s+1);
            if(*s=='\'' || *s=='"') {
                char quote=*s++;
                v=s;while(*s && *s!=quote) s++;
                size=s-v;
                if(*s) ++s;
            } else {
                v=s;
                while(*s && !isspace((unsigned char)*s) && *s!='>') s++;
                size=s-v;
            }
        }
        if(!n || len>=32 || count>=32 || size>8192) continue;
        char name[32];
        memcpy(name,k,len);name[len]=0;lower(name);
        if(!wave_token("id name class href src alt title poster style width height hidden role aria-label aria-current "
                       "controls muted loop autoplay rel type action method value placeholder "
                       "open checked disabled selected required for align bgcolor color start "
                       "viewbox fill fill-opacity fill-rule stroke stroke-opacity stroke-width "
                       "transform d x y x1 y1 x2 y2 cx cy rx ry r points opacity "
                       "media data-src srcset data-srcset sizes preload lang target colspan onclick srclang kind default label dir",name) ||
           wave_has(n,name)) continue;
        WAttr *a=wave_alloc(d,sizeof *a);
        if(!a) continue;
        a->name=wave_string(d,name,len);
        a->value=unescape(d,v,size);
        if(!a->name || !a->value) continue;
        a->next=n->attrs;
        n->attrs=a;
        if(!strcmp(name,"onclick")) d->handlers++;
        count++;
    }
    return s;
}
static const char *resolve(WDocument *d,const char *src)
{
    if(!src || !*src) return NULL;
    char url[WAVE_URL],ref[WAVE_URL];
    src=skip(src);
    size_t n=strlen(src),j=0;
    while(n && isspace((unsigned char)src[n-1])) --n;
    if(!n || n>=WAVE_URL) return NULL;
    for(size_t i=0;i<n;i++) {
        if(src[i]==' ') {
            if(j+3>=sizeof ref) return NULL;
            memcpy(ref+j,"%20",3);j+=3;
        } else {
            if(j+1>=sizeof ref) return NULL;
            ref[j++]=src[i];
        }
    }
    ref[j]=0;
    if(!wave_resolve(url,d->base,ref)) return NULL;
    return wave_string(d,url,strlen(url));
}
#include "wave_picture.inc"
static void resource(WDocument *d,WNode *n,int kind,const char *src)
{
    if(d->nassets>=WAVE_ASSETS) {d->truncated=1;return;}
    int idx=d->nassets++;
    n->asset=idx;
    WAsset *a=&d->assets[idx];
    a->node=n;a->kind=kind;a->speed=100;
    a->src=resolve(d,src);
    a->alt=wave_attr(n,"alt");
    if(!*a->alt) a->alt=wave_attr(n,"title");
    if(kind==W_VIDEO) a->poster=resolve(d,wave_attr(n,"poster"));
    if(kind==W_IMAGE) {
        if(!a->src) a->src=resolve(d,wave_attr(n,"data-src"));
        picture_sources(d,a,n);
    }
    if(kind!=W_IMAGE) {
        a->loop=wave_has(n,"loop");
        for(WNode *c=n->first;c;c=c->next) {
            if(wave_tag(c,"track") && a->ntracks<W_TRACKS) {
                const char *type=wave_attr(c,"kind");
                if(*type && strcasecmp(type,"subtitles") && strcasecmp(type,"captions")) continue;
                const char *url=resolve(d,wave_attr(c,"src"));
                if(!url || !wave_same_origin(d->origin,url)) continue;
                int j=a->ntracks++;
                a->tracks[j]=url;
                a->labels[j]=wave_attr(c,"label");
                if(!*a->labels[j]) a->labels[j]=wave_attr(c,"srclang");
                if(!a->track || (wave_has(c,"default") && !a->caption_on)) {
                    a->track=url;
                    a->current_track=j;
                    a->caption_on=wave_has(c,"default");
                }
            } else if(wave_tag(c,"source") && a->alternatives<3) {
                const char *url=resolve(d,wave_attr(c,"src"));
                if(!url) continue;
                if(!a->src) a->src=url;
                else if(strcmp(url,a->src)) {
                    if(!wave_has(n,"src") && wave_kind(a->src)!=kind && wave_kind(url)==kind) {
                        a->fallback[a->alternatives++]=a->src;
                        a->src=url;
                    } else a->fallback[a->alternatives++]=url;
                }
            }
        }
    }
}
static void connect_nodes(WDocument *d,WNode *n)
{
    if(wave_tag(n,"a")) n->link=resolve(d,wave_attr(n,"href"));
    if(wave_tag(n,"link") && d->nsheets<WAVE_CSS &&
       wave_token(wave_attr(n,"rel"),"stylesheet")) {
        const char *url=resolve(d,wave_attr(n,"href"));
        if(url && strcasecmp(wave_attr(n,"media"),"print")) d->sheets[d->nsheets++]=url;
    }
    int kind=wave_tag(n,"img")?W_IMAGE:wave_tag(n,"video")?W_VIDEO:wave_tag(n,"audio")?W_AUDIO:W_PAGE;
    if(kind!=W_PAGE) {resource(d,n,kind,wave_attr(n,"src"));return;}
    int number=0;
    if(wave_tag(n,"ol")) number=w_clamp((int)strtol(wave_attr(n,"start"),NULL,10),1,9999)-1;
    for(WNode *c=n->first;c;c=c->next) {
        if(wave_tag(n,"ol") && wave_tag(c,"li")) c->number=++number;
        connect_nodes(d,c);
    }
}

static WNode *pop_to(WNode *at,const char *name,int *depth)
{
    int next=*depth;
    for(WNode *n=at;n && n->parent;n=n->parent) {
        --next;
        if(wave_tag(n,name)) { *depth=next;return n->parent; }
        if(!strcmp(name,"li") && (wave_tag(n,"ul") || wave_tag(n,"ol"))) break;
    }
    return at;
}
static const char *tag_end(const char *s)
{
    const char *e=strchr(s,'>');
    return e?e+1:s+strlen(s);
}
static int begin_document(WDocument *d,const char *url)
{
    wave_release(d);
    if(!wave_origin(url)) return 0;
    strcpy(d->base,url);
    strcpy(d->origin,url);
    d->root=new_node(d,NULL,"document");
    return d->root!=NULL;
}
int wave_parse(WDocument *d,const char *url,const char *html,int plain)
{
    if(!html || strlen(html)>WAVE_DOCUMENT || !begin_document(d,url)) return 0;
    const char *s=html;
    if(!strncmp(s,"\xef\xbb\xbf",3)) s+=3;
    WNode *at=d->root;
    if(plain) {
        at=new_node(d,at,"pre");
        if(!at) return 0;
        WNode *t=new_node(d,at,"#text");
        if(!t) return 0;
        t->text=wave_string(d,s,strlen(s));
        return t->text!=NULL;
    }
    int depth=0;
    while(*s && d->nodes<WAVE_NODES) {
        if(*s!='<' || (!isalpha((unsigned char)s[1]) && !strchr("/!?",s[1]))) {
            const char *start=s++;
            while(*s && *s!='<') s++;
            WNode *n=new_node(d,at,"#text");
            if(!n || !(n->text=unescape(d,start,s-start))) break;
            continue;
        }
        ++s;
        if(!strncmp(s,"!--",3)) {
            const char *end=strstr(s+3,"-->");
            if(!end) break;
            s=end+3;continue;
        }
        if(*s=='!' || *s=='?') {s=tag_end(s);continue;}
        int closing=*s=='/';
        if(closing) s=skip(s+1);
        char name[24]={0};
        const char *start=s;
        while(name_char(*s)) s++;
        if(s==start || s-start>=(ptrdiff_t)sizeof name) {s=tag_end(s);continue;}
        memcpy(name,start,s-start);lower(name);
        if(closing) {
            at=pop_to(at,name,&depth);
            s=tag_end(s);continue;
        }
        if(!strcmp(name,"body")) at=pop_to(at,"head",&depth);
        if(!strcmp(name,"li")) at=pop_to(at,"li",&depth);
        if(wave_token("p div article section aside main header footer ul ol li table hr h1 h2 h3 h4 h5 h6 pre",name))
            at=pop_to(at,"p",&depth);
        if(!strcmp(name,"a")) at=pop_to(at,"a",&depth);
        if(!strcmp(name,"tr")) at=pop_to(at,"tr",&depth);
        if(!strcmp(name,"td") || !strcmp(name,"th")) {
            at=pop_to(at,"td",&depth);
            at=pop_to(at,"th",&depth);
        }
        int closed=0;
        int special=wave_token("script style title template iframe svg",name);
        WNode script={0};
        WNode *n=special && strcmp(name,"svg")?
                   (!strcmp(name,"script")?&script:NULL):new_node(d,at,name);
        s=wave_attributes(d,n,s,&closed);
        if(special) {
            if(!strcmp(name,"script")) d->scripted=1;
            if(closed) continue;
            char endtag[32];
            snprintf(endtag,sizeof endtag,"</%s",name);
            const char *end=s;
            for(;;) {
                end=strcasestr(end,endtag);
                if(!end) break;
                char after=end[strlen(endtag)];
                if(after=='>' || isspace((unsigned char)after)) break;
                end+=2;
            }
            if(!end) break;
            if(!strcmp(name,"title") && !d->title[0]) {
                char *title=unescape(d,s,w_min((int)(end-s),512));
                if(title) {
                    size_t used=0;
                    const char *p=skip(title);
                    while(*p && used<sizeof d->title-1) {
                        if(isspace((unsigned char)*p)) {p=skip(p);if(*p) d->title[used++]=' ';}
                        else d->title[used++]=*p++;
                    }
                    d->title[used]=0;
                }
            } else if(!strcmp(name,"svg") && n) {
                if(end-s<=65536) n->text=wave_string(d,s,end-s);
                else d->truncated=1;
            } else if(!strcmp(name,"style")) wave_stylesheet(d,s,end-s);
            else if(!strcmp(name,"script") && d->nscripts<WS_SCRIPTS) {
                const char *type=wave_attr(&script,"type");
                if(!*type || !strcasecmp(type,"text/javascript") ||
                   !strcasecmp(type,"application/javascript")) {
                    int i=d->nscripts;
                    if(wave_has(&script,"src")) {
                        const char *url=resolve(d,wave_attr(&script,"src"));
                        if(url) d->scripts[d->nscripts++].url=url;
                    } else if(end>s && end-s<=WS_CODE_LIMIT-d->script_bytes) {
                        d->scripts[i].code=wave_string(d,s,end-s);
                        if(d->scripts[i].code) {d->nscripts++;d->script_bytes+=(int)(end-s);}
                    }
                }
            }
            s=tag_end(end);continue;
        }
        if(!n) break;
        if(!strcmp(name,"base") && !d->has_base) {
            const char *base=resolve(d,wave_attr(n,"href"));
            if(base) {strcpy(d->base,base);d->has_base=1;}
        }
        if(!closed && !wave_token("area base br col embed hr img input link meta param source track wbr",name)) {
            if(depth<WAVE_DEPTH) {++depth;at=n;}
            else d->truncated=1;
        }
    }
    if(*s && d->nodes>=WAVE_NODES) d->truncated=1;
    connect_nodes(d,d->root);
    return 1;
}
int wave_direct(WDocument *d,const char *url,int kind)
{
    if(kind<W_IMAGE || kind>W_AUDIO || !begin_document(d,url)) return 0;
    WNode *n=new_node(d,d->root,kind==W_IMAGE?"img":kind==W_VIDEO?"video":"audio");
    if(!n) return 0;
    d->direct=1;
    resource(d,n,kind,url);
    const char *part=strrchr(url,'/');
    part=part?part+1:url;
    snprintf(d->title,sizeof d->title,"%.*s",w_min(180,(int)strcspn(part,"?#")),part);
    return 1;
}
int wave_anchor(const WDocument *d,const char *id)
{
    if(!id || !*id) return 0;
    WNode *n=d->root;
    while(n) {
        if(n->y>=0 && (!strcmp(wave_attr(n,"id"),id) ||
           (wave_tag(n,"a") && !strcmp(wave_attr(n,"name"),id)))) return n->y;
        if(n->first) {n=n->first;continue;}
        while(n && !n->next) n=n->parent;
        if(n) n=n->next;
    }
    return 0;
}

/* Script mutations use the same arena as the parser. Cap every operation,
 * reuse text and attribute buffers, and never parse text as markup. */
int wave_dom_text(WDocument *d,WNode *node,const char *value)
{
    size_t length=strlen(value);
    if(!node || node==d->root || length>=WS_VALUE || node->asset>=0) return 0;
    WNode *t=wave_tag(node,"#text")?node:node->first;
    if(t && t->text && !t->next && !strcmp(t->text,value)) return 0;
    if(t!=node && (!t || !wave_tag(t,"#text") || !t->text || t->next)) {
        t=new_node(d,NULL,"#text");
        if(!t) return 0;
        t->parent=node;
    }
    if(length>=t->text_room) {
        unsigned cap=32;
        while(cap<=length) cap*=2;
        char *copy=wave_alloc(d,cap);
        if(!copy) return 0;
        t->text=copy;t->text_room=cap;
    }
    t->visual=NULL;
    memcpy((char *)t->text,value,length+1);
    if(node!=t) {
        if(node->first!=t) {
            WNode *child=node->first;
            while(child) {
                WNode *next=child->next;
                child->parent=child->next=child->previous=NULL;
                child=next;
            }
        }
        node->first=node->last=t;
    }
    return 1;
}
int wave_dom_setattr(WDocument *d,WNode *node,const char *key,const char *value)
{
    size_t length=strlen(value);
    if(!node || !wave_token("style class hidden open src poster value id href lang dir width height",key) || length>=WS_VALUE) return 0;
    WAttr *a=get_attr(node,key);
    if(!strcmp(key,"open")) {
        int on=strcmp(value,"0")!=0;
        if(wave_has(node,"open")==on) return 0;
        node->open_override=(unsigned char)(1+on);
        return 1;
    }
    if(!strcmp(key,"hidden")) {
        int hidden=strcmp(value,"0")!=0;
        if(wave_has(node,"hidden")==hidden) return 0;
        node->hidden_override=(unsigned char)(1+hidden);
        return 1;
    }
    if(a && !strcmp(a->value,value)) return 0;
    if(!a) {
        a=wave_alloc(d,sizeof *a);
        if(!a || !(a->name=wave_string(d,key,strlen(key)))) return 0;
        a->next=node->attrs;
    }
    if(length>=a->writable) {
        size_t cap=32;
        while(cap<=length) cap*=2;
        char *buffer=wave_alloc(d,cap);
        if(!buffer) return 0;
        if(!a->value) node->attrs=a;
        a->value=buffer;a->writable=cap;
    }
    memcpy(a->value,value,length+1);
    if(!strcmp(key,"style")) wave_discard_style(d,node);
    if(!strcmp(key,"href") && wave_tag(node,"a")) node->link=a->value;
    if(node->asset>=0) {
        WAsset *asset=d->assets+node->asset;
        if(!strcmp(key,"src")) {asset->src=a->value;asset->alternatives=0;asset->picture=NULL;}
        if(!strcmp(key,"poster")) asset->poster=a->value;
    }
    return 1;
}

/* Creation and reparenting are data-only operations. Keep the declared
 * depth bound even when moving an existing subtree repeatedly. */
WNode *wave_dom_create(WDocument *d,const char *tag)
{
    if(!wave_token("#text a abbr article aside b blockquote br button center code div em "
                   "figure figcaption footer h1 h2 h3 h4 h5 h6 header hr i li main mark "
                   "nav ol p pre section small span strong sub sup ul u img video audio canvas "
                   "label input table tr td th",tag)) return NULL;
    WNode *node=new_node(d,NULL,tag);
    if(!node) return NULL;
    if(!strcmp(tag,"#text")) node->text="";
    int kind=wave_tag(node,"video")?W_VIDEO:wave_tag(node,"audio")?W_AUDIO:
             wave_tag(node,"img")?W_IMAGE:0;
    if(kind) resource(d,node,kind,NULL);
    return node;
}
static int fits_tree(const WNode *n,int levels)
{
    if(levels<0) return 0;
    for(const WNode *c=n->first;c;c=c->next)
        if(!fits_tree(c,levels-1)) return 0;
    return 1;
}
int wave_dom_move(WDocument *d,WNode *node,WNode *parent,WNode *before)
{
    if(!node || node==d->root || node==before || wave_tag(parent,"#text") ||
       (before && (!parent || before->parent!=parent))) return 0;
    int levels=WAVE_DEPTH;
    for(WNode *p=parent;p;p=p->parent) {
        if(node==p || --levels<0) return 0;
    }
    if(parent && !fits_tree(node,levels)) return 0;
    WNode *old=node->parent;
    if(old) {
        WNode *prev=NULL,*it=old->first;
        while(it && it!=node) {prev=it;it=it->next;}
        if(!it) return 0;
        if(prev) prev->next=node->next;
        else old->first=node->next;
        if(old->last==node) old->last=prev;
        if(node->next) node->next->previous=prev;
    }
    node->parent=parent;node->next=before;node->previous=NULL;
    if(!parent) return 1;
    node->previous=before?before->previous:parent->last;
    if(node->previous) node->previous->next=node;
    else parent->first=node;
    if(before) before->previous=node;
    if(!before) parent->last=node;
    return 1;
}
