/* Reflow creates the same geometry used for painting, keyboard focus,
 * links, scrolling, anchor navigation, image culling and the media controls. */
#include "wave_doc.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

#define MAX_PAGE 8000000
typedef struct {
    WDocument *d;
    int left,y,width,align,rtl,allocated;
    int cursor,line,first,space;
} Flow;
static int zoom(const WDocument *d,int v)
{
    return (v*d->zoom+50)/100;
}
static int width_px(const WDocument *d,int v,int full)
{
    return v<0?(full*(-v)+50)/100:zoom(d,v);
}
static int push(WDocument *d,WBox box)
{
    if(d->nboxes>=WAVE_BOXES || box.y>MAX_PAGE) {d->truncated=1;return -1;}
    if(d->nboxes==d->capacity) {
        int cap=d->capacity?w_min(d->capacity*2,WAVE_BOXES):128;
        WBox *p=realloc(d->boxes,(size_t)cap*sizeof *p);
        if(!p) {d->truncated=1;return -1;}
        d->capacity=cap;d->boxes=p;
    }
    d->boxes[d->nboxes]=box;
    return d->nboxes++;
}
static void finish_line(Flow *f,int minimum)
{
    int line=w_max(f->line,minimum);
    if(line>0) {
        int dx=w_max(0,f->width-f->cursor);
        dx=f->align==1?dx/2:f->align==2?dx:0;
        for(int i=f->line?f->first:f->d->nboxes;i<f->d->nboxes;i++) {
            WBox *b=f->d->boxes+i;
            if(f->rtl) b->x=f->left+f->cursor-(b->x-f->left)-b->w;
            b->x+=dx;b->y+=(line-b->h)/2;
        }
        f->y+=line;
    }
    f->cursor=f->line=f->space=0;
    f->first=f->d->nboxes;
}
static void inline_box(Flow *f,WBox box,int line)
{
    int before=f->cursor?f->space:0;
    if(f->cursor && f->cursor+before+box.w>f->width) {
        finish_line(f,0);
        before=0;
    }
    if(!f->line) f->first=f->d->nboxes;
    box.x=f->left+f->cursor+before;
    box.y=f->y;
    if(push(f->d,box)<0) return;
    f->space=0;
    f->line=w_max(f->line,w_max(box.h,line));
    f->cursor+=before+box.w;
}
static int font_size(WDocument *d,const WStyle *st)
{
    return w_clamp(zoom(d,st->font),9,64);
}
static int line_height(WDocument *d,const WStyle *st)
{
    int size=font_size(d,st);
    return st->line?w_max(size+2,zoom(d,st->line)):(size*14+5)/10;
}
static int is_space(int cp)
{
    return cp==' ' || cp=='\t' || cp=='\n' || cp=='\r' || cp=='\f';
}
static int breakable(int cp)
{
    return (cp>=0x2e80 && cp<=0x9fff) || (cp>=0xf900 && cp<=0xfaff) || cp>=0x20000 || (cp>=0xac00 && cp<=0xd7ff);
}
#include "wave_rtl.inc"
static void text_run(Flow *f,WNode *node,const WStyle *st,const char *href)
{
    const char *s=node->text;
    if(!s) return;
    s=arabic_run(f->d,node);
    int size=font_size(f->d,st),line=line_height(f->d,st);
    int pre=st->flags&W_PRE;
    WBox box={.type=BOX_TEXT,.size=size,.h=size+3,.fg=st->fg,
              .bg=st->display==WD_INLINE?st->bg:WAVE_TRANSPARENT,
              .flags=st->flags,.href=href,.node=node};
    while(*s && f->y<MAX_PAGE && f->d->nboxes<WAVE_BOXES) {
        const char *start=s;
        int cp=wave_codepoint(&s);
        if(is_space(cp) && !pre) {
            f->space=wave_advance(' ',size,st->flags);
            while(is_space((unsigned char)*s)) ++s;
            continue;
        }
        if(pre && (cp=='\r' || cp=='\n')) {
            if(cp=='\r' && *s=='\n') ++s;
            finish_line(f,line);
            continue;
        }
        int width=wave_advance(cp,size,st->flags);
        while(*s && s-start<2048 && cp!='-' && cp!=0x200b) {
            const char *end=s;
            int next=wave_codepoint(&end);
            if(is_space(next) && (!pre || next=='\r' || next=='\n')) break;
            int advance=wave_advance(next,size,st->flags);
            int room=f->width-((pre || breakable(cp))?f->cursor+f->space:0);
            if(width+advance>room || breakable(cp)!=breakable(next)) break;
            width+=advance;s=end;cp=next;
        }
        box.w=width;
        box.text=start;
        box.word_gap=!!f->space;
        box.length=(size_t)(s-start);
        inline_box(f,box,line);
    }
    if(*s) f->d->truncated=1;
}
static void form_box(Flow *f,WNode *node,const WStyle *st)
{
    const char *type=wave_attr(node,"type");
    int submit=wave_tag(node,"button") || !strcasecmp(type,"submit") ||
               !strcasecmp(type,"button");
    if(!submit && *type && strcasecmp(type,"search") && strcasecmp(type,"text") &&
       strcasecmp(type,"url")) return;
    int size=font_size(f->d,st);
    const char *text=wave_attr(node,"value");
    if(submit && node->first && node->first->text) text=node->first->text;
    if(!*text) text=submit?"Go":wave_attr(node,"placeholder");
    int desired=st->width?width_px(f->d,st->width,f->width):
        submit?w_max(62,wave_measure(text,size,W_BOLD)+28):w_min(320,f->width-96);
    WBox box={.type=submit?BOX_ACTION:BOX_FIELD,.w=w_min(f->width,w_max(48,desired)),
              .h=size+22,.text=text,.size=size,.fg=st->fg,.node=node};
    inline_box(f,box,box.h+6);
}
static void media_box(Flow *f,WNode *n,const WStyle *st,int left,int available,const char *href)
{
    WDocument *d=f->d;
    WAsset *a=d->assets+n->asset;
    int w=available;
    if(!st->width && a->kind==W_IMAGE && a->w>0) w=w_min(w,zoom(d,a->w));
    if(!st->width && !a->w && a->kind==W_IMAGE) w=w_min(w,480);
    int h=st->height?zoom(d,st->height):
        a->w>0 && a->h>0?(int)((int64_t)w*a->h/a->w):a->kind==W_IMAGE?w*2/3:w*9/16;
    h=w_clamp(h,1,4096);
    if(a->kind==W_AUDIO) h=64;
    if(a->kind==W_VIDEO) h=w_max(84,h)+46;
    if(d->direct && a->kind==W_VIDEO && d->view_height>170) {
        int room=w_max(84,d->view_height-28-46);
        if(h-46>room) {
            w=w_max(1,(int)((int64_t)w*room/(h-46)));
            h=room+46;
        }
    }
    if(d->direct || st->align==1 || st->center) left+=(available-w)/2;
    else if(st->align==2) left+=available-w;
    WBox box={.type=BOX_MEDIA,.node=n,.asset=n->asset,.href=href,
              .x=left,.y=f->y,.w=w,.h=h,.radius=st->radius,
              .fg=st->fg,.bg=st->bg};
    push(d,box);
    f->y+=h;
}
static void place(Flow *,WNode *,const WStyle *,const char *);
#include "wave_columns.inc"
static void table_row(Flow *f,WNode *n,const WStyle *st,const char *href)
{
    int cols=0,max=f->y;
    for(WNode *c=n->first;c;c=c->next)
        if(wave_tag(c,"td") || wave_tag(c,"th")) cols++;
    if(!cols) return;
    int index=0;
    for(WNode *c=n->first;c;c=c->next) {
        if(!wave_tag(c,"td") && !wave_tag(c,"th")) continue;
        int x=f->width*index/cols;
        int right=f->width*(index+1)/cols;
        Flow cell={.d=f->d,.left=f->left+x,.y=f->y,.width=w_max(1,right-x),.align=st->align,.rtl=st->flags&W_RTL};
        place(&cell,c,st,href);
        finish_line(&cell,0);
        max=w_max(max,cell.y);
        ++index;
    }
    f->y=max;
}
static void list_marker(Flow *f,WNode *n,const WStyle *st)
{
    int size=font_size(f->d,st);
    if(!n->text) {
        char number[20];
        if(n->number) snprintf(number,sizeof number,"%d.",n->number);
        else strcpy(number,"\xe2\x80\xa2");
        n->text=wave_string(f->d,number,strlen(number));
    }
    if(!n->text) return;
    int w=wave_measure(n->text,size,st->flags);
    push(f->d,(WBox){.type=BOX_TEXT,.node=n,.text=n->text,.length=strlen(n->text),
        .x=f->left-w-7,.y=f->y+(line_height(f->d,st)-size-3)/2,.w=w,.h=size+3,
        .size=size,.flags=st->flags,.fg=st->fg,.bg=WAVE_TRANSPARENT});
}
static void place(Flow *f,WNode *n,const WStyle *parent,const char *href)
{
    WDocument *d=f->d;
    if(f->y>=MAX_PAGE || d->nboxes>=WAVE_BOXES) {d->truncated=1;return;}
    if(wave_tag(n,"#text")) {text_run(f,n,parent,href);return;}
    WStyle st=wave_style(d,n,parent);
    if(st.display==WD_NONE) return;
    if(f->allocated) {
        /* Flex sizing has already resolved the child's percentage width. */
        st.width=-100;
        if(st.display==WD_INLINE) st.display=WD_BLOCK;
    }
    n->y=f->y;
    if(n->link) href=n->link;
    if(wave_tag(n,"svg") || wave_tag(n,"canvas")) {
        int cw=300,ch=150,is_canvas=wave_tag(n,"canvas");
        if(is_canvas) wave_canvas_size(n,&cw,&ch);
        double ratio=is_canvas?(double)cw/ch:wave_svg_ratio(n);
        int width=st.width?width_px(d,st.width,f->width):
                  st.height?(int)(zoom(d,st.height)*ratio):w_min(cw,f->width);
        width=w_clamp(width,1,f->width);
        int height=st.height?zoom(d,st.height):(int)(width/ratio+.5);
        if(is_canvas && (!st.height || st.height==ch)) height=(int)(width/ratio+.5);
        height=w_clamp(height,1,4096);
        if(st.display!=WD_INLINE) finish_line(f,0);
        WBox box={.type=BOX_VECTOR,.node=n,.w=width,.h=height,.fg=st.fg,.href=href};
        inline_box(f,box,height);
        if(st.display!=WD_INLINE) finish_line(f,0);
        return;
    }
    if(wave_tag(n,"br")) {finish_line(f,line_height(d,&st));return;}
    if(wave_tag(n,"input") || wave_tag(n,"button")) {form_box(f,n,&st);return;}
    if(st.display==WD_INLINE && n->asset<0) {
        for(WNode *c=n->first;c;c=c->next) place(f,c,&st,href);
        return;
    }
    finish_line(f,0);
    int margin[4],pad[4];
    for(int i=0;i<4;i++) {
        margin[i]=zoom(d,st.margin[i]);
        pad[i]=zoom(d,st.padding[i]);
    }
    int left=f->left+margin[3];
    int avail=w_max(1,f->width-margin[1]-margin[3]);
    int w=st.width?w_min(avail,width_px(d,st.width,avail)):avail;
    if(st.min_width) w=w_max(w,w_min(avail,width_px(d,st.min_width,avail)));
    if(st.max_width) w=w_min(w,width_px(d,st.max_width,avail));
    w=w_max(1,w);
    if(st.center) left+=(avail-w)/2;
    f->y+=margin[0];
    n->y=f->y;
    if(n->asset>=0) {
        media_box(f,n,&st,left,w,href);
        f->y+=margin[2];return;
    }
    if(wave_tag(n,"hr")) {
        push(d,(WBox){.type=BOX_RECT,.node=n,.x=left,.y=f->y,.w=w,.h=1,
                      .fg=WAVE_TRANSPARENT,.bg=st.bg==WAVE_TRANSPARENT?0xd6dfe8:st.bg});
        f->y+=1+margin[2];return;
    }
    int bg=-1,gradient=0;
    if(st.gradient.count>1) {
        /* Indices survive rule substitution and arena recycling. Reuse the
         * same four-stop descriptor when a class styles many cards. */
        for(int i=0;i<d->ngradients;i++)
            if(!memcmp(&st.gradient,d->gradients+i,sizeof st.gradient)) {gradient=i+1;break;}
        if(!gradient && d->ngradients<WAVE_GRADIENTS) {
            d->gradients[d->ngradients++]=st.gradient;
            gradient=d->ngradients;
        }
        if(!gradient) st.bg=st.gradient.color[0];
    }
    if(wave_tag(n,"html") || wave_tag(n,"body")) {
        if(st.bg!=WAVE_TRANSPARENT) d->background=st.bg;
        if(gradient || st.bg!=WAVE_TRANSPARENT) d->page_gradient=gradient;
        if(gradient) st.bg=WAVE_TRANSPARENT;
        gradient=0;
    }
    if(gradient || st.bg!=WAVE_TRANSPARENT || st.border!=WAVE_TRANSPARENT) {
        bg=push(d,(WBox){.type=BOX_RECT,.node=n,.x=left,.y=f->y,.w=w,.bg=st.bg,
                         .fg=st.border,.radius=zoom(d,st.radius),.href=href,.gradient=gradient});
    }
    Flow block={.d=d,.left=left+pad[3],.y=f->y+pad[0],
                .width=w_max(1,w-pad[3]-pad[1]),.align=st.align,.rtl=st.flags&W_RTL};
    if(wave_tag(n,"li")) list_marker(&block,n,&st);
    if(wave_tag(n,"details")) {
        WNode *summary=n->first;
        while(summary && !wave_tag(summary,"summary")) summary=summary->next;
        int y=block.y,marker=w_min(22,block.width/3);
        int header=push(d,(WBox){.type=BOX_DISCLOSURE,.x=block.left,.y=y,
                        .w=block.width,.fg=st.fg,.size=font_size(d,&st),.node=n,
                        .text=summary?NULL:"Details"});
        block.left+=marker;block.width-=marker;
        if(summary) place(&block,summary,&st,href);
        finish_line(&block,0);
        block.left-=marker;block.width+=marker;
        block.y=w_max(block.y,y+line_height(d,&st));
        if(header>=0) d->boxes[header].h=block.y-y;
        if(wave_has(n,"open")) for(WNode *c=n->first;c;c=c->next)
            if(c!=summary) place(&block,c,&st,href);
    } else if(st.display==WD_FLEX || st.display==WD_GRID) columns(&block,n,&st,href);
    else if(st.display==WD_ROW) table_row(&block,n,&st,href);
    else for(WNode *c=n->first;c;c=c->next) place(&block,c,&st,href);
    finish_line(&block,0);
    f->y=w_max(block.y+pad[2],f->y+zoom(d,w_max(st.min_height,st.height)));
    if(bg>=0) d->boxes[bg].h=f->y-d->boxes[bg].y;
    f->y+=margin[2];
}
static void index_children(WNode *n)
{
    n->child_count=0;
    for(WNode *c=n->first;c;c=c->next) {
        if(wave_tag(c,"#text")) continue;
        c->ordinal=++n->child_count;
        index_children(c);
    }
}
int wave_layout(WDocument *d,int width,int zoom_percent)
{
    if(!d || !d->root || width<1 || width>16384) return 0;
    index_children(d->root);
    d->width=width;
    d->zoom=w_clamp(zoom_percent,60,200);
    d->background=0xffffff;
    d->ngradients=d->page_gradient=0;
    d->nboxes=0;
    int border=w_min(16,width/20);
    Flow root={.d=d,.left=border,.y=12,.width=width-border*2};
    WStyle st={.font=16,.fg=0x142334,.bg=WAVE_TRANSPARENT};
    place(&root,d->root,&st,NULL);
    finish_line(&root,0);
    d->height=root.y+6;
    return 1;
}
WNode *wave_listener(WNode *node,int type)
{
    while(node && !(node->listeners & (1u<<type))) node=node->parent;
    return node;
}
const WBox *wave_hit(const WDocument *d,int x,int y)
{
    for(int i=d->nboxes-1;i>=0;i--) {
        const WBox *b=d->boxes+i;
        if(y>=b->y && y<b->y+b->h && x>=b->x && x<b->x+b->w &&
           (b->href || b->type>=BOX_MEDIA || wave_listener(b->node,JS_CLICK))) return b;
    }
    return NULL;
}
const WBox *wave_media_box(const WDocument *d,int idx)
{
    for(int i=0;i<d->nboxes;i++)
        if(d->boxes[i].type==BOX_MEDIA && d->boxes[i].asset==idx) return d->boxes+i;
    return NULL;
}
