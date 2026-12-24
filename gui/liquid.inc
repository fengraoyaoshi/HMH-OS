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
                if ((unsigned)y>=(unsigned)g_screen.h) continue;
                for(int i=0;i<w;++i) {
                    int x=roundf(pen+a.x*scale)+i;
                    if ((unsigned)x>=(unsigned)g_screen.w) continue;
                    int u=(i*2+1)*a.w*128/w-128, v=(j*2+1)*a.h*128/h-128;
                    if (u<0) u=0;
                    if (v<0) v=0;
                    int k=a.off+(v>>8)*a.w+(u>>8);
                    int dx=(u>>8)+1<a.w, dy=(v>>8)+1<a.h?a.w:0;
                    int fx=u&255, fy=v&255;
                    int alpha=((mask[k]*(256-fx)+mask[k+dx]*fx)*(256-fy)+
                               (mask[k+dy]*(256-fx)+mask[k+dy+dx]*fx)*fy)>>16;
                    unsigned *dst=g_screen.px+(size_t)y*g_screen.w+x;
                    if(alpha) *dst=blend(*dst,pass?0xfaffff:0x041633,pass?alpha:alpha/3);
                }
            }
            pen+=scale*a.advance;
        }
    }
}

static float unit(float t) { return t<0?0:t>1?1:t; }
static unsigned mix_rgb(unsigned a,unsigned b,float t) { return blend(a,b,(int)(255*unit(t))); }
static float bell(float x) { return 1.f/(1.f+x*x); }

/* Refract a blurred sample along the normal of the rounded edge. */
static void lens(int x,int y,int w,int h,float r,int dark)
{
    Canvas *c=&g_screen;
    float hw=w*.5f, hh=h*.5f;
    for(int j=-3;j<h+8;j++) {
        if ((unsigned)(y+j)>=(unsigned)c->h) continue;
        /* Past the rounded rim, shift and glint vanish. The blurred source
         * changes once every four columns. Keep the exact two blend steps. */
        int margin=(int)ceilf(fmaxf(r,10.f));
        int fast=(g_wall_blur && j>=margin && j<h-margin && r>=10.f &&
                  x+margin>=0 && x+w-margin<=c->w && w>2*margin);
        for(int i=-4;i<w+4;i++) {
            if(fast && i==margin) {
                float light=(dark?.07f:.16f)-.10f*(j+.5f-hh)/h;
                unsigned *row=c->px+(size_t)(y+j)*c->w;
                for(int k=x+margin;k<x+w-margin;){
                    int end=(k|3)+1;
                    if(end>x+w-margin) end=x+w-margin;
                    unsigned tint=mix_rgb(wall_soft(k,y+j),0x10234d,dark?.65f:.22f);
                    unsigned fill=mix_rgb(tint,0xe4f6ff,light);
                    while(k<end) row[k++]=fill;
                }
                i=w-margin-1;
                continue;
            }
            if ((unsigned)(x+i)>=(unsigned)c->w) continue;
            float u=i+.5f-hw,v=j+.5f-hh;
            float dx=fabsf(u)-hw+r,dy=fabsf(v)-hh+r;
            float nx=fmaxf(dx,0),ny=fmaxf(dy,0);
            float len=sqrtf(nx*nx+ny*ny);
            float d=r-len-fminf(0,fmaxf(dx,dy));
            unsigned *dst=c->px+(size_t)(y+j)*c->w+x+i;
            if(d<-.5f) {
                *dst=mix_rgb(*dst,0x021333,.27f*unit(1+d/8)*unit(.7f+v/h));
                continue;
            }
            if(len>0) { nx=copysignf(nx/len,u); ny=copysignf(ny/len,v); }
            float rim=unit(1-d/10), shift=15*rim*rim;
            int sx=x+i-(int)(nx*shift),sy=y+j-(int)(ny*shift);
            unsigned bg=*dst;
            if(g_wall_blur && (unsigned)sx<(unsigned)c->w && (unsigned)sy<(unsigned)c->h)
                bg=wall_soft(sx,sy);
            unsigned color=mix_rgb(bg,0x10234d,dark?.65f:.22f);
            float glint=unit(.57f-.30f*nx-.45f*ny);
            color=mix_rgb(color,0xe4f6ff,(dark?.07f:.16f)-.10f*v/h+.18f*rim*rim*glint);
            color=mix_rgb(color,C_WHITE,unit(1.55f-d)*(.32f+.6f*glint));
            *dst=mix_rgb(*dst,color,d+.5f);
        }
    }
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
    case TILE_WEB: /* compass */
        if (fabsf(r-32)<2 || (r>25 && r<29 && fabsf(sinf(12*a))<.36f)) return white;
        if (r<3.4f) return ink;
        if (fabsf(x+y)*.707f/10+fabsf(x-y)*.707f/33<1) return x>y?0xff7757:white;
        break;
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
    case TILE_DATA: /* storage */
        if(ax<29 && ay<31) {
            float z=sqrtf(1-x*x/841)*9;
            if(fabsf(y+21)<z || (y>-17+z && y<-2+z) || (y>3+z && y<21+z)) return white;
        }
        break;
    }
    return base;
}

#define TILE_MAX 112
typedef struct {int size,stamp; unsigned px[TILE_MAX*TILE_MAX];} IconCache;
static IconCache tiles[TILE_COUNT][3];
static void tile(int id,int x,int y,int s,int slot)
{
    static const unsigned pal[TILE_COUNT][2]={
        [TILE_CLOCK]={0x496483,0x091535}, [TILE_CALENDAR]={0xff9179,0xee2251},
        [TILE_WEB]={0x59d5ff,0x184de6}, [TILE_FILES]={0x77eaff,0x1780f8},
        [TILE_READER]={0xffcc63,0xfe651f}, [TILE_MANUAL]={0xcd94ff,0x7030db},
        [TILE_SETTINGS]={0xb3c6de,0x40546e}, [TILE_DATA]={0x8291ff,0x4331cd}
    };
    if(s<1 || s>TILE_MAX) return;
    IconCache *cache=&tiles[id][slot];
    int stamp=0;
    if(id==TILE_CLOCK || id==TILE_CALENDAR) {
        int hh,mm;
        sys_now(NULL,NULL,&icon_day,&hh,&mm,NULL,NULL);
        icon_minute=hh*60+mm;
        stamp=id==TILE_CLOCK?icon_minute:icon_day;
    }
    if(cache->size!=s || cache->stamp!=stamp) {
        cache->stamp=stamp;
        for(int j=0;j<s;j++) for(int i=0;i<s;i++) {
            float u=(i+.5f)/s,v=(j+.5f)/s;
            float d=-box_dist(u-.5f,v-.5f,.5f,.5f,.255f)*s;
            unsigned color=mix_rgb(pal[id][0],pal[id][1],.81f*v+.19f*u);
            float shine=unit(.5f-u*.6f-v*.36f);
            color=mix_rgb(color,C_WHITE,.6f*shine+.10f*unit((.59f-.17f*u-v)*35));
            color=mix_rgb(color,0xc8ffff,.50f*bell((d-2)*.46f)*v);
            color=mix_rgb(color,C_WHITE,.33f*bell((d-2)*.65f)*unit(1-u-v));
            color=mix_rgb(color,0x172451,.26f*bell((d-5)*.42f)*v);
            color=mix_rgb(color,C_WHITE,unit(1.65f-d)*(.86f-.48f*v));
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
            if((unsigned)(x+i)>=(unsigned)g_screen.w || (unsigned)(y+j)>=(unsigned)g_screen.h) continue;
            float d=box_dist(i-s*.5f,j-s*.5f-5,s*.48f,s*.48f,s*.24f);
            unsigned *p=g_screen.px+(size_t)(y+j)*g_screen.w+x+i;
            *p=mix_rgb(*p,0x0e1248,.32f*unit((8-d)/12));
        }
    }
    for(int j=0;j<s;j++) for(int i=0;i<s;i++) {
        if((unsigned)(x+i)>=(unsigned)g_screen.w || (unsigned)(y+j)>=(unsigned)g_screen.h) continue;
        unsigned p=cache->px[j*s+i];
        unsigned *dst=g_screen.px+(size_t)(y+j)*g_screen.w+x+i;
        *dst=blend(*dst,p&0xffffff,(p>>24)*93/100);
    }
}
