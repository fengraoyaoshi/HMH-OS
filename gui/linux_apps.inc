/* A single, on-demand X11 session is shared by installed programs. It
 * survives hiding Apps. No X client has access to the HMH framebuffer. */
#ifndef HMH_HOST
#define LINUX_ROOT "/persist/Linux"
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <arpa/inet.h>
#include <dirent.h>
#include <grp.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
static pid_t installer,setup_pid,server,wm_pid,bridge,clients[24];
static int channel=-1, screenfd=-1, queued_launch;
static unsigned last_tick,started_at;
static char launch_name[80],document[256];
static unsigned *shadow;

static void log_output(void)
{
    int fd=open("/run/apps.log",O_WRONLY|O_APPEND|O_CREAT,0600);
    if(fd>=0){dup2(fd,1);dup2(fd,2);close(fd);}
}
static void load_library(void)
{
    st.persistent=access("/run/hmh-volume",R_OK)==0;
    for(int i=0;i<FIXED;i++)entries[i].version[0]=0;
    st.n=FIXED;
    FILE *fp=fopen("/persist/apps/installed","r");
    if(!fp)return;
    char name[72],ver[80];
    while(fscanf(fp,"%71s %79s",name,ver)==2){
        if(!valid_name(name))continue;
        int i=find_entry(name);
        if(i<0){
            if(st.n>=MAX_ENTRIES)break;
            i=st.n++;
            snprintf(entries[i].name,sizeof entries[i].name,"%s",name);
            entries[i].title=NULL;
        }
        snprintf(entries[i].version,sizeof entries[i].version,"%s",ver);
    }
    fclose(fp);
    if(st.selected>=st.n)st.selected=st.n-1;
}

static void change_package(const char *op,const char *target)
{
    if(!st.persistent){message("volume");return;}
    if(installer){message("busy");return;}
    if(!strcmp(op,"remove") && server){message("restart");return;}
    unlink("/run/apps.status");
    pid_t p=fork();
    if(!p){
        log_output();
        execl("/bin/hmh-fetch","hmh-fetch","apps",op,target,(char *)NULL);
        _exit(127);
    }
    if(p<0){message("worker");return;}
    installer=p;st.busy=1;
    st.file[0]=st.detail[0]=0;
    st.progress=st.total=0;
    message("check");
}

static void poll_installer(void)
{
    if(!installer)return;
    int status=0;
    int ended=waitpid(installer,&status,WNOHANG)==installer;
    FILE *f=fopen("/run/apps.status","r");
    char phase[32]={0},label[128]={0};int n=0,total=0;
    if(f){
        if(fscanf(f,"%31s %d %d %127s",phase,&n,&total,label)>=3 &&
           (strcmp(phase,st.phase) || n!=st.progress || strcmp(label,st.detail))){
            snprintf(st.detail,sizeof st.detail,"%s",label);
            st.progress=n;st.total=total;
            message(phase);
        }
        fclose(f);
    }
    if(!ended)return;
    installer=0;st.busy=0;
    load_library();
    if(!strcmp(phase,"error"))message(label);
    else if(!WIFEXITED(status) || WEXITSTATUS(status)!=0 || !phase[0])message("worker");
    else if(!strcmp(phase,"done")){
        int i=find_entry(label);
        if(i>=0)st.top=st.selected=i;
        st.edit=0;
    }
    app_software.dirty=1;
}

static int exited(pid_t *p)
{
    if(*p<=0 || waitpid(*p,NULL,WNOHANG)!=*p)return 0;
    *p=0;return 1;
}
static pid_t child(const char *const *argv,int input)
{
    pid_t p=fork();
    if(p!=0)return p>0?p:0;
    log_output();
    if(input<0)input=open("/dev/null",O_RDONLY);
    if(input<0 || dup2(input,0)<0)_exit(126);
    if(syscall(SYS_close_range,3u,~0u,0u)<0)_exit(126);
    if(chroot(LINUX_ROOT)<0 || chdir("/home/hmh/Documents")<0 ||
       setgroups(0,NULL)<0 || setgid(1000)<0 || setuid(1000)<0 ||
       prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0)_exit(126);
    const char *env[]={"DISPLAY=:1","HOME=/home/hmh","USER=hmh","LOGNAME=hmh",
        "XDG_RUNTIME_DIR=/run/user/1000","SAL_USE_VCLPLUGIN=gen","SHELL=/bin/sh",
        "PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin","LIBGL_ALWAYS_SOFTWARE=1",
        lang()==LANG_ZH?"LANG=zh_CN.UTF-8":"LANG=en_US.UTF-8",NULL};
    execve(argv[0],(char *const *)argv,(char *const *)env);
    perror(argv[0]);_exit(127);
}
static int input_start(void)
{
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair))return 0;
    bridge=child((const char *[]){"/run/hmh-xinput",NULL},pair[1]);
    close(pair[1]);
    if(channel>=0)close(channel);
    channel=pair[0];
    return bridge>0;
}
static void launch(void)
{
    queued_launch=0;
    int i=0;
    while(i<24 && clients[i]>0)i++;
    if(i==24){message("busy");return;}
    const char *tool=NULL;
    if(!strcmp(launch_name,"libreoffice-writer"))tool="--writer";
    if(!strcmp(launch_name,"libreoffice-calc"))tool="--calc";
    if(!strcmp(launch_name,"libreoffice-impress"))tool="--impress";
    if(!strcmp(launch_name,"libreoffice-draw"))tool="--draw";
    const char *args[10]={0};
    char bin[160];
    if(tool || !strcmp(launch_name,"libreoffice")){
        args[0]="/usr/lib/libreoffice/program/soffice";
        args[1]="--nologo";args[2]="--norestore";args[3]="--nofirststartwizard";
        args[4]=document[0]?document:tool;
    }else{
        /* Ordinary desktop packages with a same-name executable use it
         * directly. Console tools run in xterm without a shell string. */
        snprintf(bin,sizeof bin,"/usr/bin/%s",launch_name);
        char path[256];
        snprintf(path,sizeof path,LINUX_ROOT "%s",bin);
        if(access(path,X_OK)){message("noexec");return;}
        snprintf(path,sizeof path,LINUX_ROOT "/usr/share/applications/%s.desktop",launch_name);
        if(!access(path,R_OK) || !strcmp(launch_name,"xcalc") ||
           !strcmp(launch_name,"xterm") || !strcmp(launch_name,"xeyes"))args[0]=bin;
        else{
            args[0]="/usr/bin/xterm";args[1]="-hold";args[2]="-e";args[3]=bin;
        }
    }
    clients[i]=child(args,-1);
    if(!clients[i]){message("worker");return;}
    message("running");st.view=1;
}
static void start_session(const char *name,const char *file)
{
    if(!st.persistent || st.busy || queued_launch)return;
    if(find_entry(name)<0 || !entries[find_entry(name)].version[0]){message("installfirst");return;}
    snprintf(launch_name,sizeof launch_name,"%s",name);
    snprintf(document,sizeof document,"%s",file?file:"");
    if(screenfd>=0 && bridge){launch();return;}
    queued_launch=1;started_at=wm_frame_ms();
    message("starting");
    if(!server && !setup_pid){
        pid_t p=fork();
        if(!p){log_output();execl("/bin/linux-session","linux-session",(char *)NULL);_exit(127);}
        if(p<0){queued_launch=0;message("worker");return;}
        setup_pid=p;
    }
}
static void poll_session(unsigned now)
{
    if(exited(&setup_pid)){
        if(access("/run/linux-ready",F_OK)){queued_launch=0;message("session");return;}
        server=child((const char *[]){"/run/hmh-display",NULL},-1);
        if(!server){queued_launch=0;message("session");return;}
    }
    for(int i=0;i<24;i++)exited(clients+i);
    exited(&wm_pid);
    if(exited(&server)){
        if(screenfd>=0)close(screenfd);
        screenfd=-1;ready=0;st.view=queued_launch=0;message("session");
    }
    if(exited(&bridge) && screenfd>=0){
        close(channel);channel=-1;st.view=0;message("session");
    }
    if(!server)return;
    if(queued_launch && (int)(now-started_at)>20000){
        queued_launch=0;message("session");return;
    }
    if(queued_launch && screenfd<0 && !access(LINUX_ROOT "/tmp/.X11-unix/X1",F_OK)){
        int fd=open(LINUX_ROOT "/tmp/Xvfb_screen0",O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if(fd<0)return;
        unsigned h[25];
        if(read(fd,h,sizeof h)!=sizeof h || ntohl(h[1])!=7 || ntohl(h[4])!=XW ||
           ntohl(h[5])!=XH || ntohl(h[11])!=32 || ntohl(h[12])!=4*XW ||
           ntohl(h[0])>4096 || ntohl(h[19])>256){close(fd);return;}
        pixel_offset=ntohl(h[0])+ntohl(h[19])*12;
        screenfd=fd;
        wm_pid=child((const char *[]){"/usr/bin/openbox",NULL},-1);
        started_at=now;
    }
    if(screenfd<0)return;
    if(queued_launch && now-started_at>=350){
        if(!bridge && !input_start()){queued_launch=0;message("session");return;}
        launch();
    }
    if(!software_interactive())return;
    if(!framebuf)framebuf=malloc(XSIZE);
    if(!shadow)shadow=calloc(1,XSIZE);
    if(!framebuf || !shadow){st.view=0;message("memory");return;}
    if(pread(screenfd,shadow,XSIZE,pixel_offset)==XSIZE && (!ready || memcmp(framebuf,shadow,XSIZE))){
        unsigned *swap=framebuf;framebuf=shadow;shadow=swap;
        ready=1;black=1;
        for(int p=0;p<XW*XH;p+=53)if(framebuf[p]&0xffffff){black=0;break;}
        app_software.dirty=1;
    }
}
static void send_input(const Event *e)
{
    if(channel>=0)send(channel,e,sizeof *e,MSG_NOSIGNAL|MSG_DONTWAIT);
}
#else
static void load_library(void){st.n=FIXED;}
static void change_package(const char *op,const char *name){(void)op;(void)name;message("volume");}
static void start_session(const char *name,const char *file){(void)name;(void)file;}
static void send_input(const Event *e){(void)e;}
#endif

int software_interactive(void){return st.view && wm_active_id() && !strcmp(wm_active_id(),"apps");}
void software_pump(unsigned now)
{
#ifndef HMH_HOST
    if(now-last_tick<(st.view?32u:150u))return;
    last_tick=now;
    poll_installer();poll_session(now);
#else
    (void)now;
#endif
}
