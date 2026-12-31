/* This optional helper runs inside the Alpine root as the desktop user.
 * It accepts fixed-size GUI events, never text commands. */
#include "gui.h"
#include <unistd.h>
#include <X11/Xlib.h>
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
int main(void)
{
    Display *d=XOpenDisplay(NULL);
    if(!d)return 1;
    Event e;
    while(fread(&e,sizeof e,1,stdin)==1){
        if(e.type==EV_KEY){
            KeySym s=symbol(e.key);
            if(!s)continue;
            mods(d,e.mods,1);press(d,s,1);press(d,s,0);mods(d,e.mods,0);
        }else{
            XTestFakeMotionEvent(d,0,e.x,e.y,CurrentTime);
            if(e.type==EV_WHEEL){
                int b=e.delta<0?4:5;
                mods(d,e.mods,1);
                XTestFakeButtonEvent(d,b,1,CurrentTime);
                XTestFakeButtonEvent(d,b,0,CurrentTime);
                mods(d,e.mods,0);
            }else if(e.type==EV_MOUSE_DOWN || e.type==EV_MOUSE_UP){
                mods(d,e.mods,1);
                XTestFakeButtonEvent(d,e.button,e.type==EV_MOUSE_DOWN,CurrentTime);
                mods(d,e.mods,0);
            }
        }
        XFlush(d);
    }
    XCloseDisplay(d);
    return 0;
}
