/* Desktop-only typography, optical surfaces and icon tiles. */
#include "shell_type.inc"
static int shell_index(int cp, int big)
{
    if (big) return cp - '0';
    if (cp >= 32 && cp < 127) return cp - 32;
    const unsigned char *s = (const unsigned char *)"时钟日历浏览器网页文件阅读手册设置数据星期一二三四五六年月电源关机重启取消";
    for (int i=95; *s; ++i) if (utf8_decode(&s)==cp) return i;
    return 0;
}

static void shell_text(int center, int baseline, const char *str, int size, int big)
{
    const ShellGlyph *glyph = big ? large_glyph : small_glyph;
    const unsigned char *mask = big ? large_pixels : small_pixels;
    float scale=(float)size/(big?160:21), width=0;
    const unsigned char *p=(const unsigned char *)str;
    while (*p) width+=scale*glyph[shell_index(utf8_decode(&p),big)].advance;
    for(int pass=0; pass<2; ++pass) {
        p=(const unsigned char *)str;
        float pen=center-width*.5f;
        while (*p) {
            ShellGlyph a=glyph[shell_index(utf8_decode(&p),big)];
            int w=roundf(a.w*scale), h=roundf(a.h*scale);
            for(int j=0;j<h;++j) {
                int y=baseline+roundf(a.y*scale)+j+(pass?0:2);
                if(y<g_screen.cy0 || y>=g_screen.cy1) continue;
                for(int i=0;i<w;++i) {
                    int x=roundf(pen+a.x*scale)+i;
                    if(x<g_screen.cx0 || x>=g_screen.cx1) continue;
                    int u=(i*2+1)*a.w*128/w-128, v=(j*2+1)*a.h*128/h-128;
                    if (u<0) u=0;
                    if (v<0) v=0;
                    int k=a.off+(v>>8)*a.w+(u>>8);
                    int dx=(u>>8)+1<a.w, dy=(v>>8)+1<a.h?a.w:0;
                    int fx=u&255, fy=v&255;
                    int alpha=((mask[k]*(256-fx)+mask[k+dx]*fx)*(256-fy)+
                               (mask[k+dy]*(256-fx)+mask[k+dy+dx]*fx)*fy)>>16;
                    unsigned *dst=g_screen.px+(size_t)y*g_screen.w+x;
                    if(!alpha) continue;
                    if(big && pass) {
                        /* Keep the glyph contour bright around a translucent core. */
                        int stride=a.w;
                        int core=0;
                        if((u>>8)>=2 && (v>>8)>=2 && (u>>8)+2<a.w && (v>>8)+2<a.h)
                            core=(mask[k-2]+mask[k+2]+mask[k-stride*2]+mask[k+stride*2])/4;
                        int shade=core>180?(core-180)*(85+j*65/h)/100:0;
                        unsigned ice=blend(0xffffff,0xc8f3ff,shade*2);
                        *dst=blend(*dst,ice,alpha*(255-shade)/255);
                    } else *dst=blend(*dst,pass?0xfaffff:0x041633,pass?alpha:alpha/(big?5:3));
                }
            }
            pen+=scale*a.advance;
        }
    }
}

static float unit(float t) { return t<0?0:t>1?1:t; }
static unsigned mix_rgb(unsigned a,unsigned b,float t) { return blend(a,b,(int)(255*unit(t))); }
static float bell(float x) { return 1.f/(1.f+x*x); }

/* Backdrop glass. Only the curved band needs refraction. The flat area
 * interpolates the quarter-resolution blur in spans, without a second
 * framebuffer or a blur pass during animation. */
static inline unsigned glass_mix(unsigned a,unsigned b,int t)
{
    unsigned rb=((a&0xff00ff)*(256-t)+(b&0xff00ff)*t)>>8;
    unsigned g=((a&0x00ff00)*(256-t)+(b&0x00ff00)*t)>>8;
    return (rb&0xff00ff)|(g&0x00ff00);
}

/* One moving lens per active surface. A column carries displacement,
 * slope and a focused reflection. No frame-sized distortion texture. */
typedef struct {float rise, slope, energy, skew;} GlassColumn;
#define GLASS_COLUMNS 1100
static void glass_profile(GlassColumn *cols,int w,int h,const GlassFlow *f)
{
    float radius=f->width;
    for(int i=0;i<w;i++) {
        float a=(i+.5f-f->center)/radius;
        float envelope=unit(1-a*a*.21f);
        float peak=bell(2*a)*envelope*envelope;
        float tail=bell(3.4f*(a+.74f))*envelope;
        float edge=unit(fminf(i,w-i-1)/(.46f*h));
        float energy=f->power*peak;
        cols[i].energy=energy;
        cols[i].skew=f->power*(peak-tail*.74f);
        cols[i].rise=f->lift*edge*peak;
    }
    for(int i=0;i<w;i++)
        cols[i].slope=(cols[i+(i+1<w)].rise-cols[i-(i>0)].rise)*.5f;
}

/* Feed the displaced wallpaper back through the curved area. The bright
 * crest and darker wake sit below all glyphs and never displace the text. */
static void glass_reflection(unsigned *row,const GlassColumn *cols,
                             int x,int py,int from,int to,float v,int light)
{
    float band=1.f-2.f*v;
    for(int px=from;px<to;px++) {
        const GlassColumn *z=&cols[px-x];
        if(z->energy<.002f && fabsf(z->skew)<.002f) continue;
        int sx=px+(int)(22*z->skew+z->slope*15);
        int sy=py+(int)(z->rise+z->energy*band*19);
        if(sx<0) sx=0;
        if(sx>=g_wall_w) sx=g_wall_w-1;
        if(sy<0) sy=0;
        if(sy>=g_wall_h) sy=g_wall_h-1;
        unsigned ink=glass_mix(row[px],wall_color(sx,sy),(int)(z->energy*76));
        float shine=z->skew+.36f*z->energy;
        if(shine<0) ink=mix_rgb(ink,0x0b1d60,-shine*.36f);
        else ink=mix_rgb(ink,light?0xffffff:0x9ff6ff,shine*(.16f+.17f*band*band));
        row[px]=ink;
    }
}
static void glass_draw(Canvas *c,int x,int y,int w,int h,int radius,
                       unsigned tone,int opacity,int style,const GlassColumn *cols,
                       const GlassFlow *tide)
{
    if(w<=0 || h<=0) return;
    if(!g_wall || g_wall_w!=c->w || g_wall_h!=c->h || !g_wall_blur) {
        rect_round(c,x,y,w,h,radius,tone);
        return;
    }
    x+=c->ox;
    y+=c->oy;
    int left=x<c->cx0?c->cx0:x, right=x+w>c->cx1?c->cx1:x+w;
    int top=y-(cols?16:0),bottom=y+h;
    if(top<c->cy0) top=c->cy0;
    if(bottom>c->cy1) bottom=c->cy1;
    if(left>=right || top>=bottom) return;
    int base=style==GLASS_BASE, action=style==GLASS_ACTION;
    int shell=style==GLASS_SHELL;
    int r=radius;
    if(r>w/2) r=w/2;
    if(r>h/2) r=h/2;
    int band=base?0:r<10?r:10;
    int margin=r>band?r:band;
    float strength=action?1.f:shell?.94f:.62f;
    float invw=1.f/w,invh=1.f/h;
    int bw=(c->w+3)/4;
    int light=theme.panel>0x808080 && !shell;
    float focus=action ? .16f+.63f*unit((float)y/c->h) : .18f;
    for(int py=top;py<bottom;py++) {
        unsigned *row=c->px+(size_t)py*c->w;
        int j=py-y, edge=j<h-1-j?j:h-1-j;
        float v=unit((j+.5f)*invh);
        /* A sloping softbox reflection fades into the face. */
        int sheen=base?0:(int)((action?40:shell?44:23)*unit(1-2.4f*v));
        unsigned dye=glass_mix(tone,0xedfbff,sheen);
        /* The thicker middle of a card magnifies the background vertically. */
        int offset=style==GLASS_CARD ? (int)((.5f-v)*(h<140?h*.18f:26.f)) : 0;
        /* A travelling compression of the sheet beneath a page change.
         * Compute it once per scanline, before compositing text or controls. */
        if(tide) {
            float k=(j-tide->center)/tide->width;
            float peak=tide->power*bell(2.6f*k);
            offset+=(int)(tide->lift*peak);
            dye=glass_mix(dye,light?0xffffff:0x81dfff,(int)(peak*49));
        }
        int sy=py+offset;
        if(sy<0) sy=0;
        if(sy>=c->h) sy=c->h-1;
        const unsigned *p=g_wall_blur+(size_t)(sy>>2)*bw;
        const unsigned *q=sy/4+1<(c->h+3)/4?p+bw:p;
        int inset=edge>=r?band:margin;
        int mid0=x+inset,mid1=x+w-inset;
        if(mid0<left) mid0=left;
        if(mid1>right) mid1=right;
        int flat=edge>=band && mid0<mid1 && (!cols || j>=band+6);
        for(int px=left;px<right;) {
            if(flat && px==mid0) {
                int t=(sy&3)*64;
                int k=px>>2;
                unsigned a=glass_mix(glass_mix(p[k],q[k],t),dye,opacity);
                while(px<mid1) {
                    int stop=(px|3)+1;
                    if(k+1<bw) k++;
                    unsigned b=glass_mix(glass_mix(p[k],q[k],t),dye,opacity);
                    if(!(px&3) && stop<=mid1) {
                        unsigned m=half_rgb(a,b);
                        row[px]=a;
                        row[px+1]=half_rgb(a,m);
                        row[px+2]=m;
                        row[px+3]=half_rgb(m,b);
                        px=stop;
                    } else {
                        while(px<stop && px<mid1) {
                            row[px]=glass_mix(a,b,(px&3)*64);
                            px++;
                        }
                    }
                    a=b;
                }
                if(cols) glass_reflection(row,cols,x,py,mid0,mid1,v,light);
                continue;
            }
            int i=px-x;
            int side=i<w-1-i?i:w-1-i;
            float above=j+(cols?cols[i].rise:0.f);
            float near=fminf(above,h-1-j);
            float d=fminf(side,near)+.5f;
            float nx=side<near?1.f:0.f,ny=1.f-nx;
            if(side<r && near<r) {
                float dx=r-side-.5f,dy=r-near-.5f;
                float len=sqrtf(dx*dx+dy*dy);
                d=r-len;
                if(d<=-.5f) {px++;continue;}
                nx=dx/len;
                ny=dy/len;
            }
            if(i<w/2) nx=-nx;
            if(d<=-.5f) {px++;continue;}
            if(above<h-1-j) {
                ny=-ny;
                if(cols) nx-=cols[i].slope*fabsf(ny);
            }
            float fall=unit(1-d/(band?band:1)),bend=fall*fall;
            float shift=(shell?34:action?30:46)*bend;
            if(cols) shift*=1+.75f*cols[i].energy;
            int sx=px-(int)(nx*shift),ty=sy-(int)(ny*shift);
            if(sx<0) sx=0;
            if(sx>=c->w) sx=c->w-1;
            if(ty<0) ty=0;
            if(ty>=c->h) ty=c->h-1;
            unsigned bg=wall_soft(sx,ty);
            /* Recover the bright, sharp fold of the wallpaper near the bevel. */
            if(bend>.02f) bg=glass_mix(bg,wall_color(sx,ty),(int)(220*bend));
            unsigned color=glass_mix(bg,dye,opacity-(int)(opacity*.56f*bend));
            float u=(i+.5f)*invw;
            float key=unit(.43f-.43f*nx-.54f*ny-.46f*u+.18f*v);
            float back=unit(.68f*nx+.87f*ny+.8f*u-.61f);
            float glint=unit(key+.9f*back);
            if(action) glint=unit(.68f*glint+.76f*bell(9*(u-focus)));
            float shine=strength*(.22f+.78f*glint);
            color=mix_rgb(color,0x020e36,(light?.10f:.25f)*fall*unit(d-1));
            color=mix_rgb(color,0xaffaff,shine*(.45f*bell((d-3.3f)*.8f)+.21f*bend));
            if(action) color=mix_rgb(color,theme.accent,.84f*unit(2.65f-d));
            color=mix_rgb(color,C_WHITE,unit(1.7f-d)*(.08f+.92f*shine));
            if(cols) {
                unsigned under=row[px];
                row[px]=color;
                glass_reflection(row,cols,x,py,px,px+1,v,light);
                color=mix_rgb(row[px],C_WHITE,cols[i].energy*.8f*unit(1-d/5));
                row[px]=under;
            }
            row[px]=d>=.5f?color:mix_rgb(row[px],color,d+.5f);
            px++;
        }
    }
}

void wm_glass(Canvas *c,int x,int y,int w,int h,int radius,unsigned tone,int opacity,int style)
{
    glass_draw(c,x,y,w,h,radius,tone,opacity,style,NULL,NULL);
}

void wm_flow_glass(Canvas *c,int x,int y,int w,int h,int radius,unsigned tone,
                   int opacity,int style,GlassFlow flow)
{
    if(style==GLASS_BASE && flow.width>0 && flow.power>.001f) {
        glass_draw(c,x,y,w,h,radius,tone,opacity,style,NULL,&flow);
        return;
    }
    if(w<2 || h<2 || w>GLASS_COLUMNS || flow.width<=0 || flow.power<=.001f) {
        wm_glass(c,x,y,w,h,radius,tone,opacity,style);
        return;
    }
    GlassColumn profile[GLASS_COLUMNS];
    flow.power=unit(flow.power);
    flow.lift=fmaxf(-6.f,fminf(16.f,flow.lift));
    glass_profile(profile,w,h,&flow);
    glass_draw(c,x,y,w,h,radius,tone,opacity,style,profile,NULL);
}

static void lens_flow(int x,int y,int w,int h,float r,int dark,GlassFlow flow)
{
    Canvas *c=&g_screen;
    /* Soft shadow outside the silhouette, skipping the covered interior. */
    int rad=(int)(r+.5f);
    for(int j=-3;j<h+8;j++) {
        if(y+j<c->cy0 || y+j>=c->cy1) continue;
        float dy=fmaxf(0,fabsf(j+.5f-h*.5f)-h*.5f+rad);
        for(int i=-4;i<w+4;i++) {
            if(i==rad && w>2*rad && j>=0 && j<h) {i=w-rad-1;continue;}
            if(x+i<c->cx0 || x+i>=c->cx1) continue;
            float dx=fmaxf(0,fabsf(i+.5f-w*.5f)-w*.5f+rad);
            float d=sqrtf(dx*dx+dy*dy)-rad;
            if(d>0 && d<8) {
                unsigned *p=c->px+(size_t)(y+j)*c->w+x+i;
                *p=mix_rgb(*p,0x021337,.32f*unit(1-d/8)*unit(.22f+(float)j/h));
            }
        }
    }
    wm_flow_glass(c,x,y,w,h,rad,dark?0x071735:0xb2dfff,dark?151:54,GLASS_SHELL,flow);
}

static void lens(int x,int y,int w,int h,float r,int dark)
{
    lens_flow(x,y,w,h,r,dark,(GlassFlow){0});
}

static float box_dist(float x,float y,float w,float h,float r)
{
    x=fabsf(x)-w+r; y=fabsf(y)-h+r;
    float a=fmaxf(x,0),b=fmaxf(y,0);
    return sqrtf(a*a+b*b)+fminf(fmaxf(x,y),0)-r;
}
static float stroke(float x,float y,float ax,float ay,float bx,float by)
{
    float u=bx-ax,v=by-ay;
    float t=unit(((x-ax)*u+(y-ay)*v)/(u*u+v*v));
    x-=ax+u*t; y-=ay+v*t;
    return sqrtf(x*x+y*y);
}

/* Draw each glyph in a 100-unit optical grid. */
static int icon_day, icon_minute;
static unsigned symbol_color(int id,float x,float y,unsigned base)
{
    float r=sqrtf(x*x+y*y), a=atan2f(y,x);
    unsigned white=0xfaffff, ink=0x13294c;
    float ax=fabsf(x),ay=fabsf(y);
    switch(id) {
    case TILE_POWER: {
        /* A frosted H with a shallow wave across its crossbar. */
        float stem=box_dist(ax-19,y,7,29,4);
        float bridge=box_dist(x,y+2.8f*sinf(x*.085f),20,6,2);
        float edge=fminf(stem,bridge);
        if(edge<0) return mix_rgb(white,0xbbeaff,unit((y+6)/42));
        if(edge<3 && y>0) return mix_rgb(base,0x102c78,.30f*(1-edge/3));
        break;
    }
    case TILE_CLOCK: /* clock */
        if (r<35) {
            if (r>32) return 0xb9e1ff;
            if (r>26 && fabsf(sinf(6*a))<.195f) return 0x455879;
            float m=icon_minute*.104719755f, h=m/12;
            if (r<3.3f || stroke(x,y,0,0,21*sinf(m),-21*cosf(m))<2.0f ||
                stroke(x,y,0,0,15*sinf(h),-15*cosf(h))<2.7f) return ink;
            if (stroke(x,y,1,-3,-7,24)<1.25f) return 0xfe593c;
            return white;
        }
        break;
    case TILE_CALENDAR: /* calendar */
        if (box_dist(ax-15,y+26,3,8,3)<0) return white;
        if (box_dist(x,y-2,31,28,7)<0) {
            if (y<-12) return 0xffdfdd;
            int digit=icon_day;
            if(icon_day>=10) {
                digit=x<0?icon_day/10:icon_day%10;
                x+=x<0?10:-10;
            }
            ShellGlyph g=small_glyph['0'-32+digit];
            int i=(int)floorf((x+10)*.6f)-g.x, j=(int)floorf((y-21)*.6f)-g.y;
            if(i>=0 && j>=0 && i<g.w && j<g.h)
                return mix_rgb(white,0xe73452,small_pixels[g.off+j*g.w+i]/255.f);
            return white;
        }
        break;
#ifdef HMH_WAVE
    case TILE_WEB: /* compass */
        if (fabsf(r-32)<2 || (r>25 && r<29 && fabsf(sinf(12*a))<.36f)) return white;
        if (r<3.4f) return ink;
        if (fabsf(x+y)*.707f/10+fabsf(x-y)*.707f/33<1) return x>y?0xff7757:white;
        break;
#endif
    case TILE_FILES: /* folder */
        if(box_dist(x,y-6,33,20,5)<0) return mix_rgb(0xffffff,0xade7ff,(y+14)/40);
        if(box_dist(x,y+3,32,19,5)<0 || box_dist(x+16,y+21,16,6,4)<0) return 0x85d5ff;
        break;
    case TILE_READER: /* open book */
        if (ax>2 && ax<32 && fabsf(y-2+5*sinf((ax-2)*.105f))<23) {
            if(ax>7 && ax<26 && (fabsf(y+10)<1.4f || fabsf(y+2)<1.4f)) return 0xffb971;
            return white;
        }
        break;
    case TILE_README:
        if(box_dist(x,y,22,30,5)<0) {
            if(x>4 && y<-13 && x-y>31) return 0x94e8ec;
            if(ax<14 && (fabsf(y+9)<2 || fabsf(y)<2 || fabsf(y-9)<2 || (x<5 && fabsf(y-18)<2))) return 0x087491;
            return white;
        }
        break;
    case TILE_MANUAL: /* manual */
        if(box_dist(x,y,24,31,5)<0) {
            if(y<-10 && x>4 && x<16 && y<-10-fabsf(x-10)*.7f) return 0xff7392;
            if (ax<15 && (fabsf(y+4)<1.8f || fabsf(y-6)<1.8f || (x<6 && fabsf(y-16)<1.8f))) return 0x9975eb;
            return white;
        }
        break;
    case TILE_SETTINGS: /* gear */
        if (r<10) return base;
        if (r<15 || (r>19 && r<26+7*unit(1.4f*cosf(10*a)))) return white;
        break;
    case TILE_DOWNLOADS: /* down arrow into a tray */
        if(box_dist(x,y+10,4,21,4)<0 || stroke(ax,y,0,15,16,-1)<4 ||
           (box_dist(x,y-18,30,13,9)<0 && (y>23 || (ax>23 && y>9)))) return white;
        break;
    case TILE_APPS: /* package library */
        if(x>0 && y>0) {
            if(box_dist(x-17,y-17,4,14,4)<0 || box_dist(x-17,y-17,14,4,4)<0) return white;
        }else if(box_dist(ax-17,ay-17,13,13,6)<0) return white;
        break;
    }
    return base;
}

#define TILE_MAX 112
/* Keep two size classes in the previous three-bitmap budget. Motion
 * reversals frequently revisit sizes, so key by rendered pixels rather
 * than by UI slot. The clock and calendar carry a separate time stamp. */
typedef struct {int size,stamp,id; unsigned touched,*px;} IconCache;
enum { SMALL_EDGE=64, SMALL_COUNT=TILE_COUNT*3, LARGE_COUNT=TILE_COUNT*2 };
static unsigned small_pixels_cache[SMALL_COUNT][SMALL_EDGE*SMALL_EDGE];
static unsigned large_pixels_cache[LARGE_COUNT][TILE_MAX*TILE_MAX];
static IconCache icon_bank[SMALL_COUNT+LARGE_COUNT];
static IconCache *pinned_icons[ICON_COUNT];
static IconCache *icon_entry(int id,int size,int stamp)
{
    static unsigned generation;
    int small=size<=SMALL_EDGE;
    int n=small?SMALL_COUNT:LARGE_COUNT;
    IconCache *bank=icon_bank+(small?0:SMALL_COUNT);
    unsigned now=++generation;
    int oldest=0;
    for(int k=0;k<n;k++) {
        IconCache *entry=bank+k;
        if(!entry->size) {oldest=k;break;}
        if(entry->id==id && entry->size==size && entry->stamp==stamp) {
            entry->touched=now;
            return entry;
        }
        if(now-entry->touched>now-bank[oldest].touched) oldest=k;
    }
    IconCache *entry=bank+oldest;
    *entry=(IconCache){.id=id,.stamp=stamp,.touched=now,
          .px=small?small_pixels_cache[oldest]:large_pixels_cache[oldest]};
    return entry;
}
static void tile(int id,int x,int y,int s,int slot)
{
    static const unsigned pal[ICON_COUNT][2]={
        [TILE_POWER]={0x15c9f3,0x4441cd},
        [TILE_CLOCK]={0x496483,0x091535}, [TILE_CALENDAR]={0xff9179,0xee2251},
#ifdef HMH_WAVE
        [TILE_WEB]={0x59d5ff,0x184de6},
#endif
        [TILE_FILES]={0x77eaff,0x1780f8},
        [TILE_READER]={0xffcc63,0xfe651f}, [TILE_README]={0x54e7d3,0x006d92}, [TILE_MANUAL]={0xcd94ff,0x7030db},
        [TILE_SETTINGS]={0xb3c6de,0x40546e}, [TILE_APPS]={0x8291ff,0x4331cd},
        [TILE_DOWNLOADS]={0x4ee5bf,0x007f9d}
    };
    if(s<1 || s>TILE_MAX) return;
    int stamp=0;
    if(id==TILE_CLOCK || id==TILE_CALENDAR) {
        int hh,mm;
        sys_now(NULL,NULL,&icon_day,&hh,&mm,NULL,NULL);
        icon_minute=hh*60+mm;
        stamp=id==TILE_CLOCK?icon_minute:icon_day;
    }
    IconCache *cache=icon_entry(id,s,stamp);
    if(slot==2) pinned_icons[id]=cache;
    if(!cache->size) {
        for(int j=0;j<s;j++) for(int i=0;i<s;i++) {
            float u=(i+.5f)/s,v=(j+.5f)/s;
            float d=-box_dist(u-.5f,v-.5f,.5f,.5f,.255f)*s;
            unsigned color=mix_rgb(pal[id][0],pal[id][1],.81f*v+.19f*u);
            /* A curved softbox and two opposite highlights follow the bevel.
             * Compute these once per tile size, before rasterizing the glyph. */
            float bevel=d*65.f/s;
            float lit=unit(1.21f-u-v),bounce=unit(u+v-.77f);
            float curve=.20f+.35f*(u-.72f)*(u-.72f)-v;
            color=mix_rgb(color,0x0a1957,.26f*bell((bevel-5)*.52f));
            color=mix_rgb(color,0xfaffff,.32f*lit+.16f*unit(curve*90));
            color=mix_rgb(color,0xb7faff,(.12f+.60f*bounce)*bell((bevel-2)*.70f));
            color=mix_rgb(color,C_WHITE,.60f*bell((bevel-2)*.8f)*lit);
            color=mix_rgb(color,C_WHITE,unit(1.72f-d)*(.25f+.73f*(lit+bounce)));
            int red=0,green=0,blue=0;
            for(int k=0;k<4;k++) {
                float xx=(u-.5f)*100+(k&1?25:-25.f)/s;
                float yy=(v-.5f)*100+(k&2?25:-25.f)/s;
                unsigned q=symbol_color(id,xx,yy,color);
                red+=q>>16; green+=(q>>8)&255; blue+=q&255;
            }
            unsigned alpha=(unsigned)(unit(.5f+d)*255);
            cache->px[j*s+i]=(alpha<<24)|RGB(red/4,green/4,blue/4);
        }
        cache->size=s;
    }
    if(slot!=2) {
        for(int j=0;j<s+10;j++) for(int i=-7;i<s+7;i++) {
            if(x+i<g_screen.cx0 || x+i>=g_screen.cx1 || y+j<g_screen.cy0 || y+j>=g_screen.cy1) continue;
            float d=box_dist(i-s*.5f,j-s*.5f-5,s*.48f,s*.48f,s*.24f);
            unsigned *p=g_screen.px+(size_t)(y+j)*g_screen.w+x+i;
            *p=mix_rgb(*p,0x0e1248,.32f*unit((8-d)/12));
        }
    }
    for(int j=0;j<s;j++) for(int i=0;i<s;i++) {
        if(x+i<g_screen.cx0 || x+i>=g_screen.cx1 || y+j<g_screen.cy0 || y+j>=g_screen.cy1) continue;
        unsigned p=cache->px[j*s+i];
        unsigned *dst=g_screen.px+(size_t)(y+j)*g_screen.w+x+i;
        *dst=blend(*dst,p&0xffffff,(p>>24)*93/100);
    }
}
