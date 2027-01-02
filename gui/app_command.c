/* One local BusyBox shell. Only allocate scrollback while Command is open. */
#define _GNU_SOURCE
#include "gui.h"
#include <stdlib.h>
#ifndef HMH_HOST
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pty.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

enum { HISTORY=256, COLUMNS=240 };
typedef struct {
    char lines[HISTORY][COLUMNS+1];
    int at,used,col,offset,cols,rows,esc,param;
    int fd,pid;
} Terminal;
extern App app_command;
int command_fd(void)
{
    Terminal *t=app_command.state;
    return t?t->fd:-1;
}
static char *current(Terminal *t) {return t->lines[t->at];}
static void newline(Terminal *t)
{
    t->at=(t->at+1)%HISTORY;
    if(t->used<HISTORY) t->used++;
    if(t->offset && t->offset<t->used-1) t->offset++;
    t->col=0;
    memset(current(t),0,COLUMNS+1);
}
static void consume(Terminal *t,unsigned char ch)
{
    if(t->esc) {
        if(t->esc==1) { t->esc=ch=='['?2:0;t->param=0;return; }
        if(ch>='0' && ch<='9') {if(t->param<1000) t->param=10*t->param+ch-'0';return;}
        if(ch<0x40 || ch>0x7e) return;
        int n=t->param?t->param:1;
        if(ch=='K') memset(current(t)+t->col,0,COLUMNS+1-t->col);
        if(ch=='D') t->col=n<t->col?t->col-n:0;
        if(ch=='C') t->col=t->col+n<t->cols?t->col+n:t->cols-1;
        if(ch=='J' && t->param==2) {
            memset(t->lines,0,sizeof t->lines);
            t->col=t->offset=t->at=0;t->used=1;
        }
        if(ch=='H') t->col=0;
        t->esc=0;return;
    }
    if(ch==27) {t->esc=1;return;}
    if(ch=='\r') {t->col=0;return;}
    if(ch=='\n') {newline(t);return;}
    if(ch=='\b') {if(t->col) t->col--;return;}
    if(ch=='\t') {int n=8-t->col%8;while(n--) consume(t,' ');return;}
    if(ch<32 || ch==127) return;
    if(t->col>=t->cols) newline(t);
    char *row=current(t);
    for(int i=t->col-1;i>=0 && !row[i];i--) row[i]=' ';
    row[t->col++]=ch>=128?'?':ch;
}
static void output(Terminal *t,const char *s) {while(*s) consume(t,*s++);}
static void resize(Terminal *t)
{
    int w=(wm_client_width()-40)/8,h=(wm_client_height()-76)/19;
    if(w>COLUMNS) w=COLUMNS;
    if(w<10) w=10;
    if(h<2) h=2;
    if(t->cols==w && t->rows==h) return;
    t->cols=w;t->rows=h;
#ifndef HMH_HOST
    struct winsize ws={.ws_col=w,.ws_row=h};
    if(t->fd>=0) ioctl(t->fd,TIOCSWINSZ,&ws);
#endif
}
#ifndef HMH_HOST
static int start_shell(Terminal *t)
{
    struct winsize ws={.ws_col=t->cols,.ws_row=t->rows};
    int master;
    int child=forkpty(&master,NULL,NULL,&ws);
    if(child<0) return 0;
    if(!child) {
        if(syscall(SYS_close_range,3u,~0u,0u)<0 ||
           prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)<0 || setgroups(0,NULL)<0 ||
           setgid(1000)<0 || setuid(1000)<0 || chdir("/data/Documents")<0) _exit(126);
        char *env[]={"TERM=dumb","HOME=/data/Documents","PATH=/bin","PS1=hmh $ ","USER=hmh",NULL};
        execle("/bin/sh","sh","-i",(char *)NULL,env);
        _exit(127);
    }
    if(fcntl(master,F_SETFL,O_NONBLOCK)<0 || fcntl(master,F_SETFD,FD_CLOEXEC)<0) {
        close(master);kill(child,SIGKILL);waitpid(child,NULL,0);return 0;
    }
    t->fd=master;t->pid=child;
    return 1;
}
#endif
void command_pump(void)
{
#ifndef HMH_HOST
    Terminal *t=app_command.state;
    if(!t || t->fd<0) return;
    char buf[2048];
    for(int pass=0;pass<8;pass++) {
        ssize_t n=read(t->fd,buf,sizeof buf);
        if(n<0 && (errno==EINTR || errno==EAGAIN)) break;
        if(n<=0) {
            close(t->fd);t->fd=-1;
            output(t,"\nShell closed. Press Enter to start again.");
            wm_invalidate();break;
        }
        for(ssize_t i=0;i<n;i++) consume(t,(unsigned char)buf[i]);
        wm_invalidate();
    }
#endif
}
static void stop(Terminal *t)
{
#ifndef HMH_HOST
    if(t->fd>=0) close(t->fd);
    if(t->pid>0) {
        kill(t->pid,SIGKILL);
        while(waitpid(t->pid,NULL,0)<0 && errno==EINTR) {}
    }
#endif
    t->fd=-1;t->pid=0;
}
static int init(App *a)
{
    Terminal *t=calloc(1,sizeof *t);
    if(!t) return 1;
    a->state=t;t->fd=-1;t->used=1;
    resize(t);
    output(t,"HMH OS  /  BusyBox sh\nTry  pwd   ls   uname -a   free   df -h\n\n");
#ifdef HMH_HOST
    output(t,"Desktop preview. No shell attached.");
#else
    if(!start_shell(t)) output(t,"Unable to open the shell. Press Enter to retry.");
#endif
    return 0;
}
static void close_app(App *a)
{
    if(a->state) {stop(a->state);free(a->state);a->state=NULL;}
}
static void draw(App *a,Canvas *c)
{
    Terminal *t=a->state;
    if(!t) return;
    resize(t);
    int w=wm_client_width(),h=wm_client_height();
    rect(c,0,0,w,h,0x0b1426);
    rect(c,0,0,w,38,0x172640);
    rect_round(c,15,14,10,10,5,t->fd>=0?0x56e8bd:0xeb9863);
    text(c,36,11,"Command    /    hmh",0xe1f4ff,1);
    if(w>=480) text(c,w-214,11,"Ctrl+C stop   Alt+F4 close",0xbdd3ec,1);
    int count=t->used-t->offset;
    if(count>t->rows) count=t->rows;
    for(int i=0;i<count;i++) {
        const char *line=t->lines[(t->at+HISTORY-t->offset-count+1+i)%HISTORY];
        text(c,18,51+i*19,line,!strncmp(line,"hmh $ ",6)?0x7af6ce:0xe4eaff,1);
    }
    if(!t->offset && t->fd>=0)
        rect(c,18+8*(t->col<t->cols?t->col:t->cols-1),51+(count-1)*19,2,16,0x73ffca);
    if(t->offset) text(c,18,h-20,"Scroll down to return to the prompt",0x96dcea,1);
}
static void event(App *a,const Event *e)
{
    Terminal *t=a->state;
    if(!t) return;
    if(e->type==EV_WHEEL || (e->type==EV_KEY && (e->key==K_PGUP || e->key==K_PGDN))) {
        t->offset+=e->type==EV_WHEEL?-3*e->delta:e->key==K_PGUP?t->rows-1:1-t->rows;
        if(t->offset>t->used-t->rows) t->offset=t->used-t->rows;
        if(t->offset<0) t->offset=0;
        wm_invalidate();return;
    }
    if(e->type!=EV_KEY) return;
#ifndef HMH_HOST
    if(t->fd<0) {
        if(e->key==K_ENTER) {close_app(a);init(a);}
        return;
    }
    char single[2]={0};
    const char *s=single;
    int k=e->key;
    switch(k) {
    case K_ENTER:s="\r";break;
    case K_BACKSPACE:s="\177";break;
    case K_TAB:s="\t";break;
    case K_ESC:s="\033";break;
    case K_UP:s="\033[A";break;
    case K_DOWN:s="\033[B";break;
    case K_LEFT:s="\033[D";break;
    case K_RIGHT:s="\033[C";break;
    case K_DELETE:s="\033[3~";break;
    case K_HOME:s="\001";break;
    case K_END:s="\005";break;
    default:
        if(k<32 || k>126) return;
        single[0]=(e->mods&MOD_CTRL)?(k&31):k;
    }
    t->offset=0;
    (void)write(t->fd,s,strlen(s));
#endif
}
App app_command={"command","Command",0x308f96,init,draw,event,NULL,close_app,NULL,0};
