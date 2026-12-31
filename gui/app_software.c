/* Apps combines the package library and the live X11 session. */
#define _GNU_SOURCE
#include "gui.h"
#include "text_metrics.h"
#include <stdlib.h>
#include <strings.h>

#define FIXED 5
#define MAX_ENTRIES 56
#define XW 1280
#define XH 768
#define XSIZE (XW*XH*sizeof(unsigned))
#define OFFICE "libreoffice-"
typedef struct {char name[72]; const char *title; char version[80];} Entry;
static Entry entries[MAX_ENTRIES]={
    {OFFICE "writer","LibreOffice Writer",""},{OFFICE "calc","LibreOffice Calc",""},
    {OFFICE "impress","LibreOffice Impress",""},{"xcalc","Calculator",""},{"xterm","Terminal",""}
};
typedef struct {
    int persistent,n,selected,top,edit,view,busy,confirm,mx,my,progress,total;
    char file[320],phase[40],detail[128],name[72];
} State;
static State st={.n=FIXED,.confirm=-1};
static unsigned *framebuf;
#ifndef HMH_HOST
static int pixel_offset;
#endif
static int ready,black;
extern App app_software;
static const char *tr2(const char *en,const char *zh){return lang()==LANG_ZH?zh:en;}
static int min(int a,int b){return a<b?a:b;}
static int max(int a,int b){return a>b?a:b;}
static int valid_name(const char *s)
{
    return *s && *s!='-' && *s!='.' && strlen(s)<=71 &&
         strspn(s,"abcdefghijklmnopqrstuvwxyz0123456789-+_.")==strlen(s);
}
static int find_entry(const char *name)
{
    for(int i=0;i<st.n;i++)if(!strcmp(entries[i].name,name))return i;
    return -1;
}
static void message(const char *what)
{
    snprintf(st.phase,sizeof st.phase,"%s",what);
    app_software.dirty=1;
}
#include "linux_apps.inc"

typedef struct {int x,y,w,h;} Box;
typedef struct {int w,h,x,y,width,step,count,small;Box topbtn,entry,go;} Layout;
static Layout layout(void)
{
    Layout v={.w=wm_client_width(),.h=wm_client_height()};
    v.small=v.h<470 || v.w<640;
    v.width=min(v.w-(v.small?22:60),1030);
    v.x=(v.w-v.width)/2;
    v.step=v.small?56:v.h<620?70:86;
    v.y=v.small?122:172;
    v.count=max(1,(v.h-v.y-(v.small?26:42))/v.step);
    st.top=min(max(0,st.top),max(0,st.n-v.count));
    int bw=v.small?88:114;
    v.topbtn=(Box){v.x+v.width-bw,v.small?8:19,bw,34};
    v.entry=(Box){v.x,v.small?49:72,v.width-bw-10,v.small?36:44};
    v.go=(Box){v.x+v.width-bw,v.entry.y,bw,v.entry.h};
    return v;
}
static Box action(Layout v,int i,int remove)
{
    int w=v.small?78:100,h=v.small?30:38;
    int x=v.x+v.width-w-12;
    if(remove)x-=w+7;
    return (Box){x,v.y+(i-st.top)*v.step+(v.step-8-h)/2,w,h};
}
static int inside(Box b,int x,int y){return x>=b.x && y>=b.y && x<b.x+b.w && y<b.y+b.h;}
static int light(void){return theme.panel>0x888888;}
static unsigned dim(void){return light()?0x4a5875:0xc2d4ee;}
static unsigned green(void){return light()?0x017155:0x6afadd;}
static void label(Canvas *c,int x,int y,int w,const char *s,unsigned color,int size,int bold)
{
    ui_label(c,x,y-size/2,w,s,color,size,bold?W_BOLD:0);
}
static void pill(Canvas *c,Box b,const char *s,int primary)
{
    int hover=inside(b,st.mx,st.my);
    unsigned bg=light()?(hover?0xbddcfa:0xd6e5fa):(hover?0x47628b:0x32496c);
    if(primary==1)bg=hover?0x99f7e7:0x62e3c8;
    if(primary==2)bg=0xffaea4;
    rect_round(c,b.x,b.y,b.w,b.h,b.h/2,bg);
    int size=b.w<90?13:15,w=ui_measure(s,size,W_BOLD);
    label(c,b.x+max(3,(b.w-w)/2),b.y+b.h/2,b.w-4,s,primary?0x0a273a:theme.text,size,1);
}
static void draw_entry(Canvas *c,Layout v,int i)
{
    Entry *a=&entries[i];
    int h=v.step-8,x=v.x,y=v.y+v.step*(i-st.top),cy=y+h/2;
    int installed=a->version[0]!=0;
    unsigned bg=light()?0xf1f6ff:0x192b4b;
    rect_round(c,x,y,v.width,h,14,st.selected==i&&!st.edit?green():bg);
    rect_round(c,x+1,y+1,v.width-2,h-2,13,bg);
    int sz=v.small?32:44,base=x+11;
    unsigned colors[]={0x287fc8,0x008363,0xca4d28,0x8b5cd6,0x36537d};
    if(v.width>=450){
        rect_round(c,base,cy-sz/2,sz,sz,sz/4,colors[i%FIXED]);
        const char *letter=i==0?"W":i==1?"C":i==2?"I":i==3?"=":i==4?">_":"+";
        int n=v.small?17:21;
        label(c,base+(sz-ui_measure(letter,n,W_BOLD))/2,cy,sz,letter,C_WHITE,n,1);
        base+=sz+14;
    }
    Box btn=action(v,i,0),del=action(v,i,1);
    int room=(installed?del.x:btn.x)-base-9;
    label(c,base,cy-(v.small?10:11),room,a->title?a->title:a->name,theme.text,v.small?14:18,1);
    char info[170];
    if(installed)snprintf(info,sizeof info,"%s   %s",tr2("Installed","已安装"),a->version);
    else snprintf(info,sizeof info,"Alpine Linux    /    %s",a->name);
    label(c,base,cy+11,room,info,installed?green():dim(),v.small?12:14,0);
    if(installed)pill(c,del,st.confirm==i?tr2("Confirm","确认卸载"):tr2("Remove","卸载"),st.confirm==i?2:0);
    pill(c,btn,installed?tr2("Open","打开"):tr2("Install","安装"),installed || !st.busy);
}
static const char *description(void)
{
    if(!st.persistent)return tr2("Live session. Attach an HMH data disk to install apps.","临时模式。请使用专用数据盘或 Windows 启动器安装软件。");
#define PH(id,en,zh) if(!strcmp(st.phase,id))return tr2(en,zh)
    PH("volume","Data disk unavailable","数据盘不可用");
    PH("check","Checking package...","正在检查软件包...");
    PH("resolve","Resolving Alpine packages and dependencies...","正在解析软件包和依赖...");
    PH("download","Downloading","正在下载");
    PH("verify","Verifying signatures","正在验证签名");
    PH("install","Installing on the data disk...","正在安装到数据盘...");
    PH("remove","Removing package...","正在卸载软件...");
    PH("removed","Removed. Your documents are still available.","已卸载，文档已保留。");
    PH("done","Installed. Choose Open to start.","安装完成，点击打开即可使用。");
    PH("network","Network error. Choose Install to retry.","网络错误，点击安装重试。");
    PH("space","Not enough free space on the data disk.","数据盘空间不足。");
    PH("signature","Package signature rejected. Use a signed Alpine APK.","软件包签名无效，请使用 Alpine 官方软件包。");
    PH("version","Use the current Alpine 3.22 x86_64 package.","版本不匹配，请使用当前 Alpine 3.22 的 x86_64 包。");
    PH("badfile","Not a supported Alpine Linux package.","不是受支持的 Alpine Linux 软件包。");
    PH("name","Enter an Alpine package name.","请输入 Alpine 软件包名称。");
    PH("session","Could not start the Linux display. Check /run/apps.log.","图形环境启动失败，请查看 /run/apps.log。");
    PH("limit","The library holds up to 48 packages.","应用列表最多支持 48 个软件包。");
    PH("starting","Starting Linux desktop...","正在启动 Linux 图形环境...");
    PH("running","Your session is running. Choose Resume to return.","软件仍在运行，点击继续返回。");
    PH("busy","Wait for the current operation to finish.","请等待当前任务完成。");
    PH("restart","Restart before removing apps in a running session.","为保护正在运行的程序，请重启后再卸载。");
    PH("memory","Insufficient memory for the Linux desktop.","内存不足，无法启动 Linux 桌面。");
    PH("noexec","Installed. Use Terminal to run this package.","安装完成，请在终端中运行此软件。");
    PH("installfirst","Install the matching LibreOffice app first.","请先安装对应的 LibreOffice 应用。");
    PH("file","Review the package name before installing.","请核对软件包名称，然后点击安装。");
    if(*st.phase)return tr2("Package error. See /run/apps.log","软件包操作失败，请查看 /run/apps.log");
#undef PH
    return tr2("Choose Install to get an app. Writer needs about 1.5 GiB.","点击安装获取软件，首次安装 Writer 约需 1.5 GiB。");
}
static Box screen_rect(void)
{
    int w=wm_client_width(),h=wm_client_height();
    int top=wm_fullscreen()?0:42;
    int rw=min(w,(h-top)*XW/XH),rh=rw*XH/XW;
    return (Box){(w-rw)/2,top+(h-top-rh)/2,rw,rh};
}
static void draw_session(Canvas *c)
{
    int w=wm_client_width(),h=wm_client_height();
    rect(c,0,0,w,h,0x0b1422);
    if(!wm_fullscreen()){
        pill(c,(Box){9,5,86,32},tr2("Apps","应用"),0);
        label(c,110,21,w-122,tr2("Linux desktop      /      F11 full screen","Linux 桌面      /      F11 全屏"),0xe7f0ff,14,1);
    }
    if(!ready || !framebuf || black){
        const char *msg=tr2("Linux desktop    /    Ctrl+F12 to return to Apps","Linux 桌面    /    Ctrl+F12 返回应用列表");
        int size=w<600?13:18;
        label(c,max(6,(w-ui_measure(msg,size,W_BOLD))/2),h/2,w-12,msg,0xbfdff8,size,1);
        return;
    }
    Box b=screen_rect();
    for(int y=0;y<b.h;y++){
        int dy=y+b.y+c->oy;
        if(dy<c->cy0 || dy>=c->cy1)continue;
        const unsigned *src=framebuf+XW*(y*XH/b.h);
        unsigned *dst=c->px+(size_t)dy*c->w;
        int dx=b.x+c->ox;
        for(int x=max(0,c->cx0-dx);x<min(b.w,c->cx1-dx);x++)dst[dx+x]=src[x*XW/b.w]&0xffffff;
    }
}
static void draw(App *a,Canvas *c)
{
    (void)a;
    if(st.view){draw_session(c);return;}
    Layout v=layout();
    wm_glass(c,0,0,v.w,v.h,0,light()?0xe8f4ff:0x061630,light()?186:169,GLASS_BASE);
    int mid=v.topbtn.y+17;
    label(c,v.x,mid,v.width-v.topbtn.w-8,tr2("Linux apps","Linux 应用"),theme.text,v.small?21:28,1);
    if(v.width>530)label(c,v.x+183,mid,v.width-310,st.persistent?tr2("Saved on disk","已启用持久化"):tr2("Live session","临时模式"),st.persistent?green():dim(),15,1);
    pill(c,v.topbtn,ready?tr2("Resume","继续"):tr2("Downloads","下载"),0);
    Box b=v.entry;
    rect_round(c,b.x,b.y,b.w,b.h,13,st.edit?green():theme.border);
    rect_round(c,b.x+1,b.y+1,b.w-2,b.h-2,12,light()?C_WHITE:0x0e1b30);
    const char *name=st.file[0]?strrchr(st.file,'/')+1:st.name;
    label(c,b.x+14,b.y+b.h/2,b.w-24,*name?name:tr2("Alpine package name","输入 Alpine 软件包名"),*name?theme.text:dim(),v.small?14:16,0);
    pill(c,v.go,st.file[0]?tr2("Install","安装"):tr2("Add","添加"),1);
    char info[260];
    if(st.busy && st.total>0){
        snprintf(info,sizeof info,"%s  %d / %d     %s",description(),st.progress,st.total,st.detail);
        rect_round(c,v.x,v.y-9,v.width,4,2,theme.border);
        if(st.progress>0)rect_round(c,v.x,v.y-9,v.width*st.progress/st.total,4,2,green());
    }else snprintf(info,sizeof info,"%s",description());
    label(c,v.x+3,(v.y+b.y+b.h)/2-2,v.width-6,info,st.busy?green():theme.text,v.small?13:15,0);
    for(int i=st.top;i<min(st.n,st.top+v.count);i++)draw_entry(c,v,i);
    if(st.n>v.count)ui_scrollbar(c,v.x+v.width+2,v.y,v.count*v.step-8,st.n,v.count,st.top);
    label(c,v.x+2,v.h-(v.small?14:22),v.width,tr2("Alpine 3.22    /    x86-64    /    Documents in /data/Documents","Alpine 3.22    /    x86-64    /    文档保存在 /data/Documents"),dim(),v.small?12:14,0);
}

static int init(App *a)
{
    (void)a;
    load_library();
    const char *arg=wm_launch_arg();
    st.confirm=-1;
    st.file[0]=0;
    st.edit=0;
    if(!arg || !*arg)return 0;
    st.view=0;
    int direct=!strncmp(arg,"install:",8);
    if(direct)arg+=8;
    const char *ext=strrchr(arg,'.');
    if(strlen(arg)>=sizeof st.file || !ext || (strncmp(arg,"/data/Downloads/",16) && strncmp(arg,"/data/Documents/",16)))return 0;
    if(!strcasecmp(ext,".apk")){
        if(st.busy){message("busy");return 0;}
        snprintf(st.file,sizeof st.file,"%s",arg);
        st.edit=1;
        message("file");
        if(direct)change_package("file",st.file);
        return 0;
    }
    char path[256];
    if(snprintf(path,sizeof path,"/home/hmh%s",arg+5)>=(int)sizeof path)return 0;
    int i=(!strcasecmp(ext,".ods")||!strcasecmp(ext,".xlsx")||!strcasecmp(ext,".xls"))?1:
          (!strcasecmp(ext,".odp")||!strcasecmp(ext,".pptx")||!strcasecmp(ext,".ppt"))?2:0;
    st.selected=i;
    start_session(entries[i].name,path);
    return 0;
}
static void run_selected(int remove)
{
    int i=st.selected;
    Entry *a=entries+i;
    if(st.busy){message("busy");return;}
    st.file[0]=0;
    if(remove && a->version[0]){
        if(st.confirm!=i){st.confirm=i;return;}
        change_package("remove",a->name);
    }else if(!remove){
        if(a->version[0])start_session(a->name,NULL);
        else change_package("install",a->name);
    }
    st.confirm=-1;
}
static void add(void)
{
    if(*st.file)change_package("file",st.file);
    else if(valid_name(st.name))change_package("install",st.name);
    else message("name");
}
static void event(App *a,const Event *e)
{
    if(st.view){
        Box b=screen_rect();
        if((e->type==EV_MOUSE_DOWN && !wm_fullscreen() &&
            inside((Box){9,5,86,32},e->x,e->y)) ||
           (e->type==EV_KEY && e->key==K_F12 && (e->mods&MOD_CTRL))){
            st.view=0;a->dirty=1;return;
        }
        if(e->type==EV_KEY){send_input(e);return;}
        if(e->type==EV_RESIZE || b.w<=0 || b.h<=0)return;
        if(e->type!=EV_MOUSE_UP && !inside(b,e->x,e->y))return;
        Event m=*e;
        m.x=max(0,min(XW-1,(m.x-b.x)*XW/b.w));
        m.y=max(0,min(XH-1,(m.y-b.y)*XH/b.h));
        send_input(&m);
        return;
    }
    Layout v=layout();
    if(e->type==EV_MOUSE_MOVE){st.mx=e->x;st.my=e->y;return;}
    a->dirty=1;
    if(e->type==EV_WHEEL){st.top+=e->delta;return;}
    if(e->type==EV_MOUSE_DOWN){
        int x=e->x,y=e->y;
        if(inside(v.topbtn,x,y)){
            if(ready)st.view=1;
            else wm_open("downloads");
            return;
        }
        if(inside(v.go,x,y)){add();return;}
        st.edit=inside(v.entry,x,y);
        if(st.edit){st.file[0]=0;st.confirm=-1;return;}
        if(x>=v.x && x<v.x+v.width && y>=v.y && y<v.y+v.count*v.step){
            int i=st.top+(y-v.y)/v.step;
            if(i>=st.n)return;
            st.selected=i;
            if(inside(action(v,i,1),x,y) && entries[i].version[0]){run_selected(1);return;}
            if(inside(action(v,i,0),x,y))run_selected(0);
        }
        st.confirm=-1;return;
    }
    if(e->type!=EV_KEY)return;
    int k=e->key;
    if(k!=K_DELETE)st.confirm=-1;
    if(k==K_F2 || ((e->mods&MOD_CTRL) && (k=='l'||k=='L'))){
        st.edit=1;st.name[0]=st.file[0]=0;return;
    }
    if(k==K_ESC){st.edit=0;st.file[0]=st.name[0]=0;return;}
    if(k==K_TAB){st.edit=!st.edit;return;}
    if(k==K_DOWN || k==K_UP){
        if(!st.edit)st.selected=min(st.n-1,max(0,st.selected+(k==K_DOWN?1:-1)));
        st.edit=0;
        st.top=min(st.selected,max(st.top,st.selected-v.count+1));return;
    }
    if(st.edit){
        int n=(int)strlen(st.name);
        if(k==K_ENTER){add();return;}
        if(k==K_BACKSPACE || k==K_DELETE){if(*st.file)st.file[0]=0;else if(n)st.name[n-1]=0;}
        if(key_is_printable(k) && n+1<(int)sizeof st.name){
            st.file[0]=0;st.name[n]=(char)k;st.name[n+1]=0;
        }
        return;
    }
    if(k==K_ENTER || k==' ')run_selected(0);
    if(k==K_DELETE)run_selected(1);
}
App app_software={"apps","Apps",RGB(123,97,241),init,draw,event,NULL,NULL,NULL,0};
