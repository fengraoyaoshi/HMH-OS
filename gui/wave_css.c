/* The small CSS cascade used by Wave. Rules are compiled once per page,
 * ordered by specificity and source order, then evaluated during reflow. */
#include "wave_doc.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <limits.h>

enum { CUSTOM=-2, RESOLVE=-3 };
enum Property {
    COLOR, BACKGROUND, BORDER, BORDER_RADIUS, DISPLAY, ALIGN, FONT_SIZE, LINE_HEIGHT,
    WIDTH, MAX_WIDTH, HEIGHT, WEIGHT, ITALIC, UNDERLINE, STRIKE, PRE, MONO,
    MIN_WIDTH, MIN_HEIGHT, ROW_GAP, COL_GAP, VERTICAL, REVERSE, WRAP, JUSTIFY, CROSS,
    GROW, BASIS, GRID, GRADIENT, BG_COLOR,
    MARGIN, M_RIGHT, M_BOTTOM, M_LEFT, PADDING, P_RIGHT, P_BOTTOM, P_LEFT
};
enum { INVALID=INT_MIN, AUTO=INT_MIN+1, EM=100000, REM=200000, VW=300000, VH=400000 };
typedef struct Decl Decl;
typedef struct WTokens WTokens;
struct WTokens { WTokens *next; char name[64],value[320]; };
struct Decl {
    Decl *next;
    int prop,val;
    union { WGrid *grid; WTokens *tokens; WGradient *gradient; };
};
typedef union GridSlot GridSlot;
union GridSlot { WGrid data; WGradient gradient; GridSlot *next; };
/* A style update must not spend more of the document arena every frame.
 * Only node-owned declarations may return to these per-document pools. */
void wave_discard_style(WDocument *d,WNode *node)
{
    Decl *list=node->inline_style;
    node->inline_style=NULL;
    while(list) {
        Decl *next=list->next;
        if(list->prop==CUSTOM || list->prop==RESOLVE) {
            WTokens *t=list->tokens;t->next=d->recycle_tokens;d->recycle_tokens=t;
        } else if(list->prop==GRID || list->prop==GRADIENT) {
            GridSlot *slot=list->prop==GRID?(GridSlot *)list->grid:(GridSlot *)list->gradient;
            slot->next=d->recycle_grid;d->recycle_grid=slot;
        }
        list->next=d->recycle_decl;d->recycle_decl=list;
        list=next;
    }
}
static Decl *new_declaration(WDocument *d)
{
    Decl *a=d->recycle_decl;
    if(!a) return wave_alloc(d,sizeof *a);
    d->recycle_decl=a->next;
    *a=(Decl){0};
    return a;
}
struct WRule {
    WRule *next;
    Decl *props;
    char *parts[4];
    int count,weight,minimum,maximum,min_h,max_h;
    unsigned char direct[4];
};
static char *trim(char *s)
{
    while(isspace((unsigned char)*s)) ++s;
    size_t n=strlen(s);
    while(n && isspace((unsigned char)s[n-1])) s[--n]=0;
    return s;
}
static int color(const char *s)
{
    static const struct { const char *name; int value; } colors[]={
        {"black",0},{"white",0xffffff},{"silver",0xc0c0c0},{"gray",0x808080},
        {"grey",0x808080},{"red",0xff0000},{"green",0x008000},{"blue",0x0000ff},
        {"lime",0x00ff00},{"yellow",0xffff00},{"orange",0xffa500},{"purple",0x800080},
        {"teal",0x008080},{"navy",0x000080},{"aqua",0xffff},{"cyan",0xffff},
        {"pink",0xffc0cb},{"slategray",0x708090},{"whitesmoke",0xf5f5f5},
        {"transparent",WAVE_TRANSPARENT},{NULL,0}
    };
    if(!strncasecmp(s,"light-dark(",11)) {
        s+=11;
        while(isspace((unsigned char)*s)) ++s;
    }
    if(*s=='#') {
        ++s;
        size_t n=strspn(s,"0123456789abcdefABCDEF");
        if(n!=3 && n!=6 && n!=4 && n!=8) return INVALID;
        long v=strtol(s,NULL,16);
        if(n==4 || n==8) {
            int shift=n==4?4:8;
            if(!(v&((1<<shift)-1))) return WAVE_TRANSPARENT;
            v>>=shift;n=n==4?3:6;
        }
        if(n==3) return (int)(((v&0xf00)<<8)|((v&0xf0)<<4)|(v&15))*17;
        return (int)v;
    }
    if(!strncasecmp(s,"rgb(",4) || !strncasecmp(s,"rgba(",5)) {
        s=strchr(s,'(')+1;
        int value=0;
        for(int i=0;i<3;i++) {
            s+=strspn(s," ,\t");
            char *end;
            long x=strtol(s,&end,10);
            if(s==end || x<0 || x>255) return INVALID;
            value=(value<<8)|(int)x;
            s=end;
        }
        return value;
    }
    size_t len=strcspn(s," \t\r\n!");
    for(int i=0;colors[i].name;i++)
        if(len==strlen(colors[i].name) && !strncasecmp(s,colors[i].name,len)) return colors[i].value;
    return INVALID;
}
int wave_color(const char *s) { return color(s); }
static int length(const char *s)
{
    if(!strcasecmp(s,"auto")) return AUTO;
    char *end;
    double v=strtod(s,&end);
    if(end==s || !isfinite(v) || v<0 || v>8192) return INVALID;
    if(*end=='%') return -(int)(fmin(1000,v)+0.5);
    if(!strncasecmp(end,"rem",3)) return REM+(int)(fmin(v,100)*100+0.5);
    if(!strncasecmp(end,"em",2)) return EM+(int)(fmin(v,100)*100+0.5);
    if(!strncasecmp(end,"vw",2)) return VW+(int)(fmin(v,500)*100+0.5);
    if(!strncasecmp(end,"vh",2)) return VH+(int)(fmin(v,500)*100+0.5);
    if(!strncasecmp(end,"pt",2)) return (int)(v*4/3+0.5);
    if(!*end || isspace((unsigned char)*end) || !strncasecmp(end,"px",2)) return (int)(v+0.5);
    return INVALID;
}
static int pixels(int v,int parent)
{
    if(v==INVALID || v==AUTO) return 0;
    if(v>=VW) return 0;
    if(v>=REM) return ((v-REM)*16+50)/100;
    if(v>=EM) return ((v-EM)*parent+50)/100;
    if(v<0) return (-v*parent+50)/100;
    return v;
}
static Decl *add(WDocument *d,Decl **tail,int prop,int val)
{
    if(val==INVALID) return NULL;
    Decl *a=new_declaration(d);
    if(!a) return NULL;
    a->prop=prop;a->val=val;
    (*tail)->next=a;
    *tail=a;
    return a;
}
static void shorthand(WDocument *d,Decl **tail,int prop,char *s)
{
    int box[4]={0},n=0;
    for(char *p=s;*p && n<4;) {
        p+=strspn(p," \t\r\n");
        if(!*p) break;
        char *end=p+strcspn(p," \t\r\n");
        if(*end) *end++=0;
        box[n++]=length(p);p=end;
    }
    if(!n) return;
    if(n==1) box[1]=box[0];
    if(n<3) box[2]=box[0];
    if(n<4) box[3]=box[1];
    for(int i=0;i<4;i++) add(d,tail,prop+i,box[i]);
}
/* Fractional and fixed columns, including a responsive repeat(auto-fit,
 * minmax(..., 1fr)). Unsupported expressions become one fluid column. */
static int grid_track(const char **cursor,int *minimum)
{
    const char *p=*cursor;
    p+=strspn(p," \t\r\n");
    int fn=!strncmp(p,"minmax(",7);
    if(fn) {
        const char *comma=strchr(p+7,',');
        if(!comma) return 0;
        int v=pixels(length(p+7),16);
        *minimum=w_clamp(v,0,4096);
        p=comma+1;p+=strspn(p," \t\r\n");
    }
    int track=-100;
    if(!strncmp(p,"auto",4)) p+=4;
    else {
        char *end;
        double units=strtod(p,&end);
        if(end==p || !isfinite(units) || units<0 || units>8192) return 0;
        p=end;
        if(!strncmp(p,"fr",2)) {track=-w_clamp((int)(units*100+.5),1,10000);p+=2;}
        else if(!strncmp(p,"px",2)) {track=w_max(1,(int)(units+.5));p+=2;}
        else if(!strncmp(p,"rem",3)) {track=w_clamp((int)(units*16+.5),1,8192);p+=3;}
        else return 0;
    }
    if(fn) {
        p+=strspn(p," \t\r\n");
        if(*p!=')') return 0;
        p++;
    }
    *cursor=p;
    return track;
}
static WGrid *grid_columns(WDocument *d,const char *p)
{
    WGrid tmp={0};
    if(!strncmp(p,"repeat(",7)) {
        p+=7;p+=strspn(p," \t\r\n");
        if(!strncmp(p,"auto-fill",9) || !strncmp(p,"auto-fit",8)) {
            tmp.automatic=1;tmp.count=W_COLUMNS;
        } else {
            long n=strtol(p,NULL,10);
            if(n<1 || n>W_COLUMNS) return NULL;
            tmp.count=(int)n;
        }
        p=strchr(p,',');
        if(!p) return NULL;
        ++p;
        int v=grid_track(&p,&tmp.minimum);
        if(!v) return NULL;
        for(int i=0;i<tmp.count;i++) tmp.tracks[i]=v;
    } else {
        while(*p && tmp.count<W_COLUMNS) {
            int v=grid_track(&p,&tmp.minimum);
            if(!v) return NULL;
            tmp.tracks[tmp.count++]=v;
            p+=strspn(p," \t\r\n");
        }
    }
    if(!tmp.count) return NULL;
    GridSlot *slot=d->recycle_grid;
    if(slot) d->recycle_grid=slot->next;
    else slot=wave_alloc(d,sizeof *slot);
    if(!slot) return NULL;
    slot->data=tmp;
    return &slot->data;
}
#include "wave_gradient.inc"
static Decl *parse_declarations(WDocument *d,char *s)
{
    Decl root={0},*tail=&root;
    for(int count=0;*s && count<80;count++) {
        char *k=s;
        s+=strcspn(s,";");
        if(*s) *s++=0;
        char *v=strchr(k,':');
        if(!v) continue;
        *v++=0;k=trim(k);
        char *important=strchr(v,'!');
        if(important) *important=0;
        v=trim(v);
        if(!*v) continue;
        int custom=k[0]=='-' && k[1]=='-';
        if(custom || strstr(v,"var(")) {
            if(strlen(k)>=64 || strlen(v)>=320) continue;
            WTokens *tokens=d->recycle_tokens;
            if(tokens) d->recycle_tokens=tokens->next;
            else tokens=wave_alloc(d,sizeof *tokens);
            if(!tokens) break;
            strcpy(tokens->name,k);strcpy(tokens->value,v);
            Decl *a=add(d,&tail,custom?CUSTOM:RESOLVE,0);
            if(!a) break;
            a->tokens=tokens;
            continue;
        }
        for(char *q=k;*q;q++) *q=(char)tolower((unsigned char)*q);
        for(char *q=v;*q;q++) *q=(char)tolower((unsigned char)*q);
#define IS(x) (!strcmp(k,(x)))
#define VAL(x) (!strcmp(v,(x)))
#define SET(p,x) add(d,&tail,(p),(x))
        if(IS("color")) SET(COLOR,color(v));
        else if(IS("background-color")) SET(BG_COLOR,color(v));
        else if(IS("background-image") || (IS("background") && !strncmp(v,"linear-gradient(",16)))
            add_gradient(d,&tail,v);
        else if(IS("background")) SET(BACKGROUND,VAL("none")?(int)WAVE_TRANSPARENT:color(v));
        else if(IS("border") || IS("border-color")) {
            const char *code=strchr(v,'#');
            if(VAL("none") || VAL("0")) SET(BORDER,WAVE_TRANSPARENT);
            else SET(BORDER,color(code?code:v));
        } else if(IS("border-radius")) SET(BORDER_RADIUS,length(v));
        else if(IS("display")) {
            if(VAL("none")) SET(DISPLAY,WD_NONE);
            else if(VAL("inline") || VAL("inline-block")) SET(DISPLAY,WD_INLINE);
            else if(VAL("block")) SET(DISPLAY,WD_BLOCK);
            else if(VAL("grid") || VAL("inline-grid")) SET(DISPLAY,WD_GRID);
            else if(VAL("flex") || VAL("inline-flex")) SET(DISPLAY,WD_FLEX);
            else if(VAL("table-row")) SET(DISPLAY,WD_ROW);
        } else if(IS("grid-template-columns")) {
            WGrid *grid=grid_columns(d,v);
            if(grid) {
                Decl *a=add(d,&tail,GRID,0);
                if(a) a->grid=grid;
            }
        } else if(IS("gap") || IS("grid-gap")) {
            const char *col=v+strcspn(v," \t\r\n");
            SET(ROW_GAP,length(v));
            SET(COL_GAP,length(*col?col:v));
        } else if(IS("row-gap")) SET(ROW_GAP,length(v));
        else if(IS("column-gap")) SET(COL_GAP,length(v));
        else if(IS("flex-direction") || IS("flex-flow")) {
            SET(VERTICAL,strstr(v,"column")!=NULL);
            SET(REVERSE,strstr(v,"reverse")!=NULL);
            if(IS("flex-flow")) SET(WRAP,wave_token(v,"wrap"));
        } else if(IS("flex-wrap")) SET(WRAP,!VAL("nowrap"));
        else if(IS("justify-content")) SET(JUSTIFY,VAL("center")?1:VAL("flex-end") || VAL("end")?2:
                  VAL("space-between")?3:VAL("space-around")?4:VAL("space-evenly")?5:0);
        else if(IS("align-items")) SET(CROSS,VAL("center")?1:VAL("flex-end") || VAL("end")?2:
                  VAL("stretch")?0:3);
        else if(IS("flex-basis")) SET(BASIS,length(v));
        else if(IS("flex-grow") || IS("flex")) {
            char *end;
            double grow=strtod(v,&end);
            if(VAL("auto")) grow=1;
            if(isfinite(grow) && grow>=0 && grow<=256) SET(GROW,(int)(grow*100+.5));
            if(IS("flex") && end!=v) {
                const char *base=strrchr(v,' ');
                SET(BASIS,base && strchr(v,' ')!=base?length(base+1):0);
            }
        } else if(IS("min-width")) SET(MIN_WIDTH,length(v));
        else if(IS("min-height")) SET(MIN_HEIGHT,length(v));
        else if(IS("text-align")) SET(ALIGN,VAL("center")?1:VAL("right")?2:0);
        else if(IS("font")) {
            char *unit=v;
            while(*unit && !isdigit((unsigned char)*unit)) ++unit;
            if(*unit) {
                SET(FONT_SIZE,length(unit));
                char *slash=strchr(unit,'/');
                if(slash) {
                    char *end;
                    double f=strtod(slash+1,&end);
                    if(f>0 && f<=6 && (!*end || isspace((unsigned char)*end)))
                        SET(LINE_HEIGHT,EM+(int)(f*100+0.5));
                    else SET(LINE_HEIGHT,length(slash+1));
                }
            }
            if(strstr(v,"bold")) SET(WEIGHT,1);
            if(strstr(v,"italic")) SET(ITALIC,1);
            SET(MONO,strstr(v,"mono")!=NULL);
        }
        else if(IS("font-size")) SET(FONT_SIZE,VAL("small")?13:VAL("large")?19:length(v));
        else if(IS("line-height")) {
            int value=length(v);
            char *end;
            double n=strtod(v,&end);
            if(!*end && n>0 && n<=6) value=EM+(int)(n*100+0.5);
            SET(LINE_HEIGHT,value);
        } else if(IS("width")) SET(WIDTH,length(v));
        else if(IS("max-width")) SET(MAX_WIDTH,length(v));
        else if(IS("height")) SET(HEIGHT,length(v));
        else if(IS("font-weight")) SET(WEIGHT,VAL("bold") || VAL("bolder") || strtol(v,NULL,10)>=600);
        else if(IS("font-style")) SET(ITALIC,VAL("italic") || VAL("oblique"));
        else if(IS("font-family")) SET(MONO,strstr(v,"mono")!=NULL);
        else if(IS("text-decoration")) {
            SET(UNDERLINE,strstr(v,"underline")!=NULL);
            SET(STRIKE,strstr(v,"line-through")!=NULL);
        } else if(IS("white-space")) SET(PRE,!strncmp(v,"pre",3));
        else if(IS("margin") || IS("padding")) shorthand(d,&tail,IS("margin")?MARGIN:PADDING,v);
        else {
            const char *suffix=strchr(k,'-');
            if(!suffix || (strncmp(k,"margin-",7) && strncmp(k,"padding-",8))) continue;
            int off=!strcmp(suffix,"-top")?0:!strcmp(suffix,"-right")?1:
                !strcmp(suffix,"-bottom")?2:!strcmp(suffix,"-left")?3:-1;
            if(off>=0) SET((*k=='m'?MARGIN:PADDING)+off,length(v));
        }
#undef IS
#undef VAL
#undef SET
    }
    return root.next;
}

#include "wave_selector.inc"
static int matches(const WNode *n,const WRule *r)
{
    if(!match_one(n,r->parts[r->count-1])) return 0;
    for(int i=r->count-2;i>=0;i--) {
        if(r->direct[i+1]==2) {
            n=n->previous;
            while(n && wave_tag(n,"#text")) n=n->previous;
        } else n=n->parent;
        if(!r->direct[i+1]) while(n && !match_one(n,r->parts[i])) n=n->parent;
        if(!n || !match_one(n,r->parts[i])) return 0;
    }
    return 1;
}
static void selector(WDocument *d,char *s,Decl *props,int min,int max,int min_h,int max_h)
{
    if(!props || d->nrules>=WAVE_RULES) return;
    s=trim(s);
    if(!*s || strlen(s)>180 || strpbrk(s,"@")) return;
    WRule spec={.props=props,.minimum=min,.maximum=max,.min_h=min_h,.max_h=max_h};
    while(*s) {
        s+=strspn(s," \t\n\r\f");
        if(!*s) break;
        if(spec.count>=4) return;
        if(*s=='>' || *s=='+') {
            spec.direct[spec.count]=*s=='+'?2:1;
            s++;s+=strspn(s," \t\r\n\f");
        }
        if(!*s) return;
        char *part=s;
        s+=strcspn(s," >+\t\r\n\f");
        if(s==part) return;
        if(*s=='>' || *s=='+') {
            if(spec.count>=3) return;
            spec.direct[spec.count+1]=*s=='+'?2:1;
        }
        if(*s) *s++=0;
        if(isalpha((unsigned char)*part)) spec.weight++;
        for(char *q=part;*q;q++) {
            if(*q=='[') {
                spec.weight+=10;
                q=strchr(q,']');
                if(!q) return;
            } else spec.weight+=*q=='#'?100:(*q=='.' || *q==':')?10:0;
        }
        spec.parts[spec.count++]=part;
    }
    if(!spec.count) return;
    WRule *r=wave_alloc(d,sizeof *r);
    if(!r) return;
    *r=spec;
    WRule **at=&d->rules;
    while(*at && (*at)->weight<=r->weight) at=&(*at)->next;
    r->next=*at;
    *at=r;
    d->nrules++;
}
static void rules(WDocument *d,char *s,int min,int max,int min_h,int max_h,int nesting)
{
    while(*s && d->nrules<WAVE_RULES) {
        s+=strspn(s," \t\n\r;");
        char *head=s;
        s+=strcspn(s,"{;");
        if(!*s) break;
        if(*s==';') {s++;continue;}
        *s++=0;head=trim(head);
        char *block=s;
        int level=1;
        while(*s && level) {
            if(*s=='{') level++;
            else if(*s=='}') level--;
            s++;
        }
        if(level) break;
        s[-1]=0;
        if(*head=='@') {
            if(nesting<2 && !strncmp(head,"@media",6) && !strstr(head,"print")) {
                int a=min,b=max;
                const char *low=strstr(head,"min-width"),*high=strstr(head,"max-width");
                if(low && (low=strchr(low,':'))) a=w_max(min,w_clamp((int)strtol(low+1,NULL,10),0,8192));
                if(high && (high=strchr(high,':'))) b=w_min(max,w_clamp((int)strtol(high+1,NULL,10),0,8192));
                int c=min_h,e=max_h;
                low=strstr(head,"min-height");high=strstr(head,"max-height");
                if(low && (low=strchr(low,':'))) c=w_max(min_h,w_clamp((int)strtol(low+1,NULL,10),0,8192));
                if(high && (high=strchr(high,':'))) e=w_min(max_h,w_clamp((int)strtol(high+1,NULL,10),0,8192));
                rules(d,block,a,b,c,e,nesting+1);
            }
            continue;
        }
        Decl *props=parse_declarations(d,block);
        for(char *next=head;*next && d->nrules<WAVE_RULES;) {
            char *start=next;
            next+=strcspn(next,",");
            if(*next) *next++=0;
            selector(d,start,props,min,max,min_h,max_h);
        }
    }
}
void wave_stylesheet(WDocument *d,const char *css,size_t len)
{
    if(!css || !len || d->nrules>=WAVE_RULES) return;
    if(len>131072) {len=131072;d->truncated=1;}
    char *copy=wave_string(d,css,len);
    if(!copy) return;
    char *p=copy,*out=copy;
    while(*p) {
        if(!strncmp(p,"/*",2)) {
            char *q=strstr(p+2,"*/");
            if(!q) break;
            p=q+2;
        } else *out++=*p++;
    }
    *out=0;
    rules(d,copy,0,INT_MAX,0,INT_MAX,0);
    if(d->nrules>=WAVE_RULES) d->truncated=1;
}
static void set_flag(WStyle *st,int flag,int on)
{
    if(on) st->flags|=flag;
    else st->flags&=~flag;
}
#include "wave_vars.inc"
static void apply(WDocument *doc,WStyle *st,int parent_font,const Decl *list)
{
    for(;list;list=list->next) {
        int v=list->val,prop=list->prop;
        if(prop==RESOLVE) {
            Decl *resolved=substitute(doc,st,list->tokens);
            if(resolved) {
                apply(doc,st,parent_font,resolved);
                WNode temp={.inline_style=resolved};
                wave_discard_style(doc,&temp);
            }
            continue;
        }
        if(v>=VW && prop>=BORDER_RADIUS && prop!=BG_COLOR) {
            int dim=v>=VH?doc->view_height:doc->width;
            int factor=v>=VH?v-VH:v-VW;
            int zoom=doc->zoom>0?doc->zoom:100;
            v=(int)((int64_t)dim*factor/(100*zoom));
        }
        if(prop>=MARGIN) {
            int *edges=prop>=PADDING?st->padding:st->margin;
            if(prop==M_LEFT) st->center=v==AUTO;
            edges[(prop-MARGIN)%4]=w_clamp(pixels(v,st->font),0,240);
            continue;
        }
        switch(prop) {
        case COLOR: if(v!=WAVE_TRANSPARENT) st->fg=v;break;
        case BACKGROUND: st->bg=v;st->gradient.count=0;break;
        case BG_COLOR: st->bg=v;break;
        case GRADIENT: st->gradient=*list->gradient;break;
        case BORDER: st->border=v;break;
        case BORDER_RADIUS: st->radius=w_clamp(pixels(v,st->font),0,48);break;
        case DISPLAY: st->display=v;break;
        case ALIGN: st->align=v;break;
        case FONT_SIZE: st->font=w_clamp(pixels(v,parent_font),9,48);break;
        case LINE_HEIGHT: st->line=w_clamp(pixels(v,st->font),0,144);break;
        case GRID: st->grid=*list->grid;break;
        case ROW_GAP: case COL_GAP: st->gaps[prop-ROW_GAP]=w_clamp(pixels(v,st->font),0,512);break;
        case VERTICAL: st->vertical=v;break;
        case REVERSE: st->reverse=v;break;
        case WRAP: st->wrap=v;break;
        case JUSTIFY: st->justify=v;break;
        case CROSS: st->cross=v;break;
        case GROW: st->grow=v;break;
        case BASIS: st->basis=v==AUTO?0:v<0?v:w_clamp(pixels(v,st->font),0,8192);break;
        case MIN_WIDTH: st->min_width=v==AUTO?0:v<0?v:w_clamp(pixels(v,st->font),0,8192);break;
        case MIN_HEIGHT: st->min_height=w_clamp(pixels(v,st->font),0,8192);break;
        case WIDTH: st->width=v==AUTO?0:v<0?v:pixels(v,st->font);break;
        case MAX_WIDTH: st->max_width=v==AUTO?0:v<0?v:pixels(v,st->font);break;
        case HEIGHT: st->height=v==AUTO || v<0?0:pixels(v,st->font);break;
        case WEIGHT: set_flag(st,W_BOLD,v);break;
        case ITALIC: set_flag(st,W_ITALIC,v);break;
        case UNDERLINE: set_flag(st,W_UNDERLINE,v);break;
        case STRIKE: set_flag(st,W_STRIKE,v);break;
        case PRE: set_flag(st,W_PRE,v);break;
        case MONO: set_flag(st,W_MONO,v);break;
        }
    }
}

WStyle wave_style(WDocument *d,WNode *n,const WStyle *parent)
{
    const char *tag=n->name;
    WStyle st={
        .fg=parent->fg,.bg=WAVE_TRANSPARENT,.border=WAVE_TRANSPARENT,
        .font=parent->font,.flags=parent->flags,.align=parent->align,
        .line=parent->line,.display=WD_INLINE
    };
    if(wave_token("head meta link title script style base source track template option param area map",tag) ||
       wave_has(n,"hidden") || (wave_tag(n,"input") && !strcasecmp(wave_attr(n,"type"),"hidden"))) {
        st.display=WD_NONE;return st;
    }
    if(wave_token("document html body div main header footer section article nav aside p pre "
                  "h1 h2 h3 h4 h5 h6 ul ol li dl dt dd blockquote figure figcaption details "
                  "summary address form fieldset legend table thead tbody tfoot th td hr center "
                  "video audio img picture",tag)) st.display=WD_BLOCK;
    if(wave_tag(n,"tr")) st.display=WD_ROW;
    if(!strcasecmp(wave_attr(n,"dir"),"rtl")) {
        st.flags|=W_RTL;
        if(!st.align) st.align=2;
    } else if(!strcasecmp(wave_attr(n,"dir"),"ltr")) st.flags&=~W_RTL;
    if(wave_tag(n,"a") && n->link) {st.fg=0x0367c8;st.flags|=W_UNDERLINE;}
    if(wave_token("strong b th summary dt",tag)) st.flags|=W_BOLD;
    if(wave_token("i em cite",tag)) st.flags|=W_ITALIC;
    if(wave_token("u ins",tag)) st.flags|=W_UNDERLINE;
    if(wave_token("s del strike",tag)) st.flags|=W_STRIKE;
    if(wave_tag(n,"center")) st.align=1;
    if(wave_tag(n,"small")) st.font=w_max(11,(st.font*8)/10);
    if(wave_tag(n,"mark")) st.bg=0xffe99e;
    if(tag[0]=='h' && tag[1]>='1' && tag[1]<='6' && !tag[2]) {
        static const int sizes[]={32,25,21,18,16,14};
        st.font=sizes[tag[1]-'1'];
        st.flags|=W_BOLD;
        st.margin[0]=16;st.margin[2]=9;
    }
    if(wave_token("p ul ol dl blockquote figure pre hr",tag)) {
        st.margin[0]=6;st.margin[2]=10;
    }
    if(wave_token("img video audio",tag)) st.margin[2]=8;
    if(wave_token("ul ol dd",tag)) st.padding[3]=24;
    if(wave_tag(n,"li")) st.margin[2]=4;
    if(wave_token("td th",tag)) {
        for(int i=0;i<4;i++) st.padding[i]=6;
        st.border=0xd0dce7;
        if(wave_tag(n,"th")) st.bg=0xe9f1f9;
    }
    if(wave_tag(n,"blockquote")) {st.fg=0x485f72;st.padding[3]=16;}
    if(wave_token("code pre kbd samp",tag)) {
        st.flags|=W_MONO;st.bg=0xeaf1f7;st.fg=0x164267;
        if(wave_tag(n,"pre")) {
            st.flags|=W_PRE;
            st.radius=8;
            for(int i=0;i<4;i++) st.padding[i]=10;
        }
    }
    int fg=color(wave_attr(n,"color")),bg=color(wave_attr(n,"bgcolor"));
    if(fg>=0 && (unsigned)fg<WAVE_TRANSPARENT) st.fg=(unsigned)fg;
    if(bg>=0) st.bg=(unsigned)bg;
    int w=length(wave_attr(n,"width")),h=length(wave_attr(n,"height"));
    if(w!=INVALID && w!=AUTO) st.width=w<0?w:pixels(w,st.font);
    if(h>0) st.height=pixels(h,st.font);
    if(!strcasecmp(wave_attr(n,"align"),"center")) st.align=1;
    if(!strcasecmp(wave_attr(n,"align"),"right")) st.align=2;
    const Decl *cascade[WAVE_RULES+1];
    int count=0;
    for(const WRule *r=d->rules;r;r=r->next)
        if(d->width>=r->minimum && d->width<=r->maximum && d->view_height>=r->min_h &&
           d->view_height<=r->max_h && matches(n,r))
            cascade[count++]=r->props;
    WAttr *a=n->attrs;
    while(a && strcmp(a->name,"style")) a=a->next;
    if(a && !n->inline_style) {
        char mutable[WS_VALUE];
        size_t size=strlen(a->value);
        char *copy=size<sizeof mutable?memcpy(mutable,a->value,size+1):wave_string(d,a->value,size);
        if(copy) {
            Decl *decl=parse_declarations(d,copy);
            if(!decl) {
                decl=new_declaration(d);
                if(decl) decl->prop=-1;
            }
            n->inline_style=decl;
        }
    }
    if(n->inline_style) cascade[count++]=n->inline_style;
    st.nvars=parent->nvars;
    memcpy(st.vars,parent->vars,(size_t)st.nvars*sizeof(*st.vars));
    for(int i=0;i<count;i++)
        for(const Decl *p=cascade[i];p;p=p->next)
            if(p->prop==CUSTOM) variable(&st,p->tokens);
    for(int i=0;i<count;i++) apply(d,&st,parent->font,cascade[i]);
    return st;
}
