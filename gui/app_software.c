/* Apps combines the package library and the live X11 session. */
#define _GNU_SOURCE
#include "gui.h"
#include "text_metrics.h"
#include <stdlib.h>
#include <strings.h>

#define FIXED 8
#define MAX_HITS 48
#define MAX_ENTRIES 56
#define XW 1280
#define XH 768
#define XSIZE (XW*XH*sizeof(unsigned))
#define OFFICE "libreoffice-"
typedef struct {char name[72]; const char *title; char version[80];} Entry;
static Entry entries[MAX_ENTRIES+MAX_HITS]={
    {OFFICE "writer","LibreOffice Writer",""},{OFFICE "calc","LibreOffice Calc",""},
    {OFFICE "impress","LibreOffice Impress",""},{"xcalc","Calculator",""},{"xterm","Terminal",""},
    {OFFICE "draw","LibreOffice Draw",""},{"abiword","AbiWord",""},{"mousepad","Mousepad",""}
};
typedef struct {
    int tab,reveal,cancel_pending;
    long long bytes,expected;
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
    return ((*s>='a' && *s<='z') || (*s>='0' && *s<='9')) && strlen(s)<=71 &&
         strspn(s,"abcdefghijklmnopqrstuvwxyz0123456789-+_.")==strlen(s);
}
static int find_entry(const char *name)
{
    for(int i=0;i<st.n;i++)if(!strcmp(entries[i].name,name))return i;
    return -1;
}
static void show_results(void);
static void update_space(void);
static void message(const char *what)
{
    if(!strcmp(what,"done") || !strcmp(what,"removed") || !strcmp(what,"space"))update_space();
    snprintf(st.phase,sizeof st.phase,"%s",what);
    app_software.dirty=1;
}
#include "linux_apps.inc"

#include "app_catalog.inc"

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
/* Small purpose-drawn glyphs stay legible on 640 x 480 displays. */
static void app_icon(Canvas *c,int i,int x,int y,int size)
{
    static const unsigned inks[FIXED+1]={0x237ce1,0x0a9c77,0xe56735,0x8765d9,0x36537d,0xb54887,0x117ea5,0xe29b29,0x5c63c0};
    unsigned ink=inks[i<FIXED?i:FIXED];
    rect_round(c,x,y,size,size,size/4,ink);
    /* glass_sheen uses framebuffer coordinates, unlike rect_round. */
    glass_sheen(c,x+2+c->ox,y+size/6+c->oy,size-4,size*2/3,40);
    int cx=x+size/2,cy=y+size/2;
    int r=size/4;
    if(i<=2 || i==5 || i==6 || i==7){
        rect_round(c,cx-r,cy-r-2,2*r,2*r+4,3,C_WHITE);
        if(i==1){
            for(int k=-1;k<=1;k++)hline(c,cx-r+3,cy+k*r/2,2*r-6,ink);
            vline(c,cx,cy-r+2,2*r-4,ink);
        }else if(i==2 || i==5){
            for(int k=0;k<3;k++)rect(c,cx-r+3+k*(2*r-4)/3,cy+2-k*r/3,max(2,r/3),r-3+k*r/3,ink);
        }else{
            for(int k=-1;k<=1;k++)rect(c,cx-r+3,cy+k*r/2-1,2*r-6-(k==1?r/2:0),2,ink);
        }
    }else if(i==3){
        rect_round(c,cx-r,cy-r-2,2*r,r-2,2,C_WHITE);
        for(int j=0;j<2;j++)for(int k=0;k<3;k++)
            rect_round(c,cx-r+k*(2*r+1)/3,cy+j*(r+3)/2,max(3,r/2),max(3,r/2),1,C_WHITE);
    }else{
        const char *txt=i==4?">_":"+";
        int n=size/2;
        label(c,cx-ui_measure(txt,n,W_BOLD)/2,cy,size,txt,C_WHITE,n,1);
    }
}
static const char *entry_title(int i)
{
    if(i==3)return tr2("Calculator","计算器");
    if(i==4)return tr2("Terminal","终端");
    return entries[i].title?entries[i].title:entries[i].name;
}
static void draw_entry(Canvas *c,Layout v,int p)
{
    int i=rows[p];
    Entry *a=&entries[i];
    Box b=card(v,p);
    int cy=b.y+b.h/2;
    int installed=a->version[0]!=0;
    int focused=st.selected==i&&!st.edit;
    int hover=inside(b,st.mx,st.my);
    unsigned bg=light()?(hover?0xe2edff:0xf2f6ff):(hover?0x263e62:0x192d4b);
    int rad=v.small?12:17;
    rect_round(c,b.x,b.y,b.w,b.h,rad,focused?green():light()?0xd6e3f6:0x304a68);
    rect_round(c,b.x+1,b.y+1,b.w-2,b.h-2,rad-1,bg);
    int sz=v.small?32:b.h<72?42:50,base=b.x+(v.small?10:15);
    if(b.w>=390){
        app_icon(c,i,base,cy-sz/2,sz);
        base+=sz+(v.small?10:14);
    }
    Box btn=action(v,p,0),del=action(v,p,1);
    int room=(installed?del.x:btn.x)-base-8;
    int extra=b.h>=84;
    label(c,base,cy-(extra?21:v.small?10:12),room,entry_title(i),theme.text,v.small?14:room<190?16:18,1);
    char info[210];
    if(installed)snprintf(info,sizeof info,"%s   %s",tr2("Installed","已安装"),a->version);
    else snprintf(info,sizeof info,"%s",st.tab==2?hints[p].version:a->name);
    label(c,base,cy+(extra?2:10),room,info,installed?green():dim(),v.small?12:14,0);
    if(extra){
        static const char *en[FIXED]={"Write and edit documents","Spreadsheets and charts","Create presentations",
            "Scientific calculator","Linux command line","Diagrams and illustrations","Lightweight word processor","Plain text editor"};
        static const char *zh[FIXED]={"撰写和编辑文档","处理电子表格和图表","制作演示文稿","科学计算器","Linux 命令行","绘制图形和插图","轻量文字处理","纯文本编辑器"};
        const char *hint=st.tab==2?hints[p].description:i<FIXED?tr2(en[i],zh[i]):"";
        label(c,base,cy+23,room,hint,dim(),13,0);
    }
    if(installed)pill(c,del,st.confirm==i?tr2("Confirm","确认卸载"):tr2("Remove","卸载"),st.confirm==i?2:0);
    pill(c,btn,installed?tr2("Open","打开"):tr2("Install","安装"),!st.busy && st.persistent);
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
    PH("network","Network error. Check the connection and retry.","网络错误，请检查网络后重试。");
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
    if(st.confirm==-3)return tr2("Clear cached packages? Apps, downloads and documents will stay.","清理安装缓存？已安装的应用、下载和文档将保留。");
    if(st.cancel_pending && strcmp(st.phase,"install"))return tr2("Cancelling download...","正在取消下载...");
    if(st.confirm==-2)return tr2("End all Linux apps? Unsaved work will be lost. Confirm above.","结束所有 Linux 应用？未保存的内容将丢失，请在上方确认。");
    PH("cancelled","Download cancelled. Retry to reuse cached packages.","已取消下载。重试时将复用已缓存的软件包。");
    PH("cleaning","Clearing installer cache...","正在清理安装缓存...");
    PH("cleaned","Installer cache cleared","已清理安装缓存");
    PH("restart","End the Linux session before removing apps.","请先结束 Linux 会话，再卸载应用。");
    PH("stopping","Ending Linux session...","正在结束 Linux 会话...");
    PH("stopped","Linux session ended. You can now remove apps.","Linux 会话已结束，现在可以卸载应用。");
    PH("restartrequired","Restart HMH OS to finish closing Linux programs.","请重启 HMH OS 以完全关闭 Linux 程序。");
    PH("launcherr","Program exited with an error. See /run/apps.log","程序异常退出，请查看 /run/apps.log");
    PH("query","Enter at least two letters to search.","请至少输入两个字符搜索。");
    PH("search","Searching Alpine packages...","正在搜索 Alpine 软件包...");
    PH("results",hits?"Choose a package to install.":"No matches. Try a shorter search.",hits?"请从结果中选择要安装的软件包。":"没有匹配项，请尝试更短的关键词。");
    PH("index","Invalid package index. Check your connection and retry.","软件索引校验失败，请检查网络并重试。");
    PH("keys","Cannot find Alpine signing keys.","缺少 Alpine 签名公钥。");
    PH("storage","Could not read or write to the data disk.","数据盘读写失败。");
    PH("installfailed","Installation failed. See /run/apps.log","安装失败，请查看 /run/apps.log");
    PH("removefailed","Could not remove package. See /run/apps.log","卸载失败，请查看 /run/apps.log");
    PH("notfound","This package is no longer installed.","应用已不在安装列表中。");
    PH("missing","Package unavailable in Alpine 3.22. Try Search.","Alpine 3.22 中没有这个包，请尝试搜索。");
    PH("dependency","Could not resolve package dependencies.","无法解析软件包依赖。");
    PH("memory","Insufficient memory for the Linux desktop.","内存不足，无法启动 Linux 桌面。");
    PH("noexec","Installed. Use Terminal to run this package.","安装完成，请在终端中运行此软件。");
    PH("installfirst","Install the matching LibreOffice app first.","请先安装对应的 LibreOffice 应用。");
    PH("file","Review the package name before installing.","请核对软件包名称，然后点击安装。");
    if(*st.phase)return tr2("Package error. See /run/apps.log","软件包操作失败，请查看 /run/apps.log");
#undef PH
    if(installed_count>0)return tr2("Open an installed app or search for another package.","打开已安装的应用，或搜索更多软件。");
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
        pill(c,(Box){102,5,109,32},tr2("Next window","切换窗口"),0);
        pill(c,(Box){218,5,94,32},tr2("Maximize","最大化"),0);
        if(w>540)label(c,332,21,w-340,tr2("Linux desktop      /      F11 full screen","Linux 桌面      /      F11 全屏"),0xe7f0ff,14,1);
    }
    if(!ready || !framebuf || black){
        const char *msg=tr2("Ctrl+F9   Next window      /      Ctrl+F12   Apps","Ctrl+F9   切换窗口      /      Ctrl+F12   返回应用");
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
    int mid=v.topbtn.y+v.topbtn.h/2;
    int end=(v.stop.w?v.stop.x:v.topbtn.x)-v.x-8;
    label(c,v.x,mid,end,tr2("Apps","应用"),theme.text,v.small?22:30,1);
    int left=v.small?72:98;
    if(end>left+88){
        char storage[126];
        const char *mode=st.persistent?tr2("Saved on disk","已启用持久化"):tr2("Live session","临时模式");
        if(disk_total>0 && end>left+238){
            snprintf(storage,sizeof storage,"%s      %.2f GiB %s",mode,disk_free/1073741824.,tr2("free","可用"));
            mode=storage;
        }
        label(c,v.x+left,mid,end-left,mode,st.persistent?green():dim(),v.small?13:15,1);
    }
    if(v.stop.w)pill(c,v.stop,st.confirm==-2?tr2("Confirm","确认结束"):tr2("End session","结束会话"),st.confirm==-2?2:0);
    pill(c,v.topbtn,ready?tr2("Resume","继续"):tr2("Downloads","下载"),ready?1:0);
    Box b=v.entry;
    rect_round(c,b.x,b.y,b.w,b.h,13,st.edit?green():theme.border);
    rect_round(c,b.x+1,b.y+1,b.w-2,b.h-2,12,light()?C_WHITE:0x0e1b30);
    const char *name=st.file[0]?strrchr(st.file,'/')+1:st.name;
    int font=v.small?14:16;
    if(!st.file[0])while(*name && ui_measure(name,font,0)>b.w-34)name++;
    const char *placeholder=v.small?tr2("Search Alpine packages","搜索 Alpine 软件包"):
                tr2("Search by package name or keyword","输入软件包名或英文关键词搜索");
    if(st.edit && !*st.file)
        rect(c,b.x+12+ui_measure(name,font,0),b.y+(b.h-font)/2,2,font+1,green());
    label(c,b.x+16,b.y+b.h/2,b.w-22,*name?name:placeholder,*name?theme.text:dim(),font,0);
    pill(c,v.go,st.file[0]?tr2("Install","安装"):tr2("Search","搜索"),!st.busy && st.persistent);
    char installed[54];
    snprintf(installed,sizeof installed,"%s  %d",tr2("Installed","已安装"),installed_count);
    const char *tabs[]={tr2("Discover","发现"),installed,tr2("Results","搜索结果")};
    for(int k=0;k<3;k++)pill(c,v.tab[k],tabs[k],st.tab==k);
    if(v.width>720) {
        const char *tip=tr2("Ctrl+Enter installs an exact package name","Ctrl+Enter 直接安装指定包名");
        int tx=v.x+v.width-ui_measure(tip,14,0);
        label(c,tx,v.tab[0].y+v.tab[0].h/2,v.x+v.width-tx,tip,dim(),14,0);
    }
    char info[290];
    int retry=package_retry_available() && !st.edit && st.confirm>=-1;
    int cancel=can_cancel();
    if(st.busy && st.expected>0 && st.bytes>=0 && st.bytes<=st.expected){
        snprintf(info,sizeof info,"%s    %.1f / %.1f MiB    (%d/%d)     %s",description(),
                 st.bytes/1048576.,st.expected/1048576.,st.progress,st.total,st.detail);
        rect_round(c,v.x,v.y-9,v.width,4,2,theme.border);
        if(st.bytes)rect_round(c,v.x,v.y-9,(int)((double)v.width*st.bytes/st.expected),4,2,green());
    }else if(st.busy && st.total>0){
        snprintf(info,sizeof info,"%s  %d / %d     %s",description(),st.progress,st.total,st.detail);
        rect_round(c,v.x,v.y-9,v.width,4,2,theme.border);
        if(st.progress>0)rect_round(c,v.x,v.y-9,(int)((long long)v.width*min(st.progress,st.total)/st.total),4,2,green());
    }else if(retry)snprintf(info,sizeof info,"%s   %s",description(),st.detail);
    else if(!strcmp(st.phase,"cleaned") && st.confirm>=-1)
        snprintf(info,sizeof info,"%s    %s MiB",description(),st.detail);
    else if(st.tab==2 && hits && !strcmp(st.phase,"results") && st.confirm>=-1)
        snprintf(info,sizeof info,tr2("Showing %d of %d matches","显示 %d 条，共 %d 条结果"),hits,max(hits,st.total));
    else snprintf(info,sizeof info,"%s",description());
    if(cancel)pill(c,v.retry,tr2("Cancel","取消"),0);
    if(retry)pill(c,v.retry,tr2("Retry","重试"),1);
    label(c,v.x+3,v.retry.y+v.retry.h/2-(st.busy?3:0),v.width-(retry||cancel?89:6),info,
          retry || st.confirm<=-2?(light()?0xa13021:0xffb9b0):st.busy?green():theme.text,v.small?13:15,0);
    for(int p=st.top*v.cols;p<min(row_count,(st.top+v.count)*v.cols);p++)draw_entry(c,v,p);
    int n=(row_count+v.cols-1)/v.cols;
    if(n>v.count)ui_scrollbar(c,v.x+v.width+2,v.y,v.count*v.step-v.gap,n,v.count,st.top);
    if(!row_count){
        const char *empty=st.tab==1?tr2("No installed apps. Choose Discover to begin.","暂无已安装的应用，请到「发现」选择软件。"):
                                     tr2("Search for a package above.","在上方搜索软件包。");
        int y=v.y+min(65,(v.h-v.y-22)/2);
        label(c,v.x+max(1,(v.width-ui_measure(empty,15,0))/2),y,v.width,empty,dim(),15,0);
    }
    if(st.persistent)pill(c,v.clean,st.confirm==-3?tr2("Confirm","确认清理"):tr2("Clear cache","清理缓存"),st.confirm==-3?2:0);
    label(c,v.x+2,v.clean.y+v.clean.h/2,v.width-130,v.width<570?"Alpine 3.22    /    x86-64":
        tr2("Alpine 3.22    /    x86-64    /    Documents in /data/Documents","Alpine 3.22    /    x86-64    /    文档保存在 /data/Documents"),dim(),v.small?12:14,0);
}
static int init(App *a)
{
    (void)a;
    load_library();update_space();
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
    st.selected=i;st.tab=0;st.reveal=1;
    start_session(entries[i].name,path);
    return 0;
}
static void choose_tab(int tab)
{
    st.tab=tab;
    st.confirm=st.selected=-1;
    st.edit=st.top=0;
    st.file[0]=0;
    if(!st.busy && !strcmp(st.phase,"results"))message("");
}
static void run_selected(int remove)
{
    int i=st.selected;
    if(st.busy || i<0 || position(i)<0)return;
    Entry *a=entries+i;
    st.file[0]=0;
    if(remove && a->version[0]){
        if(session_active()){st.confirm=-1;message("restart");return;}
        if(st.confirm!=i){st.confirm=i;return;}
        change_package("remove",a->name);
    }else if(!remove){
        if(a->version[0])start_session(a->name,NULL);
        else change_package("install",a->name);
    }
    st.confirm=-1;
}
static void submit(int exact)
{
    if(st.busy)return;
    st.confirm=-1;
    st.edit=0;
    if(*st.file)change_package("file",st.file);
    else if(exact){
        if(valid_name(st.name))change_package("install",st.name);
        else message("name");
    }else if(strlen(st.name)<2){st.edit=1;message("query");}
    else change_package("search",st.name);
}
static void library_event(const Event *e)
{
    Layout v=layout();
    if(e->type==EV_WHEEL){st.top+=e->delta;st.confirm=-1;return;}
    if(e->type==EV_MOUSE_DOWN){
        int x=e->x,y=e->y;
        if(st.persistent && !st.busy && inside(v.clean,x,y)){
            if(st.confirm!=-3){st.confirm=-3;st.edit=0;return;}
            st.confirm=-1;change_package("clean","archives");return;
        }
        if(st.confirm==-3)st.confirm=-1;
        if(can_cancel() && inside(v.retry,x,y)){cancel_package();return;}
        if(v.stop.w && inside(v.stop,x,y)){
            if(st.busy)return;
            if(st.confirm!=-2){st.confirm=-2;st.edit=0;return;}
            st.confirm=-1;end_session();return;
        }
        if(st.confirm==-2)st.confirm=-1;
        if(inside(v.topbtn,x,y)){
            st.confirm=-1;
            if(ready)st.view=1;
            else wm_open("downloads");
            return;
        }
        for(int i=0;i<3;i++)if(inside(v.tab[i],x,y)){choose_tab(i);return;}
        if(package_retry_available() && !st.edit && inside(v.retry,x,y)){retry_package();return;}
        if(inside(v.go,x,y)){submit(0);return;}
        st.edit=inside(v.entry,x,y) && !st.busy;
        if(st.edit){st.file[0]=0;st.confirm=-1;return;}
        for(int p=st.top*v.cols;p<min(row_count,(st.top+v.count)*v.cols);p++){
            if(!inside(card(v,p),x,y))continue;
            st.selected=rows[p];
            if(inside(action(v,p,1),x,y) && entries[st.selected].version[0]){run_selected(1);return;}
            if(inside(action(v,p,0),x,y))run_selected(0);
            break;
        }
        st.confirm=-1;return;
    }
    if(e->type!=EV_KEY)return;
    int k=e->key;
    if(k!=K_DELETE || st.confirm==-2)st.confirm=-1;
    if(k==K_ESC && can_cancel()){cancel_package();return;}
    if(k==K_F5 && package_retry_available()){retry_package();return;}
    if(k==K_F2 || ((e->mods&MOD_CTRL) && (k=='l'||k=='L'))){
        if(!st.busy){st.edit=1;st.name[0]=st.file[0]=0;}
        return;
    }
    if((e->mods&MOD_CTRL) && k>='1' && k<='3'){choose_tab(k-'1');return;}
    if(k==K_ESC){st.edit=0;st.file[0]=st.name[0]=0;return;}
    if(k==K_TAB){if(!st.busy)st.edit=!st.edit;return;}
    if(k==K_DOWN || k==K_UP || (!st.edit && (k==K_LEFT || k==K_RIGHT ||
       k==K_HOME || k==K_END || k==K_PGUP || k==K_PGDN))){
        int p=position(st.selected);
        if(p<0)return;
        if(!st.edit){
            if(k==K_HOME)p=0;
            if(k==K_END)p=row_count-1;
            if(k==K_DOWN)p+=v.cols;
            if(k==K_UP)p-=v.cols;
            if(k==K_PGDN)p+=v.count*v.cols;
            if(k==K_PGUP)p-=v.count*v.cols;
            if(k==K_LEFT)p--;
            if(k==K_RIGHT)p++;
        }
        st.selected=rows[min(row_count-1,max(0,p))];
        st.edit=0;st.reveal=1;return;
    }
    if(st.edit){
        int n=(int)strlen(st.name);
        if(k==K_ENTER){submit(e->mods&MOD_CTRL);return;}
        if(k==K_BACKSPACE || k==K_DELETE){
            if(*st.file)st.file[0]=0;
            else if(n)st.name[n-1]=0;
        }
        if(k>=32 && k<127 && n+1<(int)sizeof st.name){
            st.file[0]=0;st.name[n]=(char)k;st.name[n+1]=0;
        }
        return;
    }
    if(k==K_ENTER || k==' ')run_selected(0);
    if(k==K_DELETE)run_selected(1);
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
        if(e->type==EV_MOUSE_DOWN && !wm_fullscreen() && e->y<42){
            int next=inside((Box){102,5,109,32},e->x,e->y);
            if(next || inside((Box){218,5,94,32},e->x,e->y)){
                Event cmd={.type=EV_KEY,.mods=MOD_CTRL,.key=next?K_F9:K_F10};
                send_input(&cmd);
            }
            return;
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
    if(e->type==EV_MOUSE_MOVE){st.mx=e->x;st.my=e->y;return;}
    a->dirty=1;
    library_event(e);
}
App app_software={"apps","Apps",RGB(123,97,241),init,draw,event,NULL,NULL,NULL,0};
