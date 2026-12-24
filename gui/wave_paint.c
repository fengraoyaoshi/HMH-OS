#include "wave_ui.h"
#include "pixels.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define INK 0x18304bu
#define SUB 0x5f7490u
#define ACCENT 0x0766cfu
#define TEAL 0x4ff5d4u
#define PANEL 0xf6f9fdu
#define NIGHT 0x0b1c34u

static int inside(int mx,int my,int x,int y,int w,int h)
{
    return mx>=x && mx<x+w && my>=y && my<y+h;
}
static unsigned mix(unsigned a,unsigned b,int t)
{
    unsigned rb=((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)>>8;
    unsigned g=((a&0xff00)*(256-t)+(b&0xff00)*t)>>8;
    return (rb&0xff00ff)|(g&0x00ff00);
}
static void dot(Canvas *c,int x,int y,unsigned col,float coverage)
{
    x+=c->ox;y+=c->oy;
    if(coverage<=0 || x<c->cx0 || y<c->cy0 || x>=c->cx1 || y>=c->cy1) return;
    unsigned *p=c->px+(size_t)y*c->w+x;
    *p=coverage>=1?col:mix(*p,col,(int)(coverage*256));
}
static void stroke(Canvas *c,int x,int y,int ex,int ey,float thick,unsigned col)
{
    int left=w_min(x,ex)-2,right=w_max(x,ex)+2,top=w_min(y,ey)-2,bt=w_max(y,ey)+2;
    int dx=ex-x,dy=ey-y;
    float inv=1.f/w_max(1,dx*dx+dy*dy);
    for(int j=top;j<=bt;j++) for(int i=left;i<=right;i++) {
        float t=((i-x)*dx+(j-y)*dy)*inv;
        if(t<0) t=0;
        if(t>1) t=1;
        float a=i-x-t*dx,b=j-y-t*dy;
        dot(c,i,j,col,(thick+1)*.5f-sqrtf(a*a+b*b));
    }
}
static void arc(Canvas *c,int x,int y,int r,int start,int end,float thick,unsigned col)
{
    float a=start*.01745329252f;
    int x0=x+lroundf(cosf(a)*r),y0=y+lroundf(sinf(a)*r);
    int steps=w_max(1,(end-start)/18);
    for(int i=1;i<=steps;i++) {
        a=(start+(end-start)*i/(float)steps)*.01745329252f;
        int x1=x+lroundf(cosf(a)*r),y1=y+lroundf(sinf(a)*r);
        stroke(c,x0,y0,x1,y1,thick,col);
        x0=x1;y0=y1;
    }
}
static void round_box(Canvas *c,int x,int y,int w,int h,int r,unsigned col)
{
    if(w<1 || h<1) return;
    r=w_clamp(r,0,w_min(w,h)/2);
    if(r<=1) {rect(c,x,y,w,h,col);return;}
    rect(c,x,y+r,w,h-2*r,col);
    for(int i=0;i<r;i++) {
        float v=r-i-.5f;
        float edge=r-sqrtf(r*r-v*v);
        int side=(int)edge;
        float t=1-(edge-side);
        for(int j=0;j<2;j++) {
            int row=j?y+h-1-i:y+i;
            rect(c,x+side+1,row,w-2*side-2,1,col);
            dot(c,x+side,row,col,t);dot(c,x+w-1-side,row,col,t);
        }
    }
}
static void disc(Canvas *c,int x,int y,int r,unsigned col)
{
    round_box(c,x-r,y-r,r*2,r*2,r,col);
}
static void center(Canvas *c,int x,int y,int w,const char *s,unsigned col,int px,int flags)
{
    int tw=wave_measure(s,px,flags);
    wave_label(c,x+w_max(0,(w-tw)/2),y,w,s,col,px,flags);
}
static void edit(Canvas *c,WaveUI *u,int x,int y,int w,const char *s,unsigned fg,int size,int active)
{
    int offset=0,caret=0;
    if(active) {
        const char *p=s;
        while(*p && p-s<u->caret) caret+=wave_advance(wave_codepoint(&p),size,0);
        offset=w_max(0,caret-w+3);
    }
    Canvas clip=*c;
    canvas_clip(&clip,c->ox+x,c->oy+y-3,w,size+8);
    if(active && u->selected)
        rect(&clip,x-offset,y-2,wave_measure(s,size,0),size+6,0xcfe5ff);
    wave_label(&clip,x-offset,y,w+offset,s,fg,size,0);
    if(active && !u->selected && (u->now/500)%2==0)
        rect(&clip,x+caret-offset,y,2,size+2,ACCENT);
}
int wave_toolbar(WaveUI *u,WHit hit[8])
{
    int count=0,x=10;
    int wide=u->width>=580;
    int step=wide?36:30;
    if(u->finding) {
        int end=u->width-10-step*3;
        hit[count++]=(WHit){ACT_FIND,10,9,w_max(1,end-16),36};
        hit[count++]=(WHit){ACT_PREVIOUS,end,10,step-2,34};
        hit[count++]=(WHit){ACT_NEXT,end+step,10,step-2,34};
        hit[count++]=(WHit){ACT_CANCEL,end+step*2,10,step-2,34};
        return count;
    }
    int ids[]={ACT_BACK,ACT_FORWARD,ACT_HOME,ACT_RELOAD};
    for(int i=0;i<4;i++) {
        if(u->width<365 && (i==1 || i==3)) continue;
        hit[count++]=(WHit){ids[i],x,10,step-2,34};
        x+=step;
    }
    int guide=u->width>=450?step:0;
    int end=u->width-10-2*step-guide;
    hit[count++]=(WHit){ACT_ADDRESS,x+4,9,w_max(1,end-x-14),36};
    hit[count++]=(WHit){ACT_FIND,end,10,step-2,34};
    hit[count++]=(WHit){ACT_TABS,end+step,10,step-2,34};
    if(guide) hit[count++]=(WHit){ACT_HELP,end+step*2,10,step-2,34};
    return count;
}
static void nav_icon(Canvas *c,int id,int x,int y,unsigned color,int stop)
{
#define L(ax,ay,bx,by) stroke(c,x+(ax),y+(ay),x+(bx),y+(by),1.8f,color)
    if(id==ACT_BACK || id==ACT_FORWARD) {
        int s=id==ACT_BACK?1:-1;
        L(3*s,-7,-4*s,0);L(-4*s,0,3*s,7);
    } else if(id==ACT_HOME) {
        L(-8,-1,0,-8);L(0,-8,8,-1);L(-6,-2,-6,6);L(-6,6,6,6);L(6,6,6,-2);
        L(-1,6,-1,1);L(-1,1,1,1);L(1,1,1,6);
    } else if(id==ACT_RELOAD) {
        if(stop) {L(-5,-5,5,5);L(5,-5,-5,5);}
        else {arc(c,x,y,7,20,318,1.5f,color);L(1,-4,6,-4);L(6,-4,6,-9);}
    } else if(id==ACT_FIND) {
        arc(c,x-2,y-2,6,0,360,1.8f,color);L(2,2,8,8);
    } else if(id==ACT_BOOKMARK) {
        L(-6,-7,-6,8);L(-6,-7,6,-7);L(6,-7,6,8);L(6,8,0,4);L(0,4,-6,8);
        if(stop) {
            rect(c,x-5,y-6,11,10,color);
            for(int i=0;i<4;i++) {
                hline(c,x-5,y+4+i,4-i,color);hline(c,x+2+i,y+4+i,4-i,color);
            }
        }
    } else if(id==ACT_HELP) {
        arc(c,x,y,9,0,360,1.45f,color);
        arc(c,x,y-2,3,188,445,1.65f,color);L(0,1,0,2);disc(c,x,y+5,1,color);
    } else if(id==ACT_PREVIOUS || id==ACT_NEXT) {
        int s=id==ACT_PREVIOUS?1:-1;
        L(-6,3*s,0,-3*s);L(0,-3*s,6,3*s);
    } else if(id==ACT_CANCEL) {
        L(-5,-5,5,5);L(-5,5,5,-5);
    }
#undef L
}
static void toolbar(WaveUI *u,Canvas *c)
{
    rect(c,0,0,u->width,W_BAR,0xf8fafd);
    hline(c,0,W_BAR-1,u->width,0xd6e1ec);
    WHit hit[8];
    int n=wave_toolbar(u,hit);
    for(int i=0;i<n;i++) {
        WHit k=hit[i];
        int hot=inside(u->mx,u->my,k.x,k.y,k.w,k.h);
        int x=k.x+k.w/2,y=k.y+k.h/2;
        if(k.id==ACT_FIND && u->finding) {
            WFind *q=&u->find;
            int right=k.w>194?82:0;
            round_box(c,k.x,k.y,k.w,k.h,17,ACCENT);
            round_box(c,k.x+2,k.y+2,k.w-4,k.h-4,15,C_WHITE);
            nav_icon(c,ACT_FIND,k.x+20,y,ACCENT,0);
            if(!q->query[0]) wave_label(c,k.x+39,y-8,k.w-54,
                lang()==LANG_ZH?"查找页面文字":"Find in page",SUB,15,0);
            edit(c,u,k.x+36,y-8,k.w-49-right,q->query,INK,15,1);
            if(*q->query && right) {
                char label[32];
                snprintf(label,sizeof label,"%d / %d%s",q->total?q->index+1:0,q->total,q->more?"+":"");
                center(c,k.x+k.w-right-6,y-7,right,label,q->total?ACCENT:0xa83f29,14,W_BOLD);
            }
        } else if(k.id==ACT_ADDRESS) {
            round_box(c,k.x,k.y,k.w,k.h,17,u->editing?ACCENT:hot?0xbacde0:0xd8e3ed);
            int pad=u->editing?2:1;
            round_box(c,k.x+pad,k.y+pad,k.w-2*pad,k.h-2*pad,17-pad,0xffffff);
            int start=k.x+14;
            if(!u->editing && k.w>140) {
                int origin=wave_origin(u->url);
                unsigned color=origin==W_HTTP?0xa46320:origin==W_HTTPS?0x04846b:ACCENT;
                if(origin==W_HTTPS) {
                    arc(c,k.x+19,y-2,4,180,360,1.6f,color);
                    round_box(c,k.x+13,y-2,12,9,3,color);
                    disc(c,k.x+19,y+2,1,C_WHITE);
                } else {
                    for(int j=-2;j<=2;j++) {
                        int amp=3+(j==0?5:abs(j)==1?2:0);
                        round_box(c,k.x+18+3*j,y-amp,2,2*amp,1,color);
                    }
                }
                start=k.x+36;
            }
            int right=k.x+k.w-12;
            if(k.w>=185 && !u->editing) {
                int set=wave_bookmark_index(&u->library,u->url)>=0;
                int hover=hot && u->mx>=k.x+k.w-36;
                if(hover) round_box(c,right-21,y-14,28,28,13,0xe6f1ff);
                nav_icon(c,ACT_BOOKMARK,right-7,y,set||hover?ACCENT:SUB,set);
                right-=29;
            }
            edit(c,u,start,y-8,right-start,u->address,INK,15,u->editing);
        } else {
            int disabled=(k.id==ACT_BACK && u->pos<=0) ||
                         (k.id==ACT_FORWARD && u->pos+1>=u->count);
            if(hot && !disabled) round_box(c,k.x,k.y,k.w,k.h,14,0xe3edf8);
            if(k.id==ACT_TABS) {
                char num[2]={(char)('0'+u->ntabs),0};
                unsigned fg=u->menu?ACCENT:INK;
                round_box(c,x-10,y-10,20,20,5,fg);
                round_box(c,x-8,y-8,16,16,3,u->menu?ACCENT:0xf8fafd);
                center(c,x-8,y-6,16,num,u->menu?C_WHITE:fg,12,W_BOLD);
            } else nav_icon(c,k.id,x,y,disabled?0xb1c0d2:INK,u->loading);
        }
    }
    if(u->loading) {
        int len=w_max(20,u->width/4);
        int x=(int)((u->now%1500)*(u->width+len)/1500)-len;
        rect(c,x,W_BAR-2,len,2,ACCENT);
    }
}

/* Clip first, then use separable bilinear filtering on the visible span. */
#define ROW_MAX 4096
static void sample_row(unsigned *dst,const unsigned *src,const PixTap *map,int count,int sw)
{
    if(sw==1) {for(int i=0;i<count;i++) dst[i]=src[0];}
    else pix_resample(dst,src,map,(size_t)count);
}
static void yuv_span(unsigned *dst,const WaveFrame *f,int row,int start,int count)
{
    int pitch=wave_pitch(f->w),cp=wave_c_pitch(f->w);
    const uint8_t *p=(const uint8_t *)f->pixels;
    const uint8_t *u=p+pitch*f->h+cp*(row/2);
    const uint8_t *v=u+cp*((f->h+1)/2);
    pix_yuv420(dst,p+pitch*row,u,v,(size_t)start,(size_t)count,f->format==WF_YUV709);
}
static const unsigned *picture_row(const WaveFrame *frame,unsigned *buf,int row)
{
    if(frame->format==WF_BGRA) return frame->pixels+(size_t)frame->w*row;
    yuv_span(buf,frame,row,0,frame->w);
    return buf;
}
static void picture(Canvas *c,const WaveFrame *frame,int x,int y,int w,int h,int radius,int photo)
{
    if(!frame || !frame->pixels || frame->w<1 || frame->h<1 || w<1 || h<1) return;
    if((int64_t)frame->w*h>(int64_t)frame->h*w) {
        int nh=w_max(1,(int)((int64_t)frame->h*w/frame->w));y+=(h-nh)/2;h=nh;
    } else {
        int nw=w_max(1,(int)((int64_t)frame->w*h/frame->h));x+=(w-nw)/2;w=nw;
    }
    x+=c->ox;y+=c->oy;
    int from=w_max(0,c->cx0-x),to=w_min(w,c->cx1-x);
    int top=w_max(0,c->cy0-y),end=w_min(h,c->cy1-y);
    if(end<=top || to<=from) return;
    int sw=frame->w,sh=frame->h;
    radius=w_min(radius,w_min(w,h)/2);
    static PixTap map[ROW_MAX];
    static unsigned rows[2][ROW_MAX];
    static unsigned line[WAVE_W];
    for(int start=from;start<to;start+=ROW_MAX) {
        int count=w_min(ROW_MAX,to-start);
        if(sw!=w) {
            for(int i=0;i<count;i++) {
                int sx=(int)(((int64_t)(2*(i+start)+1)*sw*128)/w)-128;
                sx=w_clamp(sx,0,(sw-1)*256);
                int idx=w_max(0,w_min(sx>>8,sw-2));
                map[i]=(PixTap){idx,sx-idx*256};
            }
        }
        int loaded[2]={-1,-1};
        for(int j=top;j<end;j++) {
            int ty=w_clamp((int)(((int64_t)(2*j+1)*sh*128)/h)-128,0,(sh-1)*256);
            int low=ty>>8,high=w_min(low+1,sh-1),alpha=ty&255;
            int dy=radius-w_min(j,h-1-j),side=0;
            if(dy>0) side=radius-(int)sqrtf((float)radius*radius-(dy-.5f)*(dy-.5f));
            int left=w_max(0,side-start),right=w_min(count,w-side-start);
            if(right<=left) continue;
            unsigned *out=c->px+(size_t)(y+j)*c->w+(x+start+left);
            int n=right-left;
            if(frame->format!=WF_BGRA && sw==w && !alpha) {
                yuv_span(out,frame,low,start+left,n);
                continue;
            }
            const unsigned *a,*b;
            if(sw!=w || frame->format!=WF_BGRA) {
                for(int z=0;z<=(alpha>0);z++) {
                    int row=z?high:low;
                    if(loaded[row&1]==row) continue;
                    unsigned *to_row=rows[row&1];
                    if(sw==w) yuv_span(to_row,frame,row,start,count);
                    else sample_row(to_row,picture_row(frame,line,row),map,count,sw);
                    loaded[row&1]=row;
                }
                a=rows[low&1];b=alpha?rows[high&1]:a;
            } else {
                a=frame->pixels+(size_t)low*sw+start;
                b=frame->pixels+(size_t)high*sw+start;
            }
            pix_present(out,a+left,b+left,(size_t)n,alpha,photo);
        }
    }
}
WControls wave_controls(int x,int y,int w,int h,int video)
{
    WControls k={.x=x,.y=y,.w=w,.h=h,.rail=x+54,.mid=y+h-(video?23:30)};
    k.full_x=video && w>=175?x+w-25:0;
    k.vol_len=w>=460?64:w>=300?40:0;
    int right=k.full_x?k.full_x-25:x+w-18;
    k.vol_x=right-k.vol_len;
    k.mute_x=w>=255?k.vol_x-(k.vol_len?21:8):0;
    k.with_time=w>=385;
    k.rail_end=(k.mute_x?k.mute_x-20:right)-(k.with_time?108:0);
    if(w>=470) {
        k.speed_x=k.mute_x-44;
        k.rail_end-=49;
    }
    if(k.rail_end<k.rail) k.rail_end=k.rail;
    return k;
}
int wave_control_at(WControls k,int x,int y)
{
    if(abs(y-k.mid)>21) return ACT_PLAY;
    if(k.full_x && abs(x-k.full_x)<19) return ACT_FULL;
    if(k.vol_len && x>=k.vol_x-5 && x<k.vol_x+k.vol_len+8) return ACT_VOLUME;
    if(k.mute_x && abs(x-k.mute_x)<16) return ACT_MUTE;
    if(k.speed_x && abs(x-k.speed_x)<24) return ACT_SPEED;
    if(k.rail_end>k.rail && x>=k.rail-5 && x<=k.rail_end+5) return ACT_SEEK;
    return ACT_PLAY;
}
static void triangle(Canvas *c,int x,int y,int r,unsigned color)
{
    for(int i=-r;i<=r;i++) {
        float f=(r-abs(i))*1.55f;
        int w=(int)f;
        hline(c,x-r*3/5,y+i,w,color);
        dot(c,x-r*3/5+w,y+i,color,f-w);
    }
}
static void transport(Canvas *c,int x,int y,int state,unsigned col)
{
    if(state==1) {
        round_box(c,x-6,y-8,4,16,2,col);round_box(c,x+2,y-8,4,16,2,col);
    } else if(state==2) {
        arc(c,x,y,8,205,505,2,col);
        stroke(c,x-7,y-9,x-7,y-3,2,col);
        stroke(c,x-7,y-3,x-1,y-3,2,col);
    } else triangle(c,x+1,y,8,col);
}
static void speaker(Canvas *c,int x,int y,int muted,unsigned col)
{
    for(int i=-7;i<=7;i++) hline(c,x-8+w_max(0,abs(i)-3),y+i,8-w_max(0,abs(i)-3),col);
    if(muted) {
        stroke(c,x+3,y-3,x+8,y+3,1.6f,col);
        stroke(c,x+3,y+3,x+8,y-3,1.6f,col);
    } else {
        arc(c,x,y,4,-40,40,1.4f,col);
        arc(c,x,y,8,-40,40,1.4f,col);
    }
}
static void fullscreen_icon(Canvas *c,int x,int y,unsigned col)
{
    for(int sx=-1;sx<=1;sx+=2) for(int sy=-1;sy<=1;sy+=2) {
        stroke(c,x+sx*7,y+sy*7,x+sx*3,y+sy*7,1.8f,col);
        stroke(c,x+sx*7,y+sy*7,x+sx*7,y+sy*3,1.8f,col);
    }
}
static void slider(Canvas *c,int x,int y,int w,int n,int max,unsigned col,unsigned bg,int knob)
{
    if(w<8) return;
    int done=max>0?(int)((int64_t)w*w_clamp(n,0,max)/max):0;
    round_box(c,x,y-2,w,4,2,bg);
    if(done) round_box(c,x,y-2,done,4,2,col);
    if(knob) disc(c,x+done,y,knob,col);
}
static void clock_string(char buf[24],int ms)
{
    int n=w_max(0,ms/1000);
    if(n>=3600) snprintf(buf,24,"%d:%02d:%02d",n/3600,n/60%60,n%60);
    else snprintf(buf,24,"%d:%02d",n/60,n%60);
}

/* Draw up to three wrapped lines without allocating per frame. The helper
 * gave us text, never markup to pass back to the HTML reader. */
static void subtitles(WaveUI *u,Canvas *c,int x,int y,int w,int h)
{
    if(!u->subtitles.count || w<80 || h<70) return;
    const char *active[3],*start[3];
    int width[3],length[3],lines=0;
    int64_t time=(int64_t)u->time_ms-u->doc.assets[u->playing].caption_delay;
    if(time<0 || time>INT32_MAX) return;
    int count=wave_vtt_at(&u->subtitles,(int)time,active,3);
    int size=w_clamp(w/29,14,34),step=size+8;
    int limit=w_min(3,(h-18)/step);
    for(int i=count-1;i>=0 && lines<limit;i--) {
        const char *p=active[i];
        while(*p && lines<limit) {
            while(*p==' ' || *p=='\n') ++p;
            const char *first=p,*last=NULL;
            int n=0,at_space=0;
            while(*p && *p!='\n') {
                const char *before=p;
                int cp=wave_codepoint(&p);
                int advance=wave_advance(cp,size,W_BOLD);
                if(n+advance>w-42 && before>first) {
                    if(last) {p=last;n=at_space;} else p=before;
                    break;
                }
                if(cp==' ') {last=p;at_space=n;}
                n+=advance;
            }
            if(p==first) break;
            start[lines]=first;
            width[lines]=n;
            length[lines]=(int)(p-first);
            ++lines;
        }
    }
    int top=y+h-step*lines-w_max(10,h/20);
    for(int i=0;i<lines;i++) {
        int left=x+(w-width[i])/2;
        rect_alpha(c,left-8,top,width[i]+16,step,0x020609,192);
        wave_text(c,left,top+3,start[i],(size_t)length[i],C_WHITE,size,W_BOLD);
        top+=step;
    }
}
static void media_statistics(WaveUI *u,Canvas *c,int x,int y,int w,int h)
{
    if(u->painted_id!=u->frames_presented) {
        u->painted_id=u->frames_presented;
        u->painted++;
        if(!u->rate_since) {u->rate_since=u->now;u->rate_frames=u->painted;}
        unsigned elapsed=u->now-u->rate_since;
        if(elapsed>=650) {
            u->rate_x10=(int)(((int64_t)(u->painted-u->rate_frames)*10000+elapsed/2)/elapsed);
            u->rate_frames=u->painted;u->rate_since=u->now;
        }
    }
    if(!u->stats || w<155 || h<104) return;
    char line[150];
    int width=w_min(w-26,314);
    x+=12;y+=12;
    rect_alpha(c,x,y,width,90,0x071c30,220);
    const char *v=*u->video_codec?u->video_codec:"video";
    snprintf(line,sizeof line,"%s  %dx%d  /  %d.%02d fps",v,u->srcw,u->srch,
             u->source_fps/100,u->source_fps%100);
    wave_label(c,x+10,y+6,width-16,line,TEAL,14,W_BOLD);
    snprintf(line,sizeof line,"Paint  %dx%d  /  %d.%d fps",u->video.w,u->video.h,
             u->rate_x10/10,u->rate_x10%10);
    wave_label(c,x+10,y+27,width-16,line,C_WHITE,14,0);
    snprintf(line,sizeof line,width>=290?"Painted %d   Decoded %d   Skipped %d":"Out %d   In %d   Skip %d",
             u->painted,u->frames_decoded,u->frames_skipped);
    wave_label(c,x+10,y+47,width-16,line,C_WHITE,14,0);
    if(u->tracks&WT_OUTPUT) snprintf(line,sizeof line,width>=290?"%s  /  48 kHz  /  %d PCM  /  %d xruns":"%s  /  %d PCM  /  %d xruns",
                                    u->audio_codec,u->samples,u->underruns);
    else snprintf(line,sizeof line,"%s",u->tracks&WT_AUDIO?"No audio output":"Video only");
    wave_label(c,x+10,y+67,width-16,line,0xc1d5eb,13,0);
}
static void media(WaveUI *u,Canvas *target,int idx,int x,int y,int w,int h,int r)
{
    WAsset *a=u->doc.assets+idx;
    Canvas clip=*target,*c=&clip;
    canvas_clip(c,c->ox+x,c->oy+y,w,h);
    int selected=u->playing==idx;
    int video=a->kind==W_VIDEO;
    int active=selected && !u->failed && !u->finished && !u->paused;
    int waiting=selected && !u->failed && !u->finished && (!u->tracks || u->buffering);
    WImage *im=u->images+idx;
    im->last=u->now;
    if(a->kind==W_IMAGE) {
        if(im->frame.pixels) picture(c,&im->frame,x,y,w,h,r,1);
        else {
            round_box(c,x,y,w,h,r,0xe5edf5);
            const char *alt=*a->alt?a->alt:im->failed?(lang()==LANG_ZH?"图片不可用":"Image unavailable"):
                (lang()==LANG_ZH?"正在载入图片…":"Loading image...");
            center(c,x+4,y+h/2-8,w-8,alt,SUB,14,0);
        }
        return;
    }
    WControls k=wave_controls(x,y,w,h,video);
    int hide=u->fillscreen && active && !waiting && !u->drag &&
             u->now-u->last_input>2300 && u->my<y+h-56;
    unsigned fg=video?0xe8f5ff:INK,accent=video?TEAL:ACCENT,track=video?0x3b536c:0xcbd9e9;
    if(video) {
        int ph=u->fillscreen?h:h-46;
        int have_frame=selected && u->video.pixels;
        /* A decoded video is opaque. Avoid an entire screen of writes
         * before drawing a frame that will cover every one of them. */
        if(!u->fillscreen || !have_frame || r || u->video.w<1 || u->video.h<1 ||
           (int64_t)u->video.w*ph!=(int64_t)u->video.h*w)
            round_box(c,x,y,w,h,r,u->fillscreen?0x020509:NIGHT);
        if(have_frame || im->frame.pixels) {
            picture(c,have_frame?&u->video:&im->frame,x,y,w,ph,r,!have_frame);
        } else if(!u->fillscreen) {
            gradient_v(c,x+2,y+2,w-4,ph-2,0x112945,0x134462);
            if(*a->alt) center(c,x+12,y+ph/2+40,w-24,a->alt,0xc8e0ff,15,0);
        }
        if(have_frame) media_statistics(u,c,x,y,w,ph);
        if(selected && a->caption_on && !waiting)
            subtitles(u,c,x,y,w,ph-(u->fillscreen?46:0));
        if(hide) return;
        if(a->track && w>=180) {
            int hot=inside(u->mx,u->my,x+w-56,y,56,45);
            round_box(c,x+w-49,y+10,38,25,6,hot?ACCENT:a->caption_on?TEAL:0x233c51);
            center(c,x+w-49,y+15,38,"CC",hot || !a->caption_on?C_WHITE:NIGHT,13,W_BOLD);
        }
        /* The controls are a translucent overlay in fullscreen. The video
         * keeps its exact scale and position as they appear and disappear. */
        if(u->fillscreen) rect_alpha(c,x,y+h-46,w,46,0x071426,216);
        if(!active || waiting) {
            int cx=x+w/2,cy=y+ph/2;
            int hover=inside(u->mx,u->my,x,y,w,ph);
            if(im->frame.pixels || have_frame) rect_alpha(c,x+2,y+2,w-4,ph-4,0x041c30,42);
            disc(c,cx,cy,28,hover?C_WHITE:0xe8f7ff);
            if(waiting) arc(c,cx,cy,12,(u->now/5)%360,(u->now/5)%360+280,3,ACCENT);
            else if(selected && u->finished) transport(c,cx,cy,2,ACCENT);
            else triangle(c,cx+2,cy,12,NIGHT);
        }
        if(selected && !u->stats && (u->tracks&WT_AUDIO) && !(u->tracks&WT_OUTPUT)) {
            round_box(c,x+10,y+10,w_min(182,w-20),26,12,0x153353);
            wave_label(c,x+20,y+15,w-40,lang()==LANG_ZH?"无声音设备":"No sound device",0xf9d28e,13,0);
        }
    } else {
        round_box(c,x,y,w,h,w_max(10,r),C_WHITE);
        disc(c,x+26,k.mid,17,0xe2efff);
        if(active && u->level>512) disc(c,x+26,k.mid,17,0xc3e1ff);
    }
    int pos=selected?u->time_ms:0;
    int end=selected?u->duration_ms:0;
    int hot=inside(u->mx,u->my,x,y,w,h)?wave_control_at(k,u->mx,u->my):ACT_NONE;
    transport(c,x+26,k.mid,active?1:selected && u->finished?2:0,video?fg:ACCENT);
    slider(c,k.rail,k.mid,k.rail_end-k.rail,pos,end,accent,track,selected && end?hot==ACT_SEEK?6:4:0);
    if(k.with_time) {
        char elapsed[24],duration[24],label[56];
        clock_string(elapsed,pos);clock_string(duration,end);
        if(waiting) strcpy(label,lang()==LANG_ZH?"加载中":"Loading...");
        else if(!end) strcpy(label,lang()==LANG_ZH?(video?"视频":"音频"):(video?"Video":"Audio"));
        else snprintf(label,sizeof label,"%s / %s",elapsed,duration);
        center(c,k.rail_end+4,k.mid-7,100,label,video?fg:SUB,13,0);
    }
    if(k.speed_x) {
        char label[20];
        if(a->speed%100) snprintf(label,sizeof label,"%d.%02dx",a->speed/100,a->speed%100);
        else snprintf(label,sizeof label,"%dx",a->speed/100);
        center(c,k.speed_x-23,k.mid-7,46,label,hot==ACT_SPEED || a->speed!=100?accent:fg,13,W_BOLD);
    }
    if(k.mute_x) speaker(c,k.mute_x,k.mid,!u->volume,hot==ACT_MUTE?accent:fg);
    if(k.vol_len) slider(c,k.vol_x,k.mid,k.vol_len,u->volume,100,accent,track,hot==ACT_VOLUME?6:4);
    if(k.full_x) fullscreen_icon(c,k.full_x,k.mid,hot==ACT_FULL?accent:fg);
    if(selected && u->failed) {
        int ey=video?y+h-86:y+2;
        round_box(c,x+8,ey,w-16,23,9,0x873444);
        const char *error=u->media_error;
        if(lang()==LANG_ZH) {
            if(!strncmp(error,"Not enough memory",17)) error="内存不足，请选择较低分辨率的资源";
            else if(!strcmp(error,"Media process stopped unexpectedly")) error="媒体进程已退出，请尝试较低分辨率";
            else if(!strcmp(error,"Unrecognized or unavailable media")) error="无法识别或读取此媒体";
        }
        center(c,x+16,ey+3,w-32,error,C_WHITE,13,0);
    }
}
static void form(WaveUI *u,Canvas *c,WBox *b,int y)
{
    if(b->type==BOX_ACTION) {
        round_box(c,b->x,y,b->w,b->h,9,ACCENT);
        center(c,b->x+5,y+(b->h-b->size)/2-1,b->w-10,b->text,C_WHITE,b->size,W_BOLD);
    } else {
        int field=wave_field(u,b->node);
        int focus=field>=0 && field==u->field;
        const char *value=field>=0?u->fields[field].value:b->text;
        unsigned col=INK;
        if(!*value && !focus) {value=wave_attr(b->node,"placeholder");col=SUB;}
        round_box(c,b->x,y,b->w,b->h,9,focus?ACCENT:0xbdd0e4);
        round_box(c,b->x+2,y+2,b->w-4,b->h-4,7,C_WHITE);
        edit(c,u,b->x+9,y+(b->h-b->size)/2-1,b->w-18,value,col,b->size,focus);
    }
}
static int prefix_width(const WBox *b,int bytes)
{
    int w=0;
    const char *p=b->text;
    while(p-b->text<bytes && *p) w+=wave_advance(wave_codepoint(&p),b->size,b->flags);
    return w;
}
static void highlight(WaveUI *u,Canvas *c,const WBox *b,int index,int y)
{
    WFind *s=&u->find;
    int l=0,r=s->total;
    while(l<r) {
        int k=(l+r)/2;
        if(s->match[k].last<index) l=k+1;
        else r=k;
    }
    for(int j=l;j<s->total && s->match[j].first<=index;j++) {
        WMatch a=s->match[j];
        int from=a.first==index?prefix_width(b,a.start):0;
        int to=a.last==index?prefix_width(b,a.end):b->w;
        int x=b->x+from,w=to-from;
        if(w<=0) continue;
        rect(c,x,y,w,b->h,j==s->index?0xffbc62:0xffec94);
        Canvas clip=*c;
        canvas_clip(&clip,clip.ox+x,clip.oy+y,w,b->h);
        wave_text(&clip,b->x,y,b->text,b->length,INK,b->size,b->flags);
    }
}
static void page(WaveUI *u,Canvas *canvas)
{
    Canvas clip=*canvas,*c=&clip;
    int height=u->height-W_BAR;
    canvas_clip(c,c->ox,c->oy+W_BAR,u->width,height);
    WDocument *d=&u->doc;
    if(d->page_gradient)
        wave_gradient_fill(c,0,W_BAR-u->scroll,u->width,w_max(height,d->height),0,
                           d->gradients+d->page_gradient-1);
    else rect(c,0,W_BAR,u->width,height,d->background);
    int visible_words=0;
    for(int i=0;i<d->nboxes;i++) {
        WBox *b=d->boxes+i;
        int y=b->y-u->scroll+W_BAR;
        if(y>=u->height || y+b->h<W_BAR-4 || b->w<1) continue;
        if(y+c->oy-4>=c->cy1 || y+c->oy+b->h+4<c->cy0) continue;
        if(b->type==BOX_RECT) {
            if(b->gradient) wave_gradient_fill(c,b->x,y,b->w,b->h,b->radius,d->gradients+b->gradient-1);
            else if(b->bg!=WAVE_TRANSPARENT) round_box(c,b->x,y,b->w,b->h,b->radius,b->bg);
            if(b->fg!=WAVE_TRANSPARENT && b->h>0) frame(c,b->x,y,b->w,b->h,b->fg);
        } else if(b->type==BOX_TEXT) {
            int hot=b->href && *u->hover && !strcmp(u->hover,b->href);
            if(b->bg!=WAVE_TRANSPARENT) rect(c,b->x,y,b->w,b->h,b->bg);
            wave_text(c,b->x,y,b->text,b->length,hot?ACCENT:b->fg,b->size,b->flags|(hot?W_UNDERLINE:0));
            if(u->finding && u->find.total) highlight(u,c,b,i,y);
            visible_words++;
        } else if(b->type==BOX_VECTOR) {
            const WaveFrame *pic=wave_tag(b->node,"canvas")?wave_canvas_view(b->node):
                wave_svg_paint(d,b->node,b->w,b->h,b->fg);
            if(pic) {picture(c,pic,b->x,y,b->w,b->h,0,1);visible_words++;}
        } else if(b->type==BOX_MEDIA) {
            if(d->assets[b->asset].kind!=W_IMAGE && b->radius)
                round_box(c,b->x,y+3,b->w,b->h,b->radius,0xd6e0ea);
            media(u,c,b->asset,b->x,y,b->w,b->h,b->radius);
            visible_words++;
        } else if(b->type==BOX_DISCLOSURE) {
            int x=b->x+8,cy=y+w_min(b->h/2,b->size/2+3);
            if(wave_has(b->node,"open")) {
                stroke(c,x-4,cy-2,x,cy+2,1.8f,b->fg);stroke(c,x,cy+2,x+4,cy-2,1.8f,b->fg);
            } else {
                stroke(c,x-2,cy-4,x+2,cy,1.8f,b->fg);stroke(c,x+2,cy,x-2,cy+4,1.8f,b->fg);
            }
            if(b->text && b->w>22) wave_label(c,b->x+22,y,b->w-22,
                lang()==LANG_ZH?"详细信息":b->text,b->fg,b->size,W_BOLD);
            visible_words++;
        } else {form(u,c,b,y);visible_words++;}
        if(i==u->focus_idx) frame(c,b->x-2,y-2,b->w+4,b->h+4,ACCENT);
    }
    if(!visible_words && d->scripted && !u->scroll && d->height<=height)
        center(c,12,W_BAR+72,u->width-24,"Wave could not display this page. Some web APIs are unavailable.",SUB,16,0);
    if(d->height>height && height>30) {
        int size=w_max(28,(int)((int64_t)height*height/d->height));
        int top=(int)((int64_t)u->scroll*(height-size)/(d->height-height));
        round_box(c,u->width-8,W_BAR+top,5,size,2,u->mx>=u->width-12?ACCENT:0x93a9bf);
    }
}
WTabMenu wave_tab_menu(WaveUI *u)
{
    int width=w_min(u->width-28,362);
    return (WTabMenu){u->width-width-16,W_BAR+5,width,
        w_clamp((u->height-W_BAR-24)/(u->ntabs+1),26,52)};
}
static void tabs(WaveUI *u,Canvas *c)
{
    WTabMenu m=wave_tab_menu(u);
    int x=m.x,y=m.y,w=m.width,h=m.row*(u->ntabs+1);
    round_box(c,x-6,y-3,w+12,h+12,17,0xb7cbe1);
    round_box(c,x-5,y-5,w+10,h+10,16,C_WHITE);
    for(int i=0;i<=u->ntabs;i++,y+=m.row) {
        int selected=i==u->tab,hot=inside(u->mx,u->my,x,y,w,m.row);
        int cy=y+m.row/2;
        if(selected || hot) round_box(c,x,y+1,w,m.row-2,11,selected?0xe6f2ff:0xf2f6fa);
        if(i==u->ntabs) {
            stroke(c,x+14,cy,x+26,cy,1.8f,ACCENT);
            stroke(c,x+20,cy-6,x+20,cy+6,1.8f,ACCENT);
            wave_label(c,x+42,cy-7,w-122,lang()==LANG_ZH?"新建标签页":"New tab",ACCENT,14,W_BOLD);
            wave_label(c,x+w-67,cy-6,62,"Ctrl+T",SUB,12,0);
            break;
        }
        WTab *t=u->tabs+i;
        const char *title=selected?u->doc.title:t->title;
        const char *url=selected?u->url:t->visits[t->pos].url;
        char num[2]={(char)('1'+i),0};
        round_box(c,x+9,cy-11,22,22,7,selected?ACCENT:0xe2ebf5);
        center(c,x+9,cy-6,22,num,selected?C_WHITE:SUB,12,W_BOLD);
        int second=m.row>=42 && *title && strcmp(title,url);
        wave_label(c,x+42,cy-(second?16:7),w-84,*title?title:url,selected?ACCENT:INK,14,W_BOLD);
        if(second) wave_label(c,x+42,cy+3,w-84,url,SUB,12,0);
        int close=hot && u->mx>=x+w-40;
        if(close) disc(c,x+w-20,cy,11,0xfce1e6);
        nav_icon(c,ACT_CANCEL,x+w-20,cy,close?0xbb344f:SUB,0);
    }
}
void wave_paint(WaveUI *u,Canvas *c)
{
    if(u->fillscreen && u->playing>=0) {
        media(u,c,u->playing,0,0,u->width,u->height,0);
        if(*u->message && (int)(u->notice_until-u->now)>0) {
            int w=w_min(u->width-24,wave_measure(u->message,15,0)+32);
            round_box(c,(u->width-w)/2,18,w,36,17,0x193452);
            center(c,(u->width-w)/2,28,w,u->message,C_WHITE,15,0);
        }
        return;
    }
    if(c->cy0<c->oy+W_BAR) toolbar(u,c);
    if(u->loading || u->load_error || !u->doc.root) {
        rect(c,0,W_BAR,u->width,u->height-W_BAR,PANEL);
        int y=W_BAR+w_max(20,(u->height-W_BAR)/3-34);
        center(c,12,y,u->width-24,u->loading?(lang()==LANG_ZH?"正在打开网页…":"Opening page..."):
               (lang()==LANG_ZH?"无法载入网页":"Unable to load page"),INK,22,W_BOLD);
        center(c,12,y+42,u->width-24,u->loading?u->url:u->message,SUB,15,0);
        if(u->load_error) center(c,8,y+82,u->width-16,lang()==LANG_ZH?"按 F5 重试    /    按 Ctrl+L 输入新地址":"F5 to retry    /    Ctrl+L for a new address",ACCENT,14,0);
        if(u->menu) tabs(u,c);
        return;
    }
    page(u,c);
    const char *notice=(int)(u->notice_until-u->now)>0 && *u->message?u->message:u->hover;
    if(*notice) {
        int w=w_min(u->width-16,wave_measure(notice,14,0)+26);
        round_box(c,8,u->height-35,w,29,13,0x1c3651);
        wave_label(c,20,u->height-28,w-24,notice,C_WHITE,14,0);
    }
    if(u->menu) tabs(u,c);
}
