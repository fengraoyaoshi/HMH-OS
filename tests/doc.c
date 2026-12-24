/* Parser, cascade, reflow, origin policy and input-boundary regressions. */
#include "wave_doc.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char url[]="https://site.test/docs/a/index.html?q=first#top";
static WDocument d;
static void urls(void)
{
    char buf[WAVE_URL];
#define OK(s,dest) do{ assert(wave_resolve(buf,url,(s)));assert(!strcmp(buf,(dest))); }while(0)
    OK("../cover.png","https://site.test/docs/cover.png");
    OK("./.././../clip.mp4?x#y","https://site.test/clip.mp4?x#y");
    OK("../../../clip.mp4","https://site.test/clip.mp4");
    OK("?v=2","https://site.test/docs/a/index.html?v=2");
    OK("#time","https://site.test/docs/a/index.html?q=first#time");
    OK("//second.test","https://second.test/");
    OK("/p/./q/..","https://site.test/p/");
    OK("http://[::1]:8888","http://[::1]:8888/");
    assert(wave_resolve(buf,"https://a.test","x") && !strcmp(buf,"https://a.test/x"));
    assert(!wave_resolve(buf,url,"file:///data/private"));
    assert(!wave_resolve(buf,url,"wave:home"));
    assert(!wave_resolve(buf,url,"javascript:void(0)"));
    assert(!wave_resolve(buf,url,"http://login:pass@site.test"));
    assert(!wave_resolve(buf,url,"https://site.test:65536/"));
    assert(!wave_resolve(buf,"file:///data/here","../etc/shadow"));
    assert(!wave_address(buf,"ftp://example.com"));
    assert(!wave_address(buf,"https://a\\b/c"));
    assert(wave_address(buf,"  good.example/test ") && !strcmp(buf,"https://good.example/test"));
    assert(wave_file_url(buf,"/data/100% space #1.mp4") &&
           !strcmp(buf,"file:///data/100%25%20space%20%231.mp4"));
    assert(wave_decode_path(buf,sizeof buf,"/data/%23%201%25?q") && !strcmp(buf,"/data/# 1%"));
    assert(!wave_decode_path(buf,sizeof buf,"/data/ab%00cd"));
    assert(!wave_decode_path(buf,sizeof buf,"/data/%x"));
    assert(!wave_decode_path(buf,3,"123"));
    assert(wave_kind("https://a/b.WEBM?d=1")==W_VIDEO);
    assert(wave_kind("http://a/C.Mp3#k")==W_AUDIO);
    assert(wave_kind("http://a/C.PNG")==W_IMAGE);
    assert(wave_kind("https://a/page?q=.mp4")==W_PAGE);
    assert(wave_same_page("http://a/#b","http://a/#c"));
    assert(!wave_same_page("https://a/?a","https://a/?b"));
}
static const WBox *word(const char *s)
{
    for(int i=0;i<d.nboxes;i++) {
        WBox *b=&d.boxes[i];
        if(b->type==BOX_TEXT && b->length==strlen(s) && !memcmp(b->text,s,b->length)) return b;
    }
    return NULL;
}
static void layout(void)
{
    const char html[]="<!doctype HTML><html><head><title> Wave &#38;  Test  </title>"
        "<base href='../media/'><link href='small.css' rel='stylesheet'>"
        "<style> /* X */ #big {color: #abc} main > h1 {color:#fff} "
        ".fog {color:red} main a {color:rgb(12, 34, 56)}"
        "section {width:90%; max-width:600px; margin:0 auto; background:#eef}"
        "@media screen and (max-width:500px){h1 {font-size:14px}}"
        "</style></head><body bgcolor='#fafafa'><main><section>"
        "<H1 id='big' class='fog'>Hello</H1><p>100&#37; &amp; &#x4E2D;文 "
        "<a href='/page?x=1&amp;y=2'>Next</a></p>"
        "<p style='color: #e91; font-weight:bold'>Bold</p><script>Bad()</script>"
        "<img src='a b.png' width='96' height='54' alt='Photo'>"
        "<video poster='cover.jpg' controls><source src='blob.bin'><source src='movie.mp4'></video>"
        "<audio src='clip.opus'></audio><div hidden>Hidden</div><p>Many short words that wrap and reflow.</p>"
        "<table><tr><th>First</th><td>Second</td></tr></table>"
        "<form action='/search'><input name='q'><button>Find</button></form>"
        "<p id=end>Last</p></section></main></body></html>";
    assert(wave_parse(&d,url,html,0) && d.scripted && !d.truncated);
    assert(!strcmp(d.title,"Wave & Test"));
    assert(d.nsheets==1 && !strcmp(d.sheets[0],"https://site.test/docs/media/small.css"));
    assert(d.nassets==3);
    assert(!strcmp(d.assets[0].src,"https://site.test/docs/media/a%20b.png"));
    assert(!strcmp(d.assets[1].src,"https://site.test/docs/media/movie.mp4"));
    assert(!strcmp(d.assets[1].poster,"https://site.test/docs/media/cover.jpg"));
    assert(wave_layout(&d,1024,100));
    assert(d.background==0xfafafa);
    assert(!word("Hidden") && !word("Bad()") && word("100%") && word("&"));
    assert(word("Hello") && word("Hello")->fg==0xaabbcc && word("Hello")->size==32);
    assert(word("Bold")->fg==0xee9911 && (word("Bold")->flags&W_BOLD));
    const WBox *next=word("Next");
    assert(next && next->href && !strcmp(next->href,"https://site.test/page?x=1&y=2"));
    assert(next->fg==0x0c2238);
    assert(wave_hit(&d,next->x+2,next->y+1)==next);
    assert(wave_anchor(&d,"end")>wave_anchor(&d,"big"));
    assert(wave_media_box(&d,0)->w==96 && wave_media_box(&d,0)->h==54);
    assert(wave_media_box(&d,1)->w==600);
    assert(word("First")->y==word("Second")->y && word("First")->x<word("Second")->x);
    size_t bytes=d.reserved;
    for(int i=0;i<100;i++) {
        assert(wave_layout(&d,280+i%5*20,100));
        assert(word("Hello")->size==14);
        assert(d.reserved==bytes);
        const WBox *b=wave_media_box(&d,1);
        assert(b && b->x>=0 && b->x+b->w<=d.width);
        assert(wave_hit(&d,b->x+3,b->y+3)==b);
    }
    assert(wave_parse(&d,url,"<p>literal</p>&",1));
    assert(wave_layout(&d,640,100) && word("<p>literal</p>&"));
    assert(wave_direct(&d,url,W_VIDEO) && wave_layout(&d,640,100) && d.nassets==1);
    assert(wave_parse(&d,url,"<video src='file:///data/a.mp4'></video><a href='wave:home'>Block</a>",0));
    assert(wave_layout(&d,300,100) && !d.assets[0].src && !word("Block")->href);
    wave_release(&d);
}
static void vectors(void)
{
    const char *test="<svg viewBox='0 0 96 48' width='96'>"
        "<g transform='translate(8,4)'><path fill='currentColor' d='M0 0h20v20H0Z'/></g>"
        "<path fill='#23c08a' d='M44 8a12 12 0 1 0 0 24a12 12 0 1 0 0 -24Z'/>"
        "<path fill='none' stroke='#3377cc' stroke-width='4' d='M4 40 Q20 32 36 40T68 40'/>"
        "<path fill='blue' fill-rule='evenodd' d='M68 4h24v24h-24Z M72 8h16v16h-16Z'/>"
        "<script>document.title='forbidden'</script><image href='file:///data/no'/></svg>";
    assert(wave_parse(&d,url,test,0) && wave_layout(&d,640,100));
    assert(d.nboxes==1 && d.boxes[0].type==BOX_VECTOR && !d.nscripts && !d.nassets);
    WBox *b=d.boxes;
    assert(b->w==96 && b->h==48);
    const WaveFrame *pic=wave_svg_paint(&d,b->node,b->w,b->h,0xff1000);
    assert(pic && pic->pixels[0]==0 && pic->pixels[12*96+12]==0xffff1000);
    assert(pic->pixels[20*96+44]==0xff23c08a);
    assert(pic->pixels[36*96+20]==0xff3377cc);
    assert(pic->pixels[12*96+69]==0xff0000ff && pic->pixels[12*96+86]==0);
    int work=d.vector_work;
    assert(wave_svg_paint(&d,b->node,b->w,b->h,0xff1000)==pic && d.vector_work==work);
    assert(wave_svg_paint(&d,b->node,b->w,b->h,0x112233)->pixels[12*96+12]==0xff112233);
    assert(wave_parse(&d,url,"<svg><g transform='scale(1e5)'><path d='M0 0A1 1 0 0 1 2 2 z "
        "M91 45c8e4 1 1 1 1 1Q1 4 5 8 z a0 1 1 0 1 1 4Z 1'/><path d='M1e650 2z'/>"
        "<polygon points='1 1 2 2 4 4'/></g></svg>",0));
    assert(wave_layout(&d,320,100) && wave_svg_paint(&d,d.boxes[0].node,20,20,0));
    wave_release(&d);
    puts("PASS: SVG geometry, even-odd fill, curves, groups and currentColor");
}
static void columns(void)
{
    const char *source="<style>"
        ".row{display:flex;justify-content:space-between;align-items:center;gap:12px}"
        ".tiles{display:grid;grid-template-columns:repeat(auto-fit,minmax(185px,1fr));gap:20px}"
        ".pair{display:grid;grid-template-columns:1fr 2fr;gap:9px}"
        ".pair div{background:#abc;padding:4px}"
        ".flex{display:flex;gap:12px}.flex div{flex:1}"
        ".flow{display:flex;flex-wrap:wrap;gap:10px}.flow div{width:290px}"
        "</style><div class=row><b>Alpha</b><span>Beta</span></div>"
        "<section class=tiles><div>A</div><div>B</div><div hidden>Q</div>"
        "<div>C</div><div>D</div></section>"
        "<div class=pair><div>One</div><div>Two</div></div>"
        "<div class=flex><div>West</div><div>East</div></div>"
        "<div class=flow><div>Left</div><div>Right</div></div>";
    assert(wave_parse(&d,url,source,0) && wave_layout(&d,660,100));
    assert(word("Beta")->x>570 && word("Alpha")->y==word("Beta")->y);
    assert(!word("Q") && word("A")->y==word("C")->y && word("A")->x<word("B")->x);
    assert(word("D")->y>word("A")->y && word("A")->x==word("D")->x);
    assert(word("Two")->x-word("One")->x==215);
    assert(word("East")->x-word("West")->x==320);
    assert(word("Left")->y==word("Right")->y);
    size_t bytes=d.reserved;
    assert(wave_layout(&d,320,100));
    assert(word("A")->y<word("B")->y && word("C")->y<word("D")->y);
    assert(word("Left")->y<word("Right")->y);
    for(int i=1;i<=800;i+=7) {
        assert(wave_layout(&d,i,90+i%25));
        assert(d.reserved==bytes);
    }
    wave_release(&d);
    puts("PASS: responsive grid and flex rows, alignment, gaps, hidden cells, narrow reflow");
}
static uint32_t state=0xff00cc11;
static unsigned next(void)
{
    state=state*1664525u+1013904223u;
    return state;
}
static void robustness(int n)
{
    static const char *const tokens[]={"<body>","<div style='font-size:calc(2px)'>","<form>",
        "</","<img src=x>","<!--","-->",">","=","#","\xf0\x80","&amp;","&#x110000;",
        "<article","</div>", "\xc0","\xff","<video>","<source src='a.mp4'>","<table>","<a href=#>",
        "<style>a {color:#ffa;font-size:99em;","}</style>","<script>","</script>","<!-->","<br>","<ol><li>",
        "hello","<tr><td>","<p id=a>","<h1>","<","<input>","<u>","<title>","</title>","&","</p>",
        "x","</video>","<head>","\n"," ","</body>","<img height=8192>"};
    for(int i=0;i<n;i++) {
        char buf[4096];
        int len=0,rounds=next()%200;
        while(rounds-- && len<4000) {
            const char *s=tokens[next()%(sizeof tokens/sizeof *tokens)];
            strcpy(buf+len,s);len+=(int)strlen(s);
        }
        buf[len]=0;
        assert(wave_parse(&d,url,buf,0));
        assert(wave_layout(&d,1+next()%2000,60+next()%141));
        assert(d.reserved<=WAVE_ARENA && d.nodes<=WAVE_NODES && d.nboxes<=WAVE_BOXES);
        for(int j=0;j<d.nboxes;j++) {
            WBox *b=&d.boxes[j];
            if(b->w<0 || b->h<0 || b->y<0) {
                fprintf(stderr,"case %d: box %d type %d, %dx%d at %d,%d\n",i,j,b->type,b->w,b->h,b->x,b->y);
                abort();
            }
            if(b->type==BOX_TEXT) assert(b->text && b->length<=strlen(b->text));
        }
    }
    char *big=malloc(WAVE_DOCUMENT+1);
    assert(big);
    for(int i=0;i<WAVE_DOCUMENT;i+=4) memcpy(big+i,"<p>a",4);
    big[WAVE_DOCUMENT]=0;
    assert(wave_parse(&d,url,big,0) && d.truncated && d.nodes<=WAVE_NODES);
    free(big);
    wave_release(&d);
}
static void multi_source(void)
{
    WDocument d={0};
    assert(wave_parse(&d,"https://example.org/dir/page.html",
        "<video loop><source src='01.mp4'><source src='02.webm'>"
        "<track src='/metadata.vtt' kind='metadata'><track kind='subtitles' src='sub.vtt' default>"
        "<track kind='captions' src='https://other.example/demo.srt' default>"
        "<track kind='captions' src='sub.srt' srclang='zh'>"
        "</video><script type='application/ld+json'>{}</script>"
        "<script src='go.js'></script><script>window.ok=true</script>",0));
    assert(d.nassets==1 && d.nscripts==2 && d.assets[0].alternatives==1);
    assert(!strcmp(d.assets[0].fallback[0],"https://example.org/dir/02.webm"));
    assert(d.assets[0].loop && d.assets[0].caption_on);
    assert(!strcmp(d.assets[0].track,"https://example.org/dir/sub.vtt"));
    assert(d.assets[0].ntracks==2 && d.assets[0].current_track==0);
    assert(!strcmp(d.assets[0].tracks[1],"https://example.org/dir/sub.srt"));
    assert(!strcmp(d.assets[0].labels[1],"zh"));
    assert(wave_same_origin(d.base,d.scripts[0].url));
    assert(!wave_same_origin(d.base,"http://example.org/dir"));
    assert(!wave_same_origin(d.base,"https://example.org:8000/script"));
    assert(!wave_same_origin(d.base,"https://example.org.external.net/script"));
    assert(!wave_same_origin("file:///data/index","file:///usr/share/hmh/wave/a.js"));
    assert(wave_same_origin("https://EXAMPLE.org","https://example.org/js?q=1"));
    assert(!strcmp(d.scripts[1].code,"window.ok=true"));
    wave_release(&d);
}
static void pictures(void)
{
    WDocument doc={0};
    assert(wave_parse(&doc,url,
        "<picture><source media='(min-width: 800px)' type='image/avif' srcset='m.avif 480w, l.avif 940w'>"
        "<source media='(max-width: 400px)' srcset='s.webp'>"
        "<img alt='alt' srcset='small.jpg 1x, big.jpg 2x' src='fallback.jpg'></picture>"
        "<img src='normal.jpg' srcset='bad 0w, file:///data/x.png 1x, broken 30zz'>",0));
    assert(doc.nassets==2);
    assert(strstr(wave_picture(doc.assets,1024,475),"m.avif"));
    assert(strstr(wave_picture(doc.assets,1024,500),"l.avif"));
    assert(strstr(wave_picture(doc.assets,1024,990),"l.avif"));
    assert(strstr(wave_picture(doc.assets,780,330),"small.jpg"));
    assert(strstr(wave_picture(doc.assets,390,330),"s.webp"));
    assert(strstr(wave_picture(doc.assets+1,800,200),"normal.jpg"));
    wave_release(&doc);
    puts("PASS: picture media conditions, 1x / width selection, invalid candidates and origin");
}
static void canvas_test(void)
{
    WDocument doc={0};
    assert(wave_parse(&doc,url,"<canvas width=71 height=51></canvas>",0));
    WNode *n=doc.root->first;
    assert(wave_canvas_apply(&doc,n,"F #fa7820 1 1 0 0 1 0 0 0 M4 4h60v40h-60Z"));
    const WaveFrame *f=wave_canvas_view(n);
    assert(f && f->w==71 && f->h==51 && !f->pixels[0]);
    assert(f->pixels[10*71+5]==0xfffa7820);
    assert(wave_canvas_apply(&doc,n,"S blue 1 1 0 0 1 0 0 3 M4 8L32 8"));
    assert(f->pixels[8*71+11]==0xff0000ff);
    assert(wave_canvas_apply(&doc,n,"C -4 1 20 30"));
    assert(!f->pixels[8*71+11] && f->pixels[8*71+24]==0xff0000ff);
    assert(wave_canvas_apply(&doc,n,"T white 1 1 0 0 1 0 0 16 34 32 1 1 Hi"));
    assert(!wave_canvas_apply(&doc,n,"T red 1 1 0 0 1 0 0 16 nan 24 2 0 hello"));
    assert(!wave_canvas_apply(&doc,n,"F blue 1 5000 0 0 1 0 0 0 M1 2"));
    assert(wave_canvas_apply(&doc,n,"D 4096 2048")==2);
    assert(f->w==512 && f->h==256);
    for(int i=0;i<f->w*f->h;i++) assert(!f->pixels[i]);
    for(int i=0;i<80;i++) wave_canvas_apply(&doc,n,"F green 1 1 0 0 1 0 0 0 M0 0h4096v2048h-4096Z");
    assert(doc.canvas_work>=4500000 && doc.canvas_bytes<=2*1024*1024);
    wave_release(&doc);
    puts("PASS: Canvas paths, text, paint, clear, rescale, invalid input and work budget");
}
static void selectors(void)
{
    WDocument page={0};
    assert(wave_parse(&page,url,
        "<style>:root{--Brand:#186989;--text:var(--Brand);--gap:7px;"
        "--cycle:var(--loop);--loop:var(--cycle)}"
        "section{--tone:var(--missing,var(--text));display:grid;--tracks:1fr 2fr;"
        "grid-template-columns:var(--tracks)}"
        "section > p:first-child{color:var(--tone);margin:0 var(--gap)}"
        "p[role='note']:nth-child(even){color:var(--cycle,#90a120);padding:var(--gap)}"
        "p[title^=left][title$=end]:last-child{color:var(--brand,#c00001)}"
        "p:only-child{color:blue}</style>"
        "<section><p>one</p> <p role='note'>two</p><p title='left-end'>three</p></section>",0));
    assert(wave_layout(&page,680,100));
    WStyle parent={.font=16};
    WStyle root=wave_style(&page,page.root,&parent);
    WNode *section=page.root->last;
    WStyle grid=wave_style(&page,section,&root);
    assert(grid.grid.count==2 && grid.grid.tracks[1]==-200);
    WNode *first=section->first,*middle=section->last->previous;
    WStyle a=wave_style(&page,first,&grid);
    WStyle b=wave_style(&page,middle,&grid);
    WStyle c=wave_style(&page,section->last,&grid);
    assert(a.fg==0x186989 && a.margin[1]==7 && a.margin[3]==7);
    assert(b.fg==0x90a120 && b.padding[1]==7);
    assert(c.fg==0xc00001);
    size_t reserved=page.reserved;
    for(int i=0;i<500;i++) {
        assert(wave_dom_setattr(&page,section,"style",i%2?"--gap:11px":"--gap:22px"));
        assert(wave_layout(&page,680,100));
        grid=wave_style(&page,section,&root);
        assert(wave_style(&page,first,&grid).margin[1]==(i%2?11:22));
    }
    assert(page.reserved==reserved);
    wave_release(&page);
    puts("PASS: custom properties, nested fallbacks, cycles, case, grid, attributes and child selectors");
}
static void gradients(void)
{
    WDocument page={0};
    const char *html="<body style='background:linear-gradient(to top right,#000,#fff)'>"
        "<div style='--sky:#abc;background:linear-gradient(0.25turn,red 10%,var(--sky),rgb(0, 1, 255) 80%,#fff)'>test</div>"
        "<div style='background:linear-gradient(blue,red);background:lime'>green</div></body>";
    assert(wave_parse(&page,url,html,0));
    for(int i=0;i<20;i++) assert(wave_layout(&page,300+i,100));
    assert(page.ngradients==2 && page.page_gradient==1);
    assert(page.gradients[0].angle==-1);
    WGradient g=page.gradients[1];
    assert(g.count==4 && g.angle==900 && g.color[1]==0xaabbcc && g.color[2]==0x1ff);
    assert(g.stop[0]==1000 && g.stop[1]==4500 && g.stop[2]==8000 && g.stop[3]==10000);
    int angles[]={0,1,270,900,1350,1800,2700,3599,-1,-2,-3,-4};
    enum { W=173,H=86 };
    unsigned a[W*H],b[W*H];
    for(unsigned j=0;j<sizeof angles/sizeof *angles;j++) {
        memset(a,0,sizeof a);memset(b,0,sizeof b);
        g.angle=angles[j];
        Canvas out={.px=a,.w=W,.h=H,.cx1=W,.cy1=H};
        wave_gradient_fill(&out,-12,-8,W+20,H+12,21,&g);
        out.px=b;
        for(int x=0;x<W;x+=7) {
            out.cx0=x;out.cx1=w_min(x+7,W);
            wave_gradient_fill(&out,-12,-8,W+20,H+12,21,&g);
        }
        assert(!memcmp(a,b,sizeof a));
        if(g.angle==900) assert(a[W*10]==0xff0000 && a[W*11-1]!=0xff0000);
    }
    wave_release(&page);
    puts("PASS: linear gradients, color stops, variables, corner angles, clipping and tiled re-paints");
}
static void style_churn(void)
{
    WDocument page={0};
    WStyle parent={.font=16};
    assert(wave_parse(&page,url,"<div hidden>test</div>",0));
    WNode *element=page.root->first;
    assert(wave_has(element,"hidden"));
    size_t base=0;
    for(int i=0;i<20000;i++) {
        assert(wave_dom_setattr(&page,element,"hidden","0"));
        assert(!wave_has(element,"hidden"));
        assert(wave_dom_setattr(&page,element,"style",i%2?
            "display:grid;grid-template-columns:1fr 2fr;padding:2px;color:red;background:linear-gradient(90deg,red,blue)":
            "display:grid;grid-template-columns:40px 2fr;padding:3px;color:blue"));
        WStyle style=wave_style(&page,element,&parent);
        assert(style.display==WD_GRID && style.grid.count && style.grid.tracks[0]==(i%2?-100:40));
        assert(style.fg==(i%2?0xff0000:0xff) && style.padding[2]==(i%2?2:3));
        assert(wave_dom_setattr(&page,element,"hidden","1"));
        assert(wave_style(&page,element,&parent).display==WD_NONE);
        if(i==3) base=page.reserved;
        if(i>3) assert(!page.truncated && page.reserved==base);
    }
    wave_release(&page);
    printf("PASS: 20,000 CSS updates and 40,000 visibility changes, stable %zu-byte arena\n",base);
}
int main(int argc,char **argv)
{
    multi_source();columns();vectors();gradients();style_churn();selectors();canvas_test();pictures();
    int n=argc>1?atoi(argv[1]):2000;
    urls();layout();robustness(n);
    printf("PASS: URL, origin, HTML, CSS, viewport, anchors, media hit testing, %d malformed documents\n",n);
    return 0;
}
