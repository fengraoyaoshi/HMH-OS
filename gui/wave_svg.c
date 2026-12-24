/* Wave inline SVG. Read only geometry and paint attributes. A vector never
 * runs code, requests subresources, or expands XML entities. Cache each
 * visible image in the document arena with independent size and work caps. */
#include "wave_doc.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define V_EDGES 1536
#define V_DIM 512
#define V_BYTES (1024*1024)
#define V_WORK 18000000
#define PI 3.141592653589793
typedef struct { double x,y; } Point;
typedef struct { double a,b,c,d,x,y; } Matrix;
typedef struct {
    Matrix mat;
    unsigned fill,stroke;
    double pen,alpha,opacity[2];
    int even;
} Brush;
typedef struct { Point a,b;int open; } Edge;
typedef struct { double x;int delta; } Crossing;
typedef struct {
    WaveFrame *frame;
    WDocument *doc;
    Brush brush;
    Point last,first;
    Edge edge[V_EDGES];
    int count;
} Shape;
typedef struct { WaveFrame frame;unsigned ink; } Cache;

static double range(double v,double min,double max) {return v<min?min:v>max?max:v;}
static const char *space(const char *s) {return s+strspn(s,",\r\n \t\f");}
static int number(const char **source,double *out)
{
    const char *s=space(*source);
    char *end;
    double x=strtod(s,&end);
    if(end==s || !isfinite(x) || fabs(x)>1000000) return 0;
    *source=end;*out=x;
    return 1;
}
static int numbers(const char **s,double *values,int count)
{
    for(int i=0;i<count;i++) if(!number(s,values+i)) return 0;
    return 1;
}
static double unit(const WNode *n,const char *key,double def)
{
    const char *s=wave_attr(n,key);
    double x;
    return number(&s,&x)?x:def;
}
static int view(const WNode *n,double a[4])
{
    const char *s=wave_attr(n,"viewbox");
    return numbers(&s,a,4) && a[2]>.001 && a[3]>.001;
}
double wave_svg_ratio(const WNode *n)
{
    double a[4];
    return view(n,a)?range(a[2]/a[3],.01,100):2;
}
static Point project(Matrix m,Point p)
{
    return (Point){m.a*p.x+m.c*p.y+m.x,m.b*p.x+m.d*p.y+m.y};
}
static Matrix multiply(Matrix m,Matrix r)
{
    Point t=project(m,(Point){r.x,r.y});
    Matrix a={m.a*r.a+m.c*r.b,m.b*r.a+m.d*r.b,
              m.a*r.c+m.c*r.d,m.b*r.c+m.d*r.d,t.x,t.y};
    if(fabs(a.a)+fabs(a.b)+fabs(a.c)+fabs(a.d)+fabs(a.x)+fabs(a.y)>1e8) return m;
    return a;
}
static Matrix transform(Matrix m,const char *s)
{
    for(int i=0;i<16 && *s;i++) {
        s=space(s);
        const char *p=strchr(s,'(');
        if(!p) break;
        const char *start=++p;
        double x[6];
        int count=0;
        while(count<6 && number(&p,x+count)) ++count;
        p=space(p);
        if(*p!=')' || !count || start-s>13) break;
        Matrix r={1,0,0,1,0,0};
        if(!strncmp(s,"translate",9)) r=(Matrix){1,0,0,1,x[0],count>1?x[1]:0};
        else if(!strncmp(s,"scale",5)) r=(Matrix){x[0],0,0,count>1?x[1]:x[0],0,0};
        else if(!strncmp(s,"matrix",6) && count==6) r=(Matrix){x[0],x[1],x[2],x[3],x[4],x[5]};
        else if(!strncmp(s,"rotate",6)) {
            double angle=x[0]*PI/180,c=cos(angle),v=sin(angle);
            r=(Matrix){c,v,-v,c,0,0};
            if(count==3) {r.x=x[1]*(1-c)+v*x[2];r.y=x[2]*(1-c)-v*x[1];}
        }
        m=multiply(m,r);
        s=p+1;
    }
    return m;
}
static unsigned paint(const char *s,unsigned ink,unsigned def)
{
    if(!strcasecmp(s,"none")) return WAVE_TRANSPARENT;
    if(!strcasecmp(s,"currentcolor")) return ink;
    int col=wave_color(s);
    return col<0?def:(unsigned)col;
}
static Brush brush(const WNode *n,Brush b,unsigned ink)
{
    b.mat=transform(b.mat,wave_attr(n,"transform"));
    b.fill=paint(wave_attr(n,"fill"),ink,b.fill);
    b.stroke=paint(wave_attr(n,"stroke"),ink,b.stroke);
    b.pen=range(unit(n,"stroke-width",b.pen),0,4096);
    b.alpha*=range(unit(n,"opacity",1),0,1);
    b.opacity[0]=range(unit(n,"fill-opacity",b.opacity[0]),0,1);
    b.opacity[1]=range(unit(n,"stroke-opacity",b.opacity[1]),0,1);
    if(wave_has(n,"fill-rule")) b.even=!strcmp(wave_attr(n,"fill-rule"),"evenodd");
    return b;
}
static void segment(Shape *s,Point p,int implicit)
{
    if(s->count>=V_EDGES) return;
    Matrix m=s->brush.mat;
    Point a=project(m,s->last),b=project(m,p);
    if(fabs(a.x)+fabs(a.y)+fabs(b.x)+fabs(b.y)<1e8 && (a.x!=b.x || a.y!=b.y))
        s->edge[s->count++]=(Edge){a,b,implicit};
    s->last=p;
}
static void move(Shape *s,Point p)
{
    segment(s,s->first,1);
    s->last=s->first=p;
}
static void cubic(Shape *s,Point b,Point c,Point d)
{
    Point a=s->last;
    for(int i=1;i<=16;i++) {
        double v=i/16.,u=1-v;
        Point q={u*u*u*a.x+3*u*u*v*b.x+3*u*v*v*c.x+v*v*v*d.x,
                 u*u*u*a.y+3*u*u*v*b.y+3*u*v*v*c.y+v*v*v*d.y};
        segment(s,q,0);
    }
}
/* Endpoint to center parameterization, SVG 2 implementation notes B.2. */
static void elliptical(Shape *s,const double *p,Point dest)
{
    double a=fabs(p[0]),b=fabs(p[1]);
    if(a<.0001 || b<.0001) {segment(s,dest,0);return;}
    Point from=s->last;
    double angle=p[2]*PI/180,c=cos(angle),v=sin(angle);
    double dx=(from.x-dest.x)*.5,dy=(from.y-dest.y)*.5;
    double x=(dx*c+dy*v)/a,y=(dy*c-dx*v)/b;
    double length=x*x+y*y;
    if(length<1e-18) {segment(s,dest,0);return;}
    if(length>1) {
        double f=sqrt(length);
        a*=f;b*=f;x/=f;y/=f;length=1;
    }
    double k=sqrt((1-length)/length)*(!!p[3]==!!p[4]?-1:1);
    double ox=k*y,oy=-k*x;
    double cx=(from.x+dest.x)*.5+c*ox*a-v*oy*b;
    double cy=(from.y+dest.y)*.5+v*ox*a+c*oy*b;
    double start=atan2(y-oy,x-ox),span=atan2(-y-oy,-x-ox)-start;
    if(p[4] && span<0) span+=2*PI;
    else if(!p[4] && span>0) span-=2*PI;
    int steps=1+(int)(fabs(span)*9);
    for(int i=1;i<steps;i++) {
        double t=start+span*i/steps,ax=a*cos(t),ay=b*sin(t);
        segment(s,(Point){cx+c*ax-v*ay,cy+v*ax+c*ay},0);
    }
    segment(s,dest,0);
}
static Point pair(const double *p,Point origin)
{
    return (Point){origin.x+p[0],origin.y+p[1]};
}
static void path(Shape *s,const char *str)
{
    char cmd=0,last=0;
    Point control={0};
    for(int k=0;k<2048 && s->count<V_EDGES;k++) {
        str=space(str);
        if(!*str) break;
        if(isalpha((unsigned char)*str)) cmd=*str++;
        if(!cmd) break;
        char c=(char)toupper((unsigned char)cmd);
        Point a=s->last,zero=cmd==c?(Point){0}:a;
        Point reflect={2*a.x-control.x,2*a.y-control.y};
        double p[7];
        if(c=='Z') {segment(s,s->first,0);cmd=0;}
        else if(c=='H' || c=='V') {
            if(!number(&str,p)) break;
            if(c=='H') a.x=zero.x+p[0];else a.y=zero.y+p[0];
            segment(s,a,0);
        } else if(c=='L' || c=='M') {
            if(!numbers(&str,p,2)) break;
            if(c=='M') {move(s,pair(p,zero));cmd=cmd=='M'?'L':'l';}
            else segment(s,pair(p,zero),0);
        } else if(c=='C' || c=='S') {
            Point b=(last=='S'||last=='C')?reflect:a;
            if(c=='C') {if(!numbers(&str,p,2)) break;b=pair(p,zero);}
            if(!numbers(&str,p,4)) break;
            control=pair(p,zero);
            cubic(s,b,control,pair(p+2,zero));
        } else if(c=='Q' || c=='T') {
            control=(last=='Q'||last=='T')?reflect:a;
            if(c=='Q') {if(!numbers(&str,p,2)) break;control=pair(p,zero);}
            if(!numbers(&str,p,2)) break;
            Point d=pair(p,zero);
            cubic(s,(Point){(a.x+2*control.x)/3,(a.y+2*control.y)/3},
                    (Point){(d.x+2*control.x)/3,(d.y+2*control.y)/3},d);
        } else if(c=='A') {
            if(!numbers(&str,p,3)) break;
            for(int i=3;i<=4;i++) {
                str=space(str);
                if(*str!='0' && *str!='1') return;
                p[i]=*str++-'0';
            }
            if(!numbers(&str,p+5,2)) break;
            elliptical(s,p,pair(p+5,zero));
        } else break;
        last=c;
    }
    segment(s,s->first,1);
}

static void geometry(Shape *s,WNode *n)
{
    s->last=s->first=(Point){0};s->count=0;
    if(wave_tag(n,"path")) path(s,wave_attr(n,"d"));
    else if(wave_tag(n,"rect")) {
        double x=unit(n,"x",0),y=unit(n,"y",0),w=unit(n,"width",0),h=unit(n,"height",0);
        if(w<=0 || h<=0) return;
        double rx=range(unit(n,"rx",unit(n,"ry",0)),0,w*.5);
        double ry=range(unit(n,"ry",rx),0,h*.5);
        move(s,(Point){x+rx,y});
        for(int i=0;i<4;i++) {
            double cx=(i<2?x+w-rx:x+rx),cy=(i==1||i==2?y+h-ry:y+ry);
            if(!rx || !ry) segment(s,(Point){cx,cy},0);
            else for(int k=0;k<=8;k++) {
                double angle=(i-1+k/8.)*PI*.5;
                segment(s,(Point){cx+rx*cos(angle),cy+ry*sin(angle)},0);
            }
        }
        segment(s,s->first,0);
    } else if(wave_tag(n,"circle") || wave_tag(n,"ellipse")) {
        double x=unit(n,"cx",0),y=unit(n,"cy",0),r=unit(n,"r",0);
        double rx=unit(n,"rx",r),ry=unit(n,"ry",r);
        if(rx<=0 || ry<=0) return;
        move(s,(Point){x+rx,y});
        for(int i=1;i<72;i++) {
            double t=i*(PI/36);
            segment(s,(Point){x+rx*cos(t),y+ry*sin(t)},0);
        }
        segment(s,s->first,0);
    } else if(wave_tag(n,"line")) {
        move(s,(Point){unit(n,"x1",0),unit(n,"y1",0)});
        segment(s,(Point){unit(n,"x2",0),unit(n,"y2",0)},0);
        s->brush.fill=WAVE_TRANSPARENT;
    } else if(wave_tag(n,"polyline") || wave_tag(n,"polygon")) {
        const char *list=wave_attr(n,"points");
        double p[2];
        if(!numbers(&list,p,2)) return;
        move(s,(Point){p[0],p[1]});
        while(numbers(&list,p,2)) segment(s,(Point){p[0],p[1]},0);
        segment(s,s->first,wave_tag(n,"polyline"));
    }
}
static void over(unsigned *pixel,unsigned fg,int alpha)
{
    if(alpha<=0) return;
    if(alpha>=255 || !(*pixel>>24)) {*pixel=fg|((unsigned)alpha<<24);return;}
    unsigned old=((*pixel>>24)*(255-alpha)+127)/255,total=old+(unsigned)alpha;
    unsigned value=total<<24;
    for(int shift=0;shift<=16;shift+=8) {
        unsigned b=(*pixel>>shift)&255,k=(fg>>shift)&255;
        value|=((b*old+k*alpha+total/2)/total)<<shift;
    }
    *pixel=value;
}
static int order(const void *a,const void *b)
{
    double x=((const Crossing *)a)->x,y=((const Crossing *)b)->x;
    return (x>y)-(x<y);
}
static int spend(WDocument *d,int steps)
{
    if(d->vector_work>V_WORK-steps) {d->vector_work=V_WORK;d->truncated=1;return 0;}
    d->vector_work+=steps;
    return 1;
}
/* Four vertical sub-samples with fractional horizontal coverage. */
static void fill_shape(Shape *s)
{
    WaveFrame *f=s->frame;
    Crossing xs[V_EDGES];
    double opacity=s->brush.alpha*s->brush.opacity[0];
    if(s->count<2 || s->brush.fill==WAVE_TRANSPARENT || !opacity) return;
    int min=f->h,max=0;
    for(int i=0;i<s->count;i++) {
        Edge e=s->edge[i];
        min=w_min(min,(int)fmin(e.a.y,e.b.y));
        max=w_max(max,1+(int)fmax(e.a.y,e.b.y));
    }
    for(int y=w_max(0,min);y<w_min(f->h,max);y++) {
        if(!spend(s->doc,4*(s->count+f->w))) return;
        double coverage[V_DIM]={0};
        for(int strip=0;strip<4;strip++) {
            double yy=y+(strip+.5)*.25;
            int size=0;
            for(int i=0;i<s->count;i++) {
                Point a=s->edge[i].a,b=s->edge[i].b;
                if((a.y>yy)==(b.y>yy)) continue;
                double x=a.x+(yy-a.y)*(b.x-a.x)/(b.y-a.y);
                xs[size++]=(Crossing){range(x,0,f->w),b.y>a.y?1:-1};
            }
            qsort(xs,(size_t)size,sizeof *xs,order);
            int winding=0;
            for(int k=0;k+1<size;k++) {
                winding+=xs[k].delta;
                if(s->brush.even?!(winding&1):!winding) continue;
                double a=xs[k].x,b=xs[k+1].x;
                for(int x=(int)a;x<b;x++)
                    coverage[x]+=(fmin(x+1,b)-fmax(x,a))*.25;
            }
        }
        for(int x=0;x<f->w;x++) if(coverage[x]>0)
            over(f->pixels+y*f->w+x,s->brush.fill,(int)(255*opacity*coverage[x]+.5));
    }
}
static void stroke_shape(Shape *s,uint8_t *mask)
{
    WaveFrame *f=s->frame;
    Matrix m=s->brush.mat;
    double radius=.5*s->brush.pen*sqrt(fabs(m.a*m.d-m.b*m.c));
    double alpha=s->brush.alpha*s->brush.opacity[1];
    if(!s->count || s->brush.stroke==WAVE_TRANSPARENT || !radius || !alpha) return;
    radius=range(radius,.25,512);
    if(!spend(s->doc,f->w*f->h)) return;
    memset(mask,0,(size_t)f->w*f->h);
    for(int i=0;i<s->count;i++) {
        if(s->edge[i].open) continue;
        Point a=s->edge[i].a,b=s->edge[i].b;
        double dx=b.x-a.x,dy=b.y-a.y,d2=dx*dx+dy*dy;
        if(d2<1e-12) continue;
        int l=w_max(0,(int)(fmin(a.x,b.x)-radius-1));
        int r=w_min(f->w,(int)(fmax(a.x,b.x)+radius+2));
        int t=w_max(0,(int)(fmin(a.y,b.y)-radius-1));
        int bottom=w_min(f->h,(int)(fmax(a.y,b.y)+radius+2));
        if(r<=l || bottom<=t) continue;
        if(!spend(s->doc,(r-l)*(bottom-t))) return;
        for(int y=t;y<bottom;y++) for(int x=l;x<r;x++) {
            double u=x+.5-a.x,v=y+.5-a.y;
            double q=range((u*dx+v*dy)/d2,0,1);
            u-=q*dx;v-=q*dy;
            int coverage=(int)(255*range(radius+.5-sqrt(u*u+v*v),0,1)+.5);
            uint8_t *k=mask+y*f->w+x;
            if(coverage>*k) *k=(uint8_t)coverage;
        }
    }
    for(int i=0;i<f->w*f->h;i++) if(mask[i])
        over(f->pixels+i,s->brush.stroke,(int)(mask[i]*alpha+.5));
}
static void raster(WDocument *d,const WNode *n,WaveFrame *f,unsigned ink)
{
    double box[4];
    if(!view(n,box)) {
        box[0]=box[1]=0;
        box[2]=range(unit(n,"width",f->w),1,100000);
        box[3]=range(unit(n,"height",f->h),1,100000);
    }
    double k=fmin(f->w/box[2],f->h/box[3]);
    Matrix origin={k,0,0,k,(f->w-k*box[2])*.5-k*box[0],(f->h-k*box[3])*.5-k*box[1]};
    Brush groups[12];
    groups[0]=brush(n,(Brush){.mat=origin,.stroke=WAVE_TRANSPARENT,.pen=1,
                               .alpha=1,.opacity={1,1}},ink);
    Shape *s=calloc(1,sizeof *s);
    uint8_t *mask=malloc((size_t)f->w*f->h);
    if(!s || !mask) {free(s);free(mask);return;}
    s->frame=f;s->doc=d;
    WDocument scratch={0};
    const char *p=n->text;
    int level=0;
    for(int tags=0;tags<384 && d->vector_work<V_WORK && (p=strchr(p,'<'));tags++) {
        p++;
        if(!strncmp(p,"!--",3)) {
            const char *end=strstr(p+3,"-->");
            if(!end) break;
            p=end+3;continue;
        }
        int closing=*p=='/';
        if(closing) p++;
        WNode temp={0};
        int i=0;
        while(isalpha((unsigned char)*p) && i<22) temp.name[i++]=(char)tolower((unsigned char)*p++);
        int closed=0;
        p=wave_attributes(&scratch,&temp,p,&closed);
        if(wave_tag(&temp,"g")) {
            if(closing) {if(level) --level;}
            else if(!closed) {
                if(level>=11) break;
                groups[level+1]=brush(&temp,groups[level],ink);level++;
            }
        } else if(!closing && wave_token("circle ellipse rect line path polygon polyline",temp.name)) {
            s->brush=brush(&temp,groups[level],ink);
            geometry(s,&temp);
            fill_shape(s);
            stroke_shape(s,mask);
        }
    }
    wave_release(&scratch);free(mask);free(s);
}
const WaveFrame *wave_svg_paint(WDocument *d,WNode *n,int w,int h,unsigned ink)
{
    if(!n || !n->text || w<1 || h<1) return NULL;
    Cache *cache=n->vector;
    if(!cache) {
        double scale=fmin(1.,(double)V_DIM/w_max(w,h));
        w=w_max(1,(int)(w*scale+.5));h=w_max(1,(int)(h*scale+.5));
        size_t size=(size_t)w*h*4;
        if(d->vector_bytes+size>V_BYTES) return NULL;
        cache=wave_alloc(d,sizeof *cache+size);
        if(!cache) return NULL;
        cache->frame=(WaveFrame){.pixels=(unsigned *)(cache+1),.w=w,.h=h};
        n->vector=cache;d->vector_bytes+=size;cache->ink=WAVE_TRANSPARENT;
    }
    if(cache->ink!=ink) {
        WaveFrame *f=&cache->frame;
        memset(f->pixels,0,(size_t)f->w*f->h*4);
        cache->ink=ink;
        raster(d,n,f,ink);
    }
    return &cache->frame;
}

/* The Canvas API shares the path rasterizer but has a separate work budget.
 * A frame is a fixed-size bitmap owned by its document, never by JS. */
int wave_draw_path(WDocument *d,WaveFrame *f,const char *data,const double m[6],
                   unsigned color,double alpha,double pen,int even)
{
    const int budget=4500000;
    if(!f || !f->pixels || f->w<1 || f->h<1 || f->w>V_DIM || f->h>V_DIM ||
       d->canvas_work>=budget || color>=WAVE_TRANSPARENT || alpha<=0) return 0;
    Shape *s=calloc(1,sizeof *s);
    if(!s) return 0;
    s->frame=f;s->doc=d;
    s->brush=(Brush){.mat={m[0],m[1],m[2],m[3],m[4],m[5]},.stroke=color,
                     .fill=color,.pen=pen,.alpha=alpha,.opacity={1,1},.even=even};
    int old=d->vector_work;
    d->vector_work=V_WORK-budget+d->canvas_work;
    path(s,data);
    if(pen>0) {
        uint8_t *mask=malloc((size_t)f->w*f->h);
        if(mask) {stroke_shape(s,mask);free(mask);}
    } else fill_shape(s);
    d->canvas_work=d->vector_work-(V_WORK-budget);
    d->vector_work=old;
    free(s);
    return 1;
}
