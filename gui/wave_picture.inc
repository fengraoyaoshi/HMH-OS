/* Choose a source for a 1x display from bounded picture/srcset candidates.
 * Width descriptors use the actual layout box. The first matching source
 * group wins, including min/max width and an optional supported MIME type. */
static int picture_condition(const char *media,const char *key,int fallback)
{
    const char *p=strcasestr(media,key);
    if(!p || !(p=strchr(p,':'))) return fallback;
    char *end;
    long px=strtol(p+1,&end,10);
    if(end==p+1 || px<0 || px>32768 || strncasecmp(end,"px",2)) return fallback;
    return (int)px;
}
static void picture_set(WDocument *d,const WNode *n,WPicture ***last,int *left)
{
    const char *type=wave_attr(n,"type"),*media=wave_attr(n,"media");
    if(*type && !wave_token("image/avif image/jpeg image/png image/webp image/bmp image/svg+xml image/gif",type))
        return;
    if(strcasestr(media,"print")) return;
    int min=picture_condition(media,"min-width",0);
    int max=picture_condition(media,"max-width",32768);
    const char *p=wave_attr(n,"srcset");
    if(!*p) p=wave_attr(n,"data-srcset");
    for(int i=0;*p && *left && i<32;i++) {
        p+=strspn(p,", \t\r\n\f");
        const char *url=p;
        size_t len=strcspn(p," \t\r\n\f");
        p+=len;
        int width=-100;
        if(len && url[len-1]==',') --len;
        else {
            p=skip(p);
            if(*p && *p!=',') {
                char *end;
                double q=strtod(p,&end);
                const char *sep=p+strcspn(p,",");
                if(end==p || !(*end=='x' || *end=='w') || !(q>0 && q<=32768) ||
                   (*end=='x' && q>32) || skip(end+1)!=sep) {
                    p=sep;
                    continue;
                }
                width=*end=='w'?w_max(1,(int)q):-w_max(1,(int)(q*100+.5));
                p=sep;
            }
        }
        if(!len || len>=WAVE_URL) continue;
        char text[WAVE_URL];
        memcpy(text,url,len);text[len]=0;
        const char *ref=resolve(d,text);
        if(!ref) continue;
        WPicture *v=wave_alloc(d,sizeof *v);
        if(!v) return;
        *v=(WPicture){.group=n,.url=ref,.width=width,.minimum=min,.maximum=max};
        **last=v;*last=&v->next;
        --*left;
    }
}
static void picture_sources(WDocument *d,WAsset *a,WNode *n)
{
    int left=16;
    WPicture **last=&a->picture;
    if(wave_tag(n->parent,"picture"))
        for(WNode *s=n->parent->first;s && s!=n && left>2;s=s->next)
            if(wave_tag(s,"source")) picture_set(d,s,&last,&left);
    picture_set(d,n,&last,&left);
}
const char *wave_picture(const WAsset *a,int viewport,int width)
{
    const WPicture *best=NULL;
    int want=w_clamp(width,1,16384),current=0;
    for(const WPicture *p=a->picture;p;p=p->next) {
        if(best && p->group!=best->group) break;
        if(viewport<p->minimum || viewport>p->maximum) continue;
        int px=p->width>0?p->width:(want*(-p->width)+50)/100;
        if(!best || (current<want?px>current:px>=want && px<current)) {
            best=p;current=px;
        }
    }
    return best?best->url:a->src;
}
