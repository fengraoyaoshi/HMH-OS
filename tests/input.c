/* Feed the Linux report decoder without opening host input devices. */
#define _GNU_SOURCE
#include "gui.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <unistd.h>

static DesktopPrefs prefs={0,0,100,1,0};
DesktopPrefs desktop_preferences(void) {return prefs;}
static int g_fb_w=1024,g_fb_h=768;
static int count,reports,mode;
static Event events[64];
static void gui_log(const char *fmt,...) {(void)fmt;}
static void ptr_map(int *x,int *y) {(void)x;(void)y;}
void gui_set_input(int keyboards,int pointers) {(void)keyboards;(void)pointers;}
void gui_mouse_keys(int on) {mode=on;reports=0;}
void gui_pointer_report(void) {reports++;}
void gui_event(const Event *event)
{
    assert(count<64);
    events[count++]=*event;
}
static int translate_key(int code,int shift)
{
    if(code==KEY_F8) return K_F8;
    if(code==KEY_RIGHT) return K_RIGHT;
    if(code==KEY_ENTER) return K_ENTER;
    if(code==KEY_ESC) return K_ESC;
    return code==KEY_A?(shift?'A':'a'):0;
}
#include "linux_input.inc"

static void feed(int id,int type,int code,int value)
{
    struct input_event ev={.type=type,.code=code,.value=value};
    input_record(inputs+id,&ev,100);
}
static void sync_report(int id) {feed(id,EV_SYN,SYN_REPORT,0);}
int main(void)
{
    input_count=3;
    inputs[0]=(InputNode){.relative=1,.keyboard=1};
    inputs[1]=(InputNode){.absolute=1,.ax={.minimum=100,.maximum=1100},
        .ay={.minimum=-20,.maximum=180}};
    inputs[2]=(InputNode){.keyboard=1};
    pointer_center(1);
    assert(count==1 && events[0].type==EV_MOUSE_MOVE && events[0].x==512 && events[0].y==384);
    feed(1,EV_KEY,BTN_LEFT,1);
    feed(1,EV_ABS,ABS_X,100);
    feed(1,EV_ABS,ABS_Y,180);
    assert(count==1);
    sync_report(1);
    assert(count==3 && events[1].type==EV_MOUSE_MOVE && events[2].type==EV_MOUSE_DOWN);
    assert(events[2].x==0 && events[2].y==767);
    feed(0,EV_REL,REL_X,31);feed(0,EV_REL,REL_Y,-7);
    feed(0,EV_KEY,BTN_LEFT,1);sync_report(0);
    assert(count==4 && events[3].x==31 && events[3].y==760);
    feed(1,EV_KEY,BTN_LEFT,0);sync_report(1);assert(count==4);
    feed(0,EV_SYN,SYN_DROPPED,0);
    feed(0,EV_REL,REL_X,500);sync_report(0);
    assert(count==5 && events[4].type==EV_MOUSE_UP && ptr_x==31);
    feed(0,EV_KEY,KEY_LEFTSHIFT,1);
    feed(2,EV_KEY,KEY_RIGHTSHIFT,1);
    feed(0,EV_KEY,KEY_LEFTSHIFT,0);
    feed(2,EV_KEY,KEY_A,1);
    assert(events[5].key=='A');
    feed(2,EV_KEY,KEY_RIGHTSHIFT,0);
    feed(0,EV_KEY,KEY_F8,1);feed(0,EV_KEY,KEY_F8,2);
    assert(mode && ptr_x==512 && ptr_y==384);
    feed(2,EV_KEY,KEY_RIGHT,1);assert(ptr_x==536 && !reports);
    feed(0,EV_REL,REL_X,-24);sync_report(0);
    assert(ptr_x==512 && reports==1);
    feed(0,EV_KEY,KEY_ENTER,1);
    assert(events[count-2].type==EV_MOUSE_DOWN && events[count-1].type==EV_MOUSE_UP);
    feed(2,EV_KEY,KEY_ESC,1);assert(!mode);
    prefs.speed=50;
    feed(0,EV_REL,REL_X,1);sync_report(0);assert(ptr_x==512);
    feed(0,EV_REL,REL_X,1);sync_report(0);assert(ptr_x==513);
    feed(0,EV_REL,REL_X,-2);sync_report(0);assert(ptr_x==512);
    prefs.speed=200;prefs.reverse=1;
    feed(0,EV_REL,REL_X,10);feed(0,EV_REL,REL_WHEEL,1);sync_report(0);
    assert(ptr_x==532 && events[count-1].delta==1);
    feed(1,EV_ABS,ABS_X,1100);sync_report(1);assert(ptr_x==1023);
    prefs.speed=100;
    pointer_center(99);
    /* Deliver an actual poll batch, then simulate a disconnected device.
     * Do not scan the test host's /dev/input during this test. */
    int pipefd[2];assert(!pipe(pipefd));inputs[0].fd=pipefd[0];
    int before=count;
    struct input_event burst[]={
        {.type=EV_REL,.code=REL_Y,.value=-11},{.type=EV_SYN,.code=SYN_REPORT},
        {.type=EV_REL,.code=REL_Y,.value=-29},{.type=EV_SYN,.code=SYN_REPORT},
        {.type=EV_KEY,.code=BTN_LEFT,.value=1},{.type=EV_SYN,.code=SYN_REPORT}};
    assert(write(pipefd[1],burst,sizeof burst)==sizeof burst);
    struct pollfd fd={.fd=pipefd[0],.events=POLLIN};
    assert(poll(&fd,1,100)==1);
    input_dispatch(&fd,1,100);
    assert(events[count-1].type==EV_MOUSE_DOWN && events[count-1].y==344);
    assert(count==before+2 && events[before].type==EV_MOUSE_MOVE && events[before].y==344);
    close(pipefd[1]);
    assert(!input_read(&inputs[0],101));close(pipefd[0]);
    puts("PASS: initial cursor, mixed input, report order, modifiers, dropped events, F8 and poll");
}
