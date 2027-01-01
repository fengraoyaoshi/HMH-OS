/* This optional helper runs inside the Alpine root as the desktop user.
 * It accepts fixed-size GUI events, never text commands. */
#define _DEFAULT_SOURCE
#include "gui.h"
#include <errno.h>
#include <sys/socket.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

static KeySym symbol(int key)
{
    static const KeySym nav[]={XK_Up,XK_Down,XK_Left,XK_Right,XK_Return,
        XK_Escape,XK_Tab,XK_BackSpace,XK_Delete,XK_Home,XK_End,XK_Page_Up,XK_Page_Down};
    if(key>=K_UP && key<=K_PGDN)return nav[key-K_UP];
    if(key>=K_F1 && key<=K_F12)return XK_F1+key-K_F1;
    return key>=32 && key<127?(KeySym)key:NoSymbol;
}
static void press(Display *d,KeySym sym,int down)
{
    KeyCode code=XKeysymToKeycode(d,sym);
    if(code)XTestFakeKeyEvent(d,code,down,CurrentTime);
}
static void mods(Display *d,int m,int down)
{
    if(m&MOD_SHIFT)press(d,XK_Shift_L,down);
    if(m&MOD_CTRL)press(d,XK_Control_L,down);
    if(m&MOD_ALT)press(d,XK_Alt_L,down);
}
/* The WM owns focus and stacking. Ask it to restore/cycle the next X11
 * client (including minimized clients) or toggle the active client's size. */
static Window *windows(Display *d,const char *property,unsigned long *n)
{
    Atom type;
    int format;
    unsigned long remain;
    unsigned char *value=NULL;
    int ok=XGetWindowProperty(d,DefaultRootWindow(d),XInternAtom(d,property,False),
                0,128,False,XA_WINDOW,&type,&format,n,&remain,&value);
    if(ok==Success && type==XA_WINDOW && format==32 && *n)return (Window *)value;
    if(value)XFree(value);
    *n=0;return NULL;
}
static void window_action(Display *d,int next)
{
    unsigned long n;
    Window *current=windows(d,"_NET_ACTIVE_WINDOW",&n);
    Window target=current?*current:None;
    if(current)XFree(current);
    XEvent x={0};
    x.xclient.type=ClientMessage;x.xclient.format=32;
    if(next){
        Window *list=windows(d,"_NET_CLIENT_LIST",&n);
        if(!list)return;
        unsigned long i=0;
        while(i<n && list[i]!=target)i++;
        target=list[i<n?(i+1)%n:0];
        XFree(list);
        x.xclient.message_type=XInternAtom(d,"_NET_ACTIVE_WINDOW",False);
        x.xclient.data.l[0]=2;
        x.xclient.data.l[1]=CurrentTime;
    }else{
        x.xclient.message_type=XInternAtom(d,"_NET_WM_STATE",False);
        x.xclient.data.l[0]=2;
        x.xclient.data.l[1]=XInternAtom(d,"_NET_WM_STATE_MAXIMIZED_VERT",False);
        x.xclient.data.l[2]=XInternAtom(d,"_NET_WM_STATE_MAXIMIZED_HORZ",False);
        x.xclient.data.l[3]=2;
    }
    if(!target)return;
    x.xclient.window=target;
    XSendEvent(d,DefaultRootWindow(d),False,SubstructureNotifyMask|SubstructureRedirectMask,&x);
}

static void dispatch(Display *d,const Event *e)
{
    if(e->type==EV_KEY){
        if(e->mods==MOD_CTRL && (e->key==K_F9 || e->key==K_F10)){
            window_action(d,e->key==K_F9);return;
        }
        KeySym s=symbol(e->key);
        if(s){
            mods(d,e->mods,1);press(d,s,1);press(d,s,0);mods(d,e->mods,0);
        }
        return;
    }
    XTestFakeMotionEvent(d,0,e->x,e->y,CurrentTime);
    if(e->type==EV_WHEEL){
        int b=e->delta<0?4:5;
        int count=e->delta>12 || e->delta < -12 ? 12 : e->delta<0 ? -e->delta : e->delta;
        mods(d,e->mods,1);
        for(int i=0;i<count;i++){
            XTestFakeButtonEvent(d,b,1,CurrentTime);
            XTestFakeButtonEvent(d,b,0,CurrentTime);
        }
        mods(d,e->mods,0);
    }else if(e->type==EV_MOUSE_DOWN || e->type==EV_MOUSE_UP){
        mods(d,e->mods,1);
        XTestFakeButtonEvent(d,e->button,e->type==EV_MOUSE_DOWN,CurrentTime);
        mods(d,e->mods,0);
    }
}
int main(void)
{
    Display *d=NULL;
    for(int n=0;!d && n<10;n++){
        d=XOpenDisplay(NULL);
        if(!d)usleep(100000);
    }
    if(!d){fputs("Linux input: cannot open the display\n",stderr);return 1;}
    XSetWindowBackground(d,DefaultRootWindow(d),HMH_X11_BACKGROUND);
    XClearWindow(d,DefaultRootWindow(d));
    XFlush(d);
    /* Preserve packet boundaries on the local SOCK_SEQPACKET socket.
     * Coalesce motion bursts, but always deliver presses and releases in
     * order. A bounded batch keeps pointer traffic from delaying XFlush. */
    for(;;){
        Event e[16];
        int count=0;
        while(count<16){
            ssize_t n=recv(STDIN_FILENO,e+count,sizeof *e,count?MSG_DONTWAIT:0);
            if(n<0 && errno==EINTR)continue;
            if(n!=(ssize_t)sizeof *e)break;
            count++;
        }
        if(!count)break;
        for(int i=0;i<count;i++){
            if(e[i].type==EV_MOUSE_MOVE && i+1<count && e[i+1].type==EV_MOUSE_MOVE)continue;
            dispatch(d,e+i);
        }
        XFlush(d);
    }
    XCloseDisplay(d);
    return 0;
}
