/* A single, on-demand X11 session is shared by installed programs. It
 * survives hiding Apps. No X client has access to the HMH framebuffer. */
#ifndef HMH_HOST
#define LINUX_ROOT "/persist/Linux"
#define SESSION_GROUP "/run/hmh-cgroup/session"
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
#include "linux_launcher.inc"
static pid_t installer,setup_pid,server,wm_pid,bridge,clients[24];
static int channel=-1, screenfd=-1, queued_launch;
static int grouped,stopping,restart_required;
static unsigned last_tick,started_at,stop_at,last_change,last_read;
static char launch_name[80],document[256];
static unsigned *shadow;
static struct PackageRequest {
    char op[8],target[sizeof st.file],error[sizeof st.phase];
} request;

static int session_active(void)
{
    return server || setup_pid || queued_launch || stopping || restart_required;
}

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
    char name[72],ver[80];
    while(fp && fscanf(fp,"%71s %79s",name,ver)==2){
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
    if(fp)fclose(fp);
    /* Search rows live beyond the registry range and stay selected across
     * a failed installation or a reopen of the Apps window. */
    if(st.selected>=st.n && st.selected<MAX_ENTRIES)st.selected=st.n-1;
}

static void change_package(const char *op,const char *target)
{
    if(!st.persistent){message("volume");return;}
    if(installer || stopping || queued_launch || setup_pid){message("busy");return;}
    if(!strcmp(op,"remove") && session_active()){
        message(grouped?"restart":"restartrequired");return;
    }
    if(strlen(target)>=sizeof request.target){message("badfile");return;}
    struct PackageRequest next={0};
    snprintf(next.op,sizeof next.op,"%s",op);
    snprintf(next.target,sizeof next.target,"%s",target);
    unlink("/run/apps.cancel");
    unlink("/run/apps.status");
    pid_t p=fork();
    if(!p){
        log_output();
        execl("/bin/hmh-fetch","hmh-fetch","apps",op,target,(char *)NULL);
        _exit(127);
    }
    if(p<0){message("worker");return;}
    request=next;
    installer=p;st.busy=1;st.confirm=-1;st.edit=0;
    st.file[0]=st.detail[0]=0;
    st.bytes=st.expected=0;
    st.cancel_pending=0;
    st.progress=st.total=0;
    message("check");
}

static int can_cancel(void)
{
    return installer && !st.cancel_pending && (!strcmp(request.op,"install") || !strcmp(request.op,"file")) &&
           (!strcmp(st.phase,"check") || !strcmp(st.phase,"resolve") ||
            !strcmp(st.phase,"download") || !strcmp(st.phase,"verify"));
}
static void cancel_package(void)
{
    if(!can_cancel())return;
    /* A marker, not a signal. The worker finishes an apk mutation if it
       has already entered the commit phase. */
    int fd=open("/run/apps.cancel",O_CREAT|O_WRONLY|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd>=0){close(fd);st.cancel_pending=1;}
}
static int package_retry_available(void)
{
    return !installer && request.error[0] && !strcmp(request.error,st.phase);
}
static void retry_package(void)
{
    if(!package_retry_available())return;
    if(!strcmp(request.op,"search"))
        snprintf(st.name,sizeof st.name,"%.*s",(int)sizeof st.name-1,request.target);
    change_package(request.op,request.target);
}

static void poll_installer(void)
{
    if(!installer)return;
    int status=0;
    pid_t result=waitpid(installer,&status,WNOHANG);
    if(result<0 && errno==EINTR)return;
    FILE *f=fopen("/run/apps.status","r");
    char phase[32]={0},label[128]={0};int n=0,total=0;
    if(f){
        long long bytes=0,expected=0;
        if(fscanf(f,"%31s %d %d %127s %lld %lld",phase,&n,&total,label,&bytes,&expected)>=3 &&
           strcmp(phase,"error") && (strcmp(phase,st.phase) || n!=st.progress ||
           total!=st.total || bytes!=st.bytes || expected!=st.expected || strcmp(label,st.detail))){
            st.bytes=bytes;st.expected=expected;
            snprintf(st.detail,sizeof st.detail,"%s",label);
            st.progress=n;st.total=total;
            message(phase);
        }
        fclose(f);
    }
    if(!result)return;
    unlink("/run/apps.cancel");
    installer=0;st.busy=st.cancel_pending=0;st.confirm=-1;
    update_space();
    load_library();
    if(result<0 || !WIFEXITED(status) || WEXITSTATUS(status)!=0 ||
       (strcmp(phase,"done") && strcmp(phase,"removed") && strcmp(phase,"cleaned") && strcmp(phase,"results"))){
        message(!strcmp(phase,"error") && label[0]?label:"worker");
        /* Removing an app always requires a fresh confirmation. A retry of an
         * install must use the original request, even after the user scrolls. */
        if(strcmp(request.op,"remove") && strcmp(request.op,"clean")){
            snprintf(request.error,sizeof request.error,"%s",st.phase);
            const char *slash=strrchr(request.target,'/');
            snprintf(st.detail,sizeof st.detail,"%.*s",(int)sizeof st.detail-1,
                     slash?slash+1:request.target);
        }
    }else if(!strcmp(phase,"results")){
        show_results();
    }else if(!strcmp(phase,"done")){
        int i=find_entry(label);
        if(i>=0){st.selected=i;st.tab=1;st.reveal=1;}
        st.edit=0;
    }
    app_software.dirty=1;
}

static int exited(pid_t *p,int *code)
{
    if(*p<=0)return 0;
    int status=0;
    pid_t result=waitpid(*p,&status,WNOHANG);
    if(!result || (result<0 && errno!=ECHILD))return 0;
    if(code)*code=result>0 && WIFEXITED(status)?WEXITSTATUS(status):-1;
    *p=0;return 1;
}

/* All processes spawned into the Alpine desktop, including descendants
 * that detach from their original process group, stay in this one cgroup.
 * Setup, the HMH desktop and package workers never join it. */
static int group_write(const char *path,const char *value)
{
    int fd=open(path,O_WRONLY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return 0;
    int ok=write(fd,value,2)==2;
    close(fd);
    return ok;
}
static int group_empty(void)
{
    FILE *f=fopen(SESSION_GROUP "/cgroup.events","r");
    if(!f)return 0;
    char line[64];
    int empty=0;
    while(fgets(line,sizeof line,f))
        if(!strcmp(line,"populated 0\n")){empty=1;break;}
    fclose(f);
    return empty;
}
static pid_t child(const char *const *argv,int input)
{
    pid_t p=fork();
    if(p!=0)return p>0?p:0;
    log_output();
    if(grouped && !group_write(SESSION_GROUP "/cgroup.procs","0\n")){
        perror("joining Linux desktop cgroup");_exit(126);
    }
    if(input<0)input=open("/dev/null",O_RDONLY);
    if(input<0 || dup2(input,0)<0)_exit(126);
    if(syscall(SYS_close_range,3u,~0u,0u)<0)_exit(126);
    if(chroot(LINUX_ROOT)<0 || chdir("/home/hmh/Documents")<0 ||
       setgroups(0,NULL)<0 || setgid(1000)<0 || setuid(1000)<0 ||
       prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0)_exit(126);
    const char *env[]={"DISPLAY=:1","HOME=/home/hmh","USER=hmh","LOGNAME=hmh",
        "XDG_RUNTIME_DIR=/run/user/1000","GSETTINGS_BACKEND=keyfile",
        "GSETTINGS_SCHEMA_DIR=/run/user/1000/schemas","SAL_USE_VCLPLUGIN=gen","SHELL=/bin/sh",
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
    if(!bridge){close(pair[0]);channel=-1;return 0;}
    channel=pair[0];return 1;
}

static void signal_clients(int sig)
{
    /* PIDs are direct unreaped children. Do not use a negative PID or
     * signal zero, even on a failed fork. */
    for(int i=0;i<24;i++)if(clients[i]>1)kill(clients[i],sig);
    if(bridge>1)kill(bridge,sig);
    if(wm_pid>1)kill(wm_pid,sig);
    if(server>1)kill(server,sig);
}

static void stop_display(int failed)
{
    if(stopping)return;
    stopping=failed?2:1;
    stop_at=wm_frame_ms();
    st.view=queued_launch=ready=black=0;
    if(channel>=0)close(channel);
    if(screenfd>=0)close(screenfd);
    channel=screenfd=-1;
    free(framebuf);framebuf=NULL;
    free(shadow);shadow=NULL;
    signal_clients(SIGTERM);
    message("stopping");
}
static void end_session(void)
{
    if(stopping || !session_active())return;
    if(installer || setup_pid){message("busy");return;}
    if(!grouped || restart_required){message("restartrequired");return;}
    stop_display(0);
}

static void finish_stop(unsigned now)
{
    int running=server || wm_pid || bridge;
    for(int i=0;i<24;i++)if(clients[i]>0)running=1;
    int elapsed=(int)(now-stop_at);
    if(elapsed>=1000 && (running || (grouped && !group_empty()))){
        signal_clients(SIGKILL);
        if(grouped)group_write(SESSION_GROUP "/cgroup.kill","1\n");
    }
    if(running || (grouped && !group_empty())){
        if(elapsed>=5000)message("restartrequired");
        return;
    }
    /* Without a child cgroup we cannot prove that a detached process is
     * gone after a server crash. Keep package removal disabled in that case. */
    restart_required=!grouped;
    message(stopping==2?"session":"stopped");
    stopping=grouped=0;
}

static int executable_in_root(const char *path)
{
    char full[256];
    snprintf(full,sizeof full,LINUX_ROOT "%s",path);
    struct stat s;
    /* Absolute symlinks have to resolve inside the Alpine chroot. Leave
     * the final executable permission check to execve after setuid. */
    return !lstat(full,&s) && (S_ISLNK(s.st_mode) ||
                             (S_ISREG(s.st_mode) && (s.st_mode&0111)));
}

static int desktop_launcher(const char *name,LinuxLauncher *out)
{
    int fd=open(LINUX_ROOT "/usr/share/applications",O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0)return 0;
    DIR *dir=fdopendir(fd);
    if(!dir){close(fd);return 0;}
    int best=0;
    struct dirent *entry;
    while((entry=readdir(dir))!=NULL){
        const char *filename=entry->d_name;
        if(filename[0]=='.' || !strstr(filename,".desktop"))continue;
        int f=openat(fd,filename,O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        if(f<0)continue;
        struct stat s;
        if(fstat(f,&s) || !S_ISREG(s.st_mode) || s.st_uid || (s.st_mode&022) ||
           s.st_size>65536){close(f);continue;}
        FILE *fp=fdopen(f,"r");
        if(!fp){close(f);continue;}
        LinuxLauncher candidate;
        int rank=launcher_parse(fp,filename,name,&candidate);
        fclose(fp);
        if(rank>best && executable_in_root(candidate.path)){
            *out=candidate;best=rank;
            if(best==3)break;
        }
    }
    closedir(dir);
    return best;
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
    const char *wrapper[11]={"/run/hmh-open"};
    const char **args=wrapper+1;
    LinuxLauncher app;
    if(tool || !strcmp(launch_name,"libreoffice")){
        args[0]="/usr/lib/libreoffice/program/soffice";
        args[1]="--nologo";args[2]="--norestore";args[3]="--nofirststartwizard";
        args[4]=document[0]?document:tool;
    }else{
        if(!desktop_launcher(launch_name,&app)){
            snprintf(app.path,sizeof app.path,"/usr/bin/%s",launch_name);
            if(!executable_in_root(app.path)){message("noexec");return;}
            app.terminal=strcmp(launch_name,"xcalc") && strcmp(launch_name,"xterm") &&
                         strcmp(launch_name,"xeyes");
        }
        if(!app.terminal)args[0]=app.path;
        else{
            args[0]="/usr/bin/xterm";args[1]="-hold";args[2]="-e";args[3]=app.path;
        }
    }
    clients[i]=child(wrapper,-1);
    if(!clients[i]){message("worker");return;}
    last_change=wm_frame_ms();
    message("running");st.view=1;
}
static void start_session(const char *name,const char *file)
{
    if(!st.persistent || st.busy || queued_launch || stopping)return;
    if(restart_required){message("restartrequired");return;}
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
    int code;
    if(exited(&setup_pid,&code)){
        if(code || access("/run/linux-ready",F_OK)){queued_launch=0;message("session");return;}
        grouped=!access(SESSION_GROUP "/cgroup.kill",W_OK) &&
                !access(SESSION_GROUP "/cgroup.procs",W_OK);
        if(grouped && !group_empty()){
            queued_launch=grouped=0;restart_required=1;message("restartrequired");return;
        }
        server=child((const char *[]){"/run/hmh-display",NULL},-1);
        if(!server){queued_launch=0;message("session");return;}
    }
    int failed=0;
    for(int i=0;i<24;i++)
        if(exited(clients+i,&code) && code)failed=1;
    exited(&wm_pid,NULL);
    int lost_server=exited(&server,NULL);
    int lost_input=exited(&bridge,NULL);
    if(stopping){finish_stop(now);return;}
    if(lost_server){stop_display(1);return;}
    if(failed && st.view && (!ready || black)){
        st.view=0;message("launcherr");
    }
    if(lost_input && screenfd>=0){
        if(channel>=0)close(channel);
        channel=-1;
        /* A failed input helper must not terminate live documents. */
        static unsigned input_retry;
        if((input_retry && now-input_retry<5000) || !input_start()){
            st.view=ready=0;message("session");
        }
        input_retry=now;
    }
    if(!server)return;
    if(queued_launch && (int)(now-started_at)>20000){
        stop_display(1);return;
    }
    if(queued_launch && screenfd<0 && !access(LINUX_ROOT "/tmp/.X11-unix/X1",F_OK)){
        int fd=open(LINUX_ROOT "/tmp/Xvfb_screen0",O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if(fd<0)return;
        unsigned h[25];
        if(read(fd,h,sizeof h)!=sizeof h || ntohl(h[1])!=7 || ntohl(h[4])!=XW ||
           ntohl(h[5])!=XH || ntohl(h[11])!=32 || ntohl(h[12])!=4*XW ||
           ntohl(h[0])<sizeof h || ntohl(h[0])>4096 || ntohl(h[19])>256){close(fd);return;}
        pixel_offset=ntohl(h[0])+ntohl(h[19])*12;
        screenfd=fd;
        wm_pid=child((const char *[]){"/usr/bin/openbox",NULL},-1);
        if(!wm_pid){stop_display(1);return;}
        started_at=now;
    }
    if(screenfd<0)return;
    if(queued_launch && now-started_at>=350){
        if(!bridge && !input_start()){queued_launch=0;message("session");return;}
        launch();
    }
    if(!software_interactive())return;
    /* A stationary desktop does not need a 4 MiB copy every 33 ms. An
     * input event or a changed frame restores interactive sampling. */
    if(ready && now-last_change>350 && now-last_read<140)return;
    last_read=now;
    if(!framebuf)framebuf=malloc(XSIZE);
    if(!shadow)shadow=calloc(1,XSIZE);
    if(!framebuf || !shadow){st.view=0;message("memory");return;}
    if(pread(screenfd,shadow,XSIZE,pixel_offset)==XSIZE && (!ready || memcmp(framebuf,shadow,XSIZE))){
        last_change=now;
        unsigned *swap=framebuf;framebuf=shadow;shadow=swap;
        ready=1;black=1;
        for(int p=0;p<XW*XH;p+=53){
            unsigned rgb=framebuf[p]&0xffffff;
            if(rgb && rgb!=HMH_X11_BACKGROUND){black=0;break;}
        }
        app_software.dirty=1;
    }
}
static void send_input(const Event *e)
{
    last_change=wm_frame_ms();
    if(channel>=0)send(channel,e,sizeof *e,MSG_NOSIGNAL|MSG_DONTWAIT);
}
#else
static void load_library(void){st.n=FIXED;}
static void change_package(const char *op,const char *name){(void)op;(void)name;(void)show_results;message("volume");}
static int session_active(void){return 0;}
static void end_session(void){}
static int package_retry_available(void){return 0;}
static int can_cancel(void){return 0;}
static void cancel_package(void){}
static void retry_package(void){}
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
