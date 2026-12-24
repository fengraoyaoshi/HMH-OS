/* A bounded subset of horizontal and vertical flex layout and CSS Grid.
 * Each item uses the normal block reflow path. Keep indexes rather than
 * pointers into the display list because reflow may grow the array. */
typedef struct {
    WNode *node;
    int size,grow,first,end,h;
} Cell;
static int intrinsic_text(WNode *node,int px,int flags,int *budget)
{
    int width=0;
    if(!node || *budget<=0) return 0;
    if(wave_tag(node,"svg")) {
        --*budget;
        long w=strtol(wave_attr(node,"width"),NULL,10);
        return w>0 && w<4096?(int)w:px*2;
    }
    if(wave_tag(node,"#text")) {
        const char *s=node->text;
        while(s && *s && *budget>0) {
            int cp=wave_codepoint(&s);
            width+=wave_advance(cp,px,flags);
            --*budget;
        }
    } else {
        --*budget;
        for(WNode *p=node->first;p && *budget>0;p=p->next)
            width+=intrinsic_text(p,px,flags,budget);
    }
    return width;
}
static void translate_tree(WNode *n,int dy)
{
    n->y+=dy;
    for(WNode *c=n->first;c;c=c->next) translate_tree(c,dy);
}
static void columns(Flow *f,WNode *n,const WStyle *st,const char *href)
{
    WDocument *d=f->d;
    int grid=st->display==WD_GRID;
    const WGrid *g=st->grid.count?&st->grid:NULL;
    int gap=zoom(d,st->gaps[1]),rows=zoom(d,st->gaps[0]),cols=32;
    if(grid) {
        cols=g?g->count:1;
        if(g && g->automatic)
            cols=w_clamp((f->width+gap)/(w_max(1,zoom(d,g->minimum))+gap),1,W_COLUMNS);
    } else if(st->vertical) cols=1;
    /* Always leave at least one real pixel per column. */
    cols=w_max(1,w_min(cols,f->width));
    if(grid && cols>1) gap=w_min(gap,(f->width-cols)/(cols-1));
    WNode *cur=st->vertical && st->reverse?n->last:n->first;
    int first_row=1;
    while(cur && f->y<MAX_PAGE && d->nboxes<WAVE_BOXES) {
        Cell items[32];
        int count=0,total=0,weight=0;
        while(cur && count<cols) {
            WNode *next=st->vertical && st->reverse?cur->previous:cur->next;
            int text=wave_tag(cur,"#text");
            if(text && (!cur->text || !cur->text[strspn(cur->text," \n\t\r\f")])) {cur=next;continue;}
            WStyle child=text?(WStyle){.font=st->font,.flags=st->flags}:wave_style(d,cur,st);
            if(child.display==WD_NONE) {cur=next;continue;}
            int size=1,grow=0;
            if(grid) {
                int col=g?g->tracks[count]:-100;
                if(col>0) size=zoom(d,col);
                else {size=0;grow=-col;}
            } else if(st->vertical) {
                size=f->width;
            } else {
                int basis=child.basis?child.basis:child.width;
                grow=child.grow;
                if(basis) size=width_px(d,basis,f->width);
                else if(grow) size=1;
                else {
                    int room=512;
                    size=intrinsic_text(cur,font_size(d,&child),child.flags,&room)+1;
                    if(cur->asset>=0) size=w_min(320,f->width);
                    if(wave_tag(cur,"input")) size=180;
                    else if(wave_tag(cur,"button")) size=w_max(62,size+28);
                    size+=zoom(d,child.padding[1]+child.padding[3]);
                }
                size+=zoom(d,child.margin[1]+child.margin[3]);
                size=w_max(size,width_px(d,child.min_width,f->width));
                if(child.max_width) size=w_min(size,width_px(d,child.max_width,f->width));
                size=w_clamp(size,1,f->width);
                if(count && ((st->wrap && total+gap*count+size>f->width) ||
                              (count+1)+gap*count>f->width)) break;
            }
            items[count++]=(Cell){.node=cur,.size=size,.grow=grow};
            total+=size;weight+=grow;cur=next;
        }
        if(!count) break;
        if(!first_row) f->y+=rows;
        first_row=0;
        int room=f->width-gap*((grid?cols:count)-1);
        if(grid && g) {
            /* Incomplete final rows retain their column positions. */
            for(int t=count;t<cols;t++) {
                int track=g->tracks[t];
                if(track>0) total+=zoom(d,track);
                else weight-=track;
            }
        }
        int spare=w_max(0,room-total),extra=0;
        if(!weight && !grid) extra=spare;
        int offset=st->justify==1?extra/2:st->justify==2?extra:0;
        int pos=0,bottom=0,reverse=!!(st->flags&W_RTL)^(!grid && !st->vertical && st->reverse);
        int left=room;
        for(int i=0;i<count;i++) {
            Cell *q=items+i;
            int width=q->size;
            if(total>room) width=(int)((int64_t)width*room/total);
            else if(q->grow) {
                int add=(int)((int64_t)spare*q->grow/weight);
                width+=add;
                spare-=add;weight-=q->grow;
            }
            width=w_clamp(width,1,w_max(1,left-(count-i-1)));
            left-=width;
            int pad=offset;
            if(st->justify==3 && count>1) pad=extra*i/(count-1);
            if(st->justify==4) pad=extra*(2*i+1)/(2*count);
            if(st->justify==5) pad=extra*(i+1)/(count+1);
            int x=reverse?f->width-pos-width-pad:pos+pad;
            Flow inside={.d=d,.left=f->left+x,.y=f->y,.width=width,.align=st->align,
                         .rtl=st->flags&W_RTL,.allocated=!grid && !st->vertical};
            q->first=d->nboxes;
            place(&inside,q->node,st,href);
            finish_line(&inside,0);
            q->end=d->nboxes;
            q->h=inside.y-f->y;
            bottom=w_max(bottom,q->h);
            pos+=width+gap;
        }
        for(int i=0;i<count;i++) {
            Cell *q=items+i;
            int delta=bottom-q->h;
            if(delta<=0 || q->first==q->end) continue;
            if(!st->cross) {
                WBox *box=d->boxes+q->first;
                if(box->type==BOX_RECT && box->node==q->node) box->h+=delta;
            } else if(st->cross==1 || st->cross==2) {
                if(st->cross==1) delta/=2;
                for(int k=q->first;k<q->end;k++) d->boxes[k].y+=delta;
                translate_tree(q->node,delta);
            }
        }
        f->y+=bottom;
    }
}
