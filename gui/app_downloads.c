/* A session-wide queue. The window can be closed without abandoning a
 * transfer. Only the small nonblocking progress channel runs on the UI thread. */
#define _GNU_SOURCE
#include "gui.h"
#include "text_metrics.h"
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#ifndef HMH_HOST
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

#define DEST "/data/Downloads"
#define CAPACITY 16
#define ADDRESS 2048
#define SAMPLE "https://github.com/fengraoyaoshi/HMH-OS/releases/download/v0.3.4/SHA256SUMS"

enum Stage { QUEUED, START, RUNNING, AGAIN, STOPPING, PAUSED, FAILED, DONE };
typedef struct {
    unsigned id;
    enum Stage stage;
    char url[ADDRESS],name[112],error[32];
    long long bytes,total,rate;
    int attempt,discard;
} Transfer;
typedef struct {
    Transfer rows[CAPACITY];
    int count,top,selected,confirm;
    unsigned serial, checked;
    int mx,my,edit,cursor,first,all,notice,wired,full;
    long long available,capacity;
    char url[ADDRESS];
} Manager;
static Manager dm={.edit=1,.selected=-1,.confirm=-1,.mx=-1,.my=-1};
extern App app_downloads;
static unsigned generation;
unsigned downloads_generation(void){return generation;}
static void remove_item(int i);
static int min_i(int a,int b){return a<b?a:b;}
static int max_i(int a,int b){return a>b?a:b;}
static int clamp(int n,int lo,int hi){return max_i(lo,min_i(hi,n));}
static const char *L(const char *en,const char *zh){return lang()==LANG_ZH?zh:en;}
static void fill(const char *url)
{
    if(strlen(url)>=sizeof dm.url){dm.notice=1;return;}
    strcpy(dm.url,url);
    dm.cursor=(int)strlen(url);
    dm.first=dm.all=dm.notice=dm.full=0;
    dm.edit=1;
    dm.confirm=-1;
}

static void add(void)
{
    if(dm.full){dm.notice=1;return;}
    if(!dm.url[0]){dm.notice=2;dm.edit=1;return;}
    for(int i=0;i<dm.count;i++){
        Transfer *t=dm.rows+i;
        if(!strcmp(t->url,dm.url) && t->stage!=DONE){
            if(t->stage==FAILED || t->stage==PAUSED)t->stage=QUEUED;
            dm.selected=i;dm.top=i;
            fill("");
            return;
        }
    }
    if(dm.count>=CAPACITY){dm.notice=3;return;}
    Transfer *t=dm.rows+dm.count;
    *t=(Transfer){.stage=QUEUED,.id=++dm.serial,.total=-1};
    strcpy(t->url,dm.url);
    /* Exclude signed parameters and fragments from the list. */
    size_t end=strcspn(t->url,"?#"),start=0;
    for(size_t i=0;i+1<end;i++) if(t->url[i]=='/') start=i+1;
    snprintf(t->name,sizeof t->name,"%.*s",min_i(106,(int)(end-start)),t->url+start);
    dm.top=dm.selected=dm.count++;
    fill("");
}

#ifndef HMH_HOST
static int channel=-1;
static pid_t worker;
static unsigned current;
static int used;
static char record[256];

static void check_disk(void)
{
    struct statvfs st;
    dm.wired=access("/run/wired",R_OK)==0;
    dm.capacity=dm.available=0;
    if(!statvfs(DEST,&st) && (st.f_flag&ST_NOEXEC)){
        dm.capacity=(long long)st.f_blocks*st.f_frsize;
        dm.available=(long long)st.f_bavail*st.f_frsize;
    }
}

static void start(Transfer *t)
{
    int input[2],output[2];
    char id[24],limit[24],path[128];
    struct stat st;
    snprintf(id,sizeof id,"%u",t->id);
    snprintf(path,sizeof path,DEST "/.partial/%u.part",t->id);
    check_disk();
    if(dm.capacity<=0)goto failed;
    long long cap=dm.available+(!stat(path,&st)?st.st_size:0);
    if(cap>(512LL<<20))cap=512LL<<20;
    snprintf(limit,sizeof limit,"%lld",cap);
    if(pipe2(input,O_CLOEXEC)<0)goto failed;
    if(pipe2(output,O_CLOEXEC)<0){close(input[0]);close(input[1]);goto failed;}
    /* One URL is smaller than PIPE_BUF. Write it before forking so neither
       process blocks on the other. Never interpolate a URL into a command. */
    ssize_t n=(ssize_t)strlen(t->url);
    int ok=write(input[1],t->url,n)==n && fcntl(output[0],F_SETFL,O_NONBLOCK)==0;
    close(input[1]);
    pid_t pid=ok?fork():-1;
    if(!pid){
        if(dup2(input[0],0)<0 || dup2(output[1],1)<0 ||
           setgroups(0,NULL) || setgid(65534) || setuid(65534))_exit(126);
        char *args[]={"/bin/hmh-fetch",id,limit,NULL};
        char *env[]={"GOMAXPROCS=1","GOMEMLIMIT=12MiB","GODEBUG=netdns=go",NULL};
        execve(args[0],args,env);
        _exit(127);
    }
    close(input[0]);close(output[1]);
    if(pid<0){close(output[0]);goto failed;}
    worker=pid;current=t->id;channel=output[0];used=0;
    t->stage=START;t->error[0]=0;t->rate=0;
    return;
failed:
    t->stage=FAILED;
    strcpy(t->error,"storage");
}
#endif

static void status_line(Transfer *t,const char *s)
{
    /* A completion already committed to disk wins a simultaneous pause. */
    if(s[0]=='D' && sscanf(s,"D %lld %111[A-Za-z0-9_+.-]",&t->bytes,t->name)==2){
        t->total=t->bytes;t->stage=DONE;generation++;
        return;
    }
    if(t->stage==STOPPING)return;
    if(s[0]=='P' && sscanf(s,"P %lld %lld %lld",&t->bytes,&t->total,&t->rate)==3)t->stage=RUNNING;
    if(s[0]=='N')sscanf(s,"N %111[A-Za-z0-9_+.-]",t->name);
    if(s[0]=='W' && sscanf(s,"W %d %31s",&t->attempt,t->error)==2)t->stage=AGAIN;
    if(s[0]=='E' && sscanf(s,"E %31s",t->error)==1)t->stage=FAILED;
}
#ifndef HMH_HOST
static void drain(Transfer *t)
{
    char buf[512];
    ssize_t n;
    while((n=read(channel,buf,sizeof buf))>0){
        for(int i=0;i<n;i++){
            if(buf[i]=='\n'){
                record[used]=0;used=0;
                status_line(t,record);
                app_downloads.dirty=1;
            }else if(used<(int)sizeof record-1)record[used++]=buf[i];
        }
    }
}
#endif

void downloads_pump(unsigned now)
{
    (void)now;
#ifndef HMH_HOST
    if(worker){
        Transfer *t=NULL;
        for(int i=0;i<dm.count;i++)if(dm.rows[i].id==current)t=dm.rows+i;
        if(!t)return;
        drain(t);
        int status;
        pid_t p=waitpid(worker,&status,WNOHANG);
        if(!p || (p<0 && errno!=ECHILD))return;
        drain(t);
        close(channel);channel=-1;worker=0;
        if(t->stage==STOPPING)t->stage=PAUSED;
        else if(t->stage!=DONE && t->stage!=FAILED){
            t->stage=FAILED;strcpy(t->error,"worker");
        }
        if(t->discard && t->stage!=DONE)remove_item((int)(t-dm.rows));
        check_disk();
        app_downloads.dirty=1;
    }
    for(int i=0;i<dm.count;i++)if(dm.rows[i].stage==QUEUED){
        start(dm.rows+i);app_downloads.dirty=1;break;
    }
#endif
}

static void remove_item(int i)
{
    Transfer *t=&dm.rows[i];
#ifndef HMH_HOST
    if(worker && t->id==current)return;
    char path[180];
    if(t->stage==DONE){
        snprintf(path,sizeof path,DEST "/%s",t->name);
        if(unlink(path) && errno!=ENOENT){dm.notice=4;return;}
        generation++;
    }
    snprintf(path,sizeof path,DEST "/.partial/%u.part",t->id);unlink(path);
    snprintf(path,sizeof path,DEST "/.partial/%u.meta",t->id);unlink(path);
    check_disk();
#else
    (void)t;
#endif
    dm.count--;
    memmove(dm.rows+i,dm.rows+i+1,(dm.count-i)*sizeof *t);
    dm.selected=min_i(i,dm.count-1);dm.confirm=-1;
}
static int installable(const Transfer *t)
{
    const char *dot=strrchr(t->name,'.');
    return dot && !strcmp(dot,".apk");
}
static void control(int i)
{
    Transfer *t=dm.rows+i;
    dm.confirm=-1;
    switch(t->stage){
    case START:case RUNNING:case AGAIN:
#ifndef HMH_HOST
        if(worker && current==t->id){kill(worker,SIGTERM);t->stage=STOPPING;}
#endif
        break;
    case QUEUED:t->stage=PAUSED;break;
    case FAILED:case PAUSED:t->stage=QUEUED;break;
    case DONE:
        if(installable(t)){
            char path[176];
            snprintf(path,sizeof path,"install:" DEST "/%s",t->name);
            wm_open_arg("apps",path);
        }else wm_open_arg("files",DEST);
        break;
    default:break;
    }
}

/* Optional one-way channel. Only the named virtio port is eligible. Hosts
 * send one printable HTTP(S) URL per line. No OS clipboard polling and no
 * download until the user confirms inside the window. */
static int link_fd=-1;
static char incoming[ADDRESS];
static void open_inbox(void)
{
#ifndef HMH_HOST
    if(link_fd>=0)return;
    DIR *dir=opendir("/sys/class/virtio-ports");
    if(!dir)return;
    struct dirent *de;
    while((de=readdir(dir))){
        if(strncmp(de->d_name,"vport",5) || strlen(de->d_name)>32)continue;
        char file[92],name[64];
        snprintf(file,sizeof file,"/sys/class/virtio-ports/%.32s/name",de->d_name);
        FILE *s=fopen(file,"r");
        if(!s)continue;
        int ok=fgets(name,sizeof name,s) && !strcmp(name,"org.hmh.links\n");
        fclose(s);
        if(!ok)continue;
        snprintf(file,sizeof file,"/dev/%.32s",de->d_name);
        link_fd=open(file,O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        break;
    }
    closedir(dir);
#endif
}
static void read_inbox(App *a)
{
#ifndef HMH_HOST
    static char buf[ADDRESS];
    static size_t len;
    if(link_fd<0)return;
    unsigned char chunk[4096];
    ssize_t n=read(link_fd,chunk,sizeof chunk);
    for(ssize_t i=0;i<n;i++){
        unsigned ch=chunk[i];
        if(ch=='\n'){
            if(len<sizeof buf){
                buf[len]=0;
                if(!strncmp(buf,"https://",8) || !strncmp(buf,"http://",7)){
                    strcpy(incoming,buf);
                    if(!dm.url[0])fill(incoming);
                    else dm.notice=5;
                    a->dirty=1;
                }
            }
            len=0;
        }else if(ch<33 || ch>126 || len>=sizeof buf-1)len=sizeof buf;
        else buf[len++]=(char)ch;
    }
#else
    (void)a;
#endif
}

static void stats(App *a,unsigned now)
{
    read_inbox(a);
    if(now-dm.checked<1000)return;
    dm.checked=now;
#ifndef HMH_HOST
    int w=dm.wired;
    long long old=dm.available;
    check_disk();
    if(old!=dm.available || w!=dm.wired)a->dirty=1;
#endif
}
static int init(App *a)
{
    a->state=&dm;a->dirty=1;
    open_inbox();
    dm.confirm=-1;
    const char *url=wm_launch_arg();
    if(url && *url)fill(url);
#ifndef HMH_HOST
    check_disk();
#endif
    return 0;
}

/* Pointer hits and drawing share the same layout, including the compact
 * view at the 480p render preset. */
typedef struct { int x,y,w,h; } Box;
typedef struct {
    int w,h,x,span,y,step,rows,compact,fs;
    Box folder,entry,get,sample;
} Layout;

static Layout layout(void)
{
    Layout v={.w=wm_client_width(),.h=wm_client_height()};
    int small=v.h<430 || v.w<650;
    int margin=small?12:clamp(v.w/20,24,64);
    v.compact=small;v.fs=small?14:16;
    v.span=min_i(v.w-2*margin,1024);v.x=(v.w-v.span)/2;
    int bw=small?94:126,hh=small?40:50;
    int ey=small?55:clamp(v.h/9,78,106);
    v.folder=(Box){v.x+v.span-bw,small?10:(ey-38)/2,bw,small?34:38};
    v.entry=(Box){v.x,ey,v.span-bw-10,hh};
    v.get=(Box){v.x+v.span-bw,ey,bw,hh};
    v.y=ey+hh+(small?33:54);v.step=small?70:94;
    v.rows=max_i(1,(v.h-v.y-(small?28:46))/v.step);
    dm.top=clamp(dm.top,0,max_i(0,dm.count-v.rows));
    v.sample=(Box){v.w/2-96,v.y+(v.h-38-v.y)/2+(small?16:44),192,small?32:40};
    return v;
}
static Box action(Layout *v,int i,int secondary)
{
    int w=v->compact?72:94,h=v->compact?31:38,r=v->x+v->span-(v->compact?9:18);
    int y=v->y+(i-dm.top)*v->step+(v->step-9-h)/2;
    if(secondary)return (Box){r-w,y,w,h};
    return (Box){r-w*2-7,y,w,h};
}
static int contains(Box b,int x,int y){return x>=b.x && y>=b.y && x<b.x+b.w && y<b.y+b.h;}
static int light(void){return theme.panel>0x888888;}
static unsigned accent(void){return light()?0x006c69:0x67f4d6;}
static unsigned muted(void){return light()?0x42566b:0xb8cbe0;}
static unsigned danger(void){return light()?0x9e233a:0xffacaa;}

static void label(Canvas *c,int x,int cy,int w,const char *s,unsigned ink,int size,int bold,int center)
{
    int flags=bold?W_BOLD:0;
    if(w<=0)return;
    int tw=ui_measure(s,size,flags);
    char shorttext[256];
    if(tw>w){
        const char *p=s,*end=s;
        int n=ui_measure("...",size,flags);
        while(*p && p-s<248){
            n+=ui_advance(ui_codepoint(&p),size,flags);
            if(n>w)break;
            end=p;
        }
        memcpy(shorttext,s,end-s);strcpy(shorttext+(end-s),"...");
        s=shorttext;tw=ui_measure(s,size,flags);
    }
    int m=center?max_i(0,(w-tw)/2):0;
    ui_label(c,x+m,cy-size/2,w-m,s,ink,size,flags);
}
static void pill(Canvas *c,Box b,const char *s,int primary)
{
    int over=contains(b,dm.mx,dm.my);
    unsigned bg=light()?(over?0xc1d9ed:0xdde9f6):(over?0x425879:0x293d59);
    unsigned fg=theme.text;
    if(primary==1){bg=over?0x83f8da:0x54e6c3;fg=0x073938;}
    if(primary==2){bg=0xffb7ae;fg=0x561423;}
    rect_round(c,b.x,b.y,b.w,b.h,b.h/2,bg);
    label(c,b.x+3,b.y+b.h/2,b.w-6,s,fg,b.w<90?13:15,1,1);
}
static void badge(Canvas *c,int x,int y,int r,int done)
{
    rect_round(c,x-r,y-r,2*r,2*r,r*2/3,done?0x0d896e:0x116591);
    rect_round(c,x-r+1,y-r+1,2*r-2,2*r-3,r*2/3,done?0x169c7d:0x197db2);
    for(int j=-1;j<=1;j++){
        if(done){
            line(c,x-r/2,y+j,x-r/7,y+r/3+j,C_WHITE);
            line(c,x-r/7,y+r/3+j,x+r/2,y-r/3+j,C_WHITE);
        }else{
            vline(c,x+j,y-r*3/5,r*4/5,C_WHITE);
            line(c,x-r/3,y-r/8+j,x,y+r/5+j,C_WHITE);
            line(c,x+r/3,y-r/8+j,x,y+r/5+j,C_WHITE);
            hline(c,x-r/2,y+r/2+j,r,C_WHITE);
        }
    }
}
static void units(char *buf,size_t cap,long long n)
{
    if(n>=1048576)snprintf(buf,cap,"%.1f MiB",n/1048576.);
    else if(n>=1024)snprintf(buf,cap,"%.1f KiB",n/1024.);
    else snprintf(buf,cap,"%lld B",n);
}
static const char *reason(const char *s)
{
    if(!strcmp(s,"url"))return L("Check the HTTP or HTTPS link","请检查下载链接");
    if(!strcmp(s,"dns"))return L("Cannot resolve host","无法解析主机名");
    if(!strcmp(s,"certificate"))return L("Check certificate and system time","请检查证书和系统时间");
    if(!strcmp(s,"downgrade"))return L("Blocked redirect to HTTP","已阻止跳转到明文链接");
    if(!strcmp(s,"space"))return L("Not enough free space","下载空间不足");
    if(!strcmp(s,"range"))return L("Server rejected resume","服务器不支持续传");
    if(!strcmp(s,"storage"))return L("Cannot save this file","无法保存文件");
    if(!strcmp(s,"worker"))return L("Downloader stopped","下载进程已停止");
    if(!strcmp(s,"interrupted"))return L("Connection interrupted","下载连接中断");
    if(!strcmp(s,"checksum"))return L("SHA-256 mismatch","文件校验失败");
    if(isdigit((unsigned char)*s)){
        static char code[64];snprintf(code,sizeof code,"HTTP %.3s",s);
        return code;
    }
    return L("Check your connection","请检查网络连接");
}
static void describe(Transfer *t,char out[200])
{
    char got[40],size[40],rate[40];
    units(got,sizeof got,t->bytes);units(size,sizeof size,t->total);units(rate,sizeof rate,t->rate);
    switch(t->stage){
    case START:strcpy(out,L("Connecting...","正在连接..."));break;
    case QUEUED:strcpy(out,L("Queued","等待下载"));break;
    case RUNNING:
        if(t->total>0)snprintf(out,200,"%lld%%    %s / %s    %s/s",100*t->bytes/t->total,got,size,rate);
        else snprintf(out,200,"%s    %s/s",got,rate);
        break;
    case STOPPING:strcpy(out,L("Pausing...","正在暂停..."));break;
    case PAUSED:snprintf(out,200,"%s    %s",L("Paused","已暂停"),got);break;
    case AGAIN:snprintf(out,200,"%s %d/2    %s",L("Retry","自动重试"),t->attempt,reason(t->error));break;
    case FAILED:snprintf(out,200,"%s",reason(t->error));break;
    case DONE:snprintf(out,200,"%s    %s%s",L("Saved","已保存"),got,
        (strchr(t->url,'#') && !strncmp(strchr(t->url,'#'),"#sha256=",8))?L("    SHA-256 verified","    校验通过"):"");break;
    }
}
static void draw_row(Canvas *c,Layout *v,int i)
{
    Transfer *t=dm.rows+i;
    int x=v->x,y=v->y+(i-dm.top)*v->step,w=v->span,h=v->step-9,small=v->compact;
    int focus=dm.selected==i && !dm.edit,hot=contains((Box){x,y,w,h},dm.mx,dm.my);
    unsigned bg=light()?(hot?0xffffff:0xeff6fd):(hot?0x253553:0x1d2c46);
    rect_round(c,x,y,w,h,16,focus?accent():bg);
    rect_round(c,x+1,y+1,w-2,h-2,15,bg);
    Box primary=action(v,i,0),secondary=action(v,i,1);
    int left=x+12;
    if(w>=480){
        badge(c,x+(small?32:44),y+h/2,small?18:24,t->stage==DONE);
        left=x+(small?60:84);
    }
    int width=primary.x-left-(small?10:24);
    label(c,left,y+(small?17:22),width,t->name,theme.text,small?14:18,1,0);
    char str[200];describe(t,str);
    label(c,left,y+(small?36:47),width,str,t->stage==FAILED?danger():t->stage==DONE?accent():muted(),small?12:14,0,0);
    int by=y+h-(small?12:19);
    rect_round(c,left,by,width,5,2,light()?0xc9d8e9:0x40536f);
    int done=t->stage==DONE?width:t->total>0?(int)(width*t->bytes/t->total):0;
    if(done>0)rect_round(c,left,by,done,5,2,accent());
    if(t->stage==RUNNING && t->total<0){
        int chunk=max_i(4,width/4);
        rect_round(c,left+(int)((t->bytes/1024)%max_i(1,width-chunk)),by,chunk,5,2,accent());
    }
    const char *p=t->stage==DONE?(installable(t)?L("Install","安装"):L("Folder","文件夹")):t->stage==PAUSED?L("Resume","继续"):
                  t->stage==FAILED?L("Retry","重试"):t->stage==STOPPING?"...":L("Pause","暂停");
    pill(c,primary,p,t->stage==FAILED || t->stage==PAUSED);
    int can_remove=t->stage==DONE || t->stage==FAILED || t->stage==PAUSED || t->stage==QUEUED;
    pill(c,secondary,dm.confirm==i?L("Confirm","确认删除"):t->stage==DONE?L("Delete","删除"):
         can_remove?L("Remove","移除"):L("Cancel","取消"),dm.confirm==i?2:0);
}
static int editor_x(Layout *v)
{
    int w=v->entry.w-34,px=0;
    dm.first=min_i(dm.first,dm.cursor);
    for(int i=dm.first;i<dm.cursor;i++)px+=ui_advance(dm.url[i],v->fs,0);
    while(px>w && dm.first<dm.cursor)px-=ui_advance(dm.url[dm.first++],v->fs,0);
    while(dm.first>0 && px+ui_advance(dm.url[dm.first-1],v->fs,0)<=w)
        px+=ui_advance(dm.url[--dm.first],v->fs,0);
    return px;
}
static void draw(App *a,Canvas *c)
{
    (void)a;
    Layout v=layout();
    int small=v.compact,x=v.x,w=v.span,mid=v.folder.y+v.folder.h/2;
    int r=small?16:22;
    wm_glass(c,0,0,v.w,v.h,0,light()?0xe8f4ff:0x061630,light()?186:169,GLASS_BASE);
    badge(c,x+r,mid,r,0);
    label(c,x+2*r+12,mid,w-v.folder.w-2*r-22,L("Downloads","下载管理"),theme.text,small?21:28,1,0);
    if(w>=480){
        int at=v.folder.x-(small?108:145);
        rect_round(c,at,mid-4,9,9,4,dm.wired?0x29cf98:0xf0ac51);
        label(c,at+16,mid,v.folder.x-at-18,dm.wired?L("Wired","有线已连接"):L("No wired IP","未获取地址"),muted(),small?13:15,0,0);
    }
    pill(c,v.folder,L("Open folder","打开文件夹"),0);
    Box e=v.entry;
    rect_round(c,x,e.y,e.w,e.h,14,dm.edit?accent():theme.border);
    rect_round(c,x+1,e.y+1,e.w-2,e.h-2,13,light()?0xffffff:0x101c30);
    int px=editor_x(&v);
    if(dm.all)rect_round(c,x+11,e.y+6,e.w-22,e.h-12,5,light()?0xc9dfff:0x285785);
    if(dm.url[0])ui_label(c,x+16,e.y+(e.h-v.fs)/2,e.w-31,dm.url+dm.first,theme.text,v.fs,0);
    else label(c,x+19,e.y+e.h/2,e.w-32,L("Enter a file link  /  https://","输入文件下载链接  /  https://"),muted(),v.fs,0,0);
    if(dm.edit && !dm.all)rect(c,x+15+px,e.y+e.h/2-v.fs/2-2,2,v.fs+5,accent());
    pill(c,v.get,L("Download","下载"),1);
    const char *tips[]={NULL,L("Link too long","链接过长"),L("Enter a link first","请先输入链接"),
        L("Queue full. Remove an item first.","列表已满，请先移除任务"),L("Could not delete file","无法删除文件"),
        L("New host link. Press Ctrl+V to replace.","收到主机链接，按 Ctrl+V 替换"),
        L("Send a link from the VM launcher first.","请先从虚拟机启动器发送链接")};
    char info[160];
    if(!dm.notice){
        if(link_fd>=0 && !dm.url[0] && !dm.count)snprintf(info,sizeof info,"%s",L("Send a link from Windows or enter one here.","可从 Windows 发送链接或在这里直接输入。"));
        else if(!strncasecmp(dm.url,"http://",7))snprintf(info,sizeof info,"%s",L("HTTP is unencrypted","HTTP 链接未加密"));
        else if(!dm.count)snprintf(info,sizeof info,"%s",L("HTTPS by default     /     Enter to start","默认使用 HTTPS     /     按回车开始"));
        else snprintf(info,sizeof info,L("Transfers   %d      /      %s","下载任务   %d      /      %s"),dm.count,DEST);
    }
    label(c,x+2,(v.y+e.y+e.h)/2,w,dm.notice?tips[dm.notice]:info,dm.notice?danger():muted(),small?13:15,0,0);
    for(int i=dm.top;i<min_i(dm.count,dm.top+v.rows);i++)draw_row(c,&v,i);
    if(dm.count>v.rows)ui_scrollbar(c,x+w+4,v.y,v.rows*v.step-9,dm.count,v.rows,dm.top);
    if(!dm.count){
        int cy=v.sample.y-(small?16:44);
        int high=v.h-v.y>265;
        if(high)badge(c,v.w/2,cy-64,34,0);
        label(c,x,cy-(small?9:18),w,L("No downloads yet","暂无下载"),theme.text,small?18:24,1,1);
        if(!small)label(c,x,cy+13,w,L("Transfers continue when you close this window.","关闭窗口后下载仍会在后台继续。"),muted(),16,0,1);
        pill(c,v.sample,L("Get release checksums","下载版本校验文件"),0);
    }
    if(dm.capacity>0){
        char amount[40];units(amount,sizeof amount,dm.available);
        snprintf(info,sizeof info,L("%s free","可用 %s"),amount);
        label(c,x,v.h-(small?17:26),128,info,muted(),small?12:14,0,0);
    }
    const char *note=w<500?L("Cleared on reboot","重启后清空"):L("Live session   /   Files disappear on restart","临时存储   /   重启后文件会消失");
#ifndef HMH_HOST
    if(!access("/run/hmh-volume",R_OK))note=L("Saved on disk","已启用持久化");
#endif
    int sz=small?12:14,space=ui_measure(note,sz,0);
    label(c,x+w-space,v.h-(small?17:26),space,note,muted(),sz,0,0);
}

static void secondary(int i)
{
    Transfer *t=&dm.rows[i];
    if(t->stage==DONE && dm.confirm!=i){dm.confirm=i;return;}
    if(t->stage==PAUSED || t->stage==QUEUED || t->stage==FAILED || t->stage==DONE)
        remove_item(i);
    else if(t->stage!=STOPPING){
        t->discard=1;
        control(i);
    }
}
static int hovered(Layout *v,int x,int y)
{
    if(contains(v->folder,x,y))return 1;
    if(contains(v->get,x,y))return 2;
    if(!dm.count && contains(v->sample,x,y))return 3;
    if(y<v->y)return 0;
    int i=dm.top+(y-v->y)/v->step;
    if(i>=dm.count || i>=dm.top+v->rows)return 0;
    if(contains(action(v,i,0),x,y))return 10+3*i;
    if(contains(action(v,i,1),x,y))return 11+3*i;
    return contains((Box){v->x,v->y+(i-dm.top)*v->step,v->span,v->step-9},x,y)?12+3*i:0;
}
static void event(App *a,const Event *e)
{
    Layout v=layout();
    int k=e->key;
    if(e->type==EV_MOUSE_MOVE){
        if(hovered(&v,e->x,e->y)!=hovered(&v,dm.mx,dm.my))a->dirty=1;
        dm.mx=e->x;dm.my=e->y;
        return;
    }
    a->dirty=1;
    if(e->type==EV_WHEEL){
        dm.top=clamp(dm.top+e->delta,0,max_i(0,dm.count-v.rows));
        dm.confirm=-1;return;
    }
    if(e->type==EV_MOUSE_DOWN && e->button==1){
        int x=e->x,y=e->y;
        dm.notice=0;
        if(dm.confirm>=0 && !contains(action(&v,dm.confirm,1),x,y))dm.confirm=-1;
        if(contains(v.folder,x,y)){wm_open_arg("files",DEST);return;}
        if(contains(v.get,x,y)){add();return;}
        if(!dm.count && contains(v.sample,x,y)){fill(SAMPLE);add();return;}
        if(contains(v.entry,x,y)){
            dm.edit=1;dm.all=0;dm.cursor=dm.first;
            int pos=v.entry.x+16;
            while(dm.url[dm.cursor]){
                int width=ui_advance(dm.url[dm.cursor],v.fs,0);
                if(x<pos+width/2)break;
                pos+=width;dm.cursor++;
            }
            return;
        }
        for(int i=dm.top;i<min_i(dm.count,dm.top+v.rows);i++){
            if(!contains((Box){v.x,v.y+(i-dm.top)*v.step,v.span,v.step-9},x,y))continue;
            dm.edit=0;dm.all=0;dm.selected=i;
            if(contains(action(&v,i,0),x,y))control(i);
            else if(contains(action(&v,i,1),x,y))secondary(i);
            else fill(dm.rows[i].url);
            return;
        }
    }
    if(e->type!=EV_KEY)return;
    dm.notice=0;
    if(k!=K_DELETE)dm.confirm=-1;
    if(k==K_ESC){fill("");return;}
    if(e->mods&MOD_CTRL){
        if(k=='l'||k=='L'||k=='a'||k=='A'){dm.edit=dm.all=1;dm.cursor=(int)strlen(dm.url);}
        if(k=='v'||k=='V'){
            if(incoming[0])fill(incoming);
            else dm.notice=6;
        }
        if(k=='o'||k=='O')wm_open_arg("files",DEST);
        return;
    }
    if(dm.count && (k==K_DOWN || k==K_UP || k==K_TAB)){
        if(k==K_TAB && !dm.edit){dm.edit=1;return;}
        if(dm.edit)dm.selected=k==K_UP?dm.count-1:0;
        else dm.selected=clamp(dm.selected+(k==K_DOWN?1:-1),0,dm.count-1);
        dm.edit=dm.all=0;
        dm.top=clamp(dm.top,dm.selected-v.rows+1,dm.selected);
        return;
    }
    if(!dm.edit && dm.selected>=0 && dm.selected<dm.count){
        if(k==K_ENTER || k==' '){control(dm.selected);return;}
        if(k==K_DELETE){secondary(dm.selected);return;}
        if(k==K_F2){fill(dm.rows[dm.selected].url);return;}
    }
    if(k==K_ENTER){add();return;}
    dm.edit=1;
    if(dm.all && (k==K_BACKSPACE || k==K_DELETE || key_is_printable(k))){
        fill("");
        if(k==K_BACKSPACE || k==K_DELETE)return;
    }
    dm.all=0;
    int n=(int)strlen(dm.url),p=dm.cursor;
    if(k==K_LEFT)dm.cursor=max_i(0,p-1);
    if(k==K_RIGHT)dm.cursor=min_i(n,p+1);
    if(k==K_HOME)dm.cursor=0;
    if(k==K_END)dm.cursor=n;
    if(k==K_BACKSPACE && p>0){memmove(dm.url+p-1,dm.url+p,n-p+1);dm.cursor--;dm.full=0;}
    if(k==K_DELETE && p<n){memmove(dm.url+p,dm.url+p+1,n-p);dm.full=0;}
    if(key_is_printable(k)){
        if(n>=ADDRESS-1){dm.full=dm.notice=1;return;}
        memmove(dm.url+p+1,dm.url+p,n-p+1);
        dm.url[dm.cursor++]=(char)k;
    }
}
App app_downloads={"downloads","Downloads",RGB(18,185,150),init,draw,event,stats,NULL,NULL,0};
