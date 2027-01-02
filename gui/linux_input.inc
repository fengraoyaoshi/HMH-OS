/* One evdev stream per event node. A PS/2 controller can expose a
 * non-functional mouse before a USB receiver has even enumerated. */
#include <sys/stat.h>
#define INPUT_LIMIT 16
typedef struct {
    int fd,keyboard,relative,absolute,touch,dropped;
    dev_t device;
    struct input_absinfo ax,ay;
    int abs_changed,dx,dy,wheel;
    int rem_x,rem_y,last_speed;
    int batch,pending_move;
    unsigned modifiers,buttons,next_buttons;
} InputNode;
static InputNode inputs[INPUT_LIMIT];
static int input_count,ptr_x,ptr_y,mouse_keys;

static int has_cap(int fd,int type,int code)
{
    unsigned char bits[(KEY_MAX+8)/8]={0};
    return ioctl(fd,EVIOCGBIT(type,sizeof bits),bits)>=0 && (bits[code/8] & (1u<<(code%8)));
}
static int read_axis(int fd,int axis,struct input_absinfo *out)
{
    return ioctl(fd,EVIOCGABS(axis),out)==0 && out->maximum>out->minimum;
}
static int axis_position(const struct input_absinfo *a,int size)
{
    int64_t range=(int64_t)a->maximum-a->minimum;
    int64_t offset=(int64_t)a->value-a->minimum;
    if(offset<=0 || range<=0 || size<2) return 0;
    if(offset>=range) return size-1;
    return (int)(offset*(size-1)/range);
}
static int pointer_limit(int64_t pos,int size)
{
    if(pos<0 || size<1) return 0;
    return pos>=size?size-1:(int)pos;
}
static void input_status(void)
{
    int keyboards=0,pointers=0;
    for(int i=0;i<input_count;i++) {
        keyboards+=inputs[i].keyboard;
        pointers+=inputs[i].relative || inputs[i].absolute;
    }
    gui_set_input(keyboards,pointers);
    gui_log("gui: input keyboards=%d pointers=%d nodes=%d\n",keyboards,pointers,input_count);
}
static void find_inputs(void)
{
    static int reported;
    DIR *dir=opendir("/dev/input");
    if(!dir) {
        if(!reported) {input_status();reported=1;}
        return;
    }
    struct dirent *entry;
    int initial=input_count;
    while(input_count<INPUT_LIMIT && (entry=readdir(dir))) {
        if(strncmp(entry->d_name,"event",5)) continue;
        struct stat st;
        if(fstatat(dirfd(dir),entry->d_name,&st,AT_SYMLINK_NOFOLLOW)<0 || !S_ISCHR(st.st_mode)) continue;
        int known=0;
        for(int j=0;j<input_count;j++) if(inputs[j].device==st.st_rdev) known=1;
        if(known) continue;
        int fd=openat(dirfd(dir),entry->d_name,O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        if(fd<0) continue;
        InputNode n={.fd=fd,.device=st.st_rdev};
        n.keyboard=has_cap(fd,EV_KEY,KEY_A) && has_cap(fd,EV_KEY,KEY_SPACE);
        n.relative=has_cap(fd,EV_REL,REL_X) && has_cap(fd,EV_REL,REL_Y);
        int left=has_cap(fd,EV_KEY,BTN_LEFT);
        n.touch=!left && has_cap(fd,EV_KEY,BTN_TOUCH) && !has_cap(fd,EV_KEY,BTN_TOOL_PEN);
        n.absolute=(left || n.touch) && read_axis(fd,ABS_X,&n.ax) && read_axis(fd,ABS_Y,&n.ay);
        if(!n.keyboard && !n.relative && !n.absolute && !left) {close(fd);continue;}
        inputs[input_count++]=n;
        gui_log("gui: attached %s keyboard=%d rel=%d abs=%d left=%d\n",
                entry->d_name,n.keyboard,n.relative,n.absolute,left);
    }
    closedir(dir);
    if(input_count!=initial || !reported) input_status();
    reported=1;
}
static unsigned modifier_bit(int code)
{
    switch(code) {
    case KEY_LEFTSHIFT:return 1;
    case KEY_RIGHTSHIFT:return 2;
    case KEY_LEFTCTRL:return 4;
    case KEY_RIGHTCTRL:return 8;
    case KEY_LEFTALT:return 16;
    case KEY_RIGHTALT:return 32;
    default:return 0;
    }
}
static int input_mods(void)
{
    unsigned bits=0;
    for(int j=0;j<input_count;j++) bits|=inputs[j].modifiers;
    return ((bits&3)?MOD_SHIFT:0) | ((bits&12)?MOD_CTRL:0) | ((bits&48)?MOD_ALT:0);
}
static void pointer_event(int type,int button,int wheel,unsigned now)
{
    Event e={.now_ms=now,.x=ptr_x,.y=ptr_y,.type=type,.button=button,.delta=wheel,.mods=input_mods()};
    ptr_map(&e.x,&e.y);
    gui_event(&e);
}
static void pointer_center(unsigned now)
{
    ptr_x=g_fb_w/2;ptr_y=g_fb_h/2;
    pointer_event(EV_MOUSE_MOVE,0,0,now);
}
static void commit_buttons(InputNode *n,unsigned now)
{
    unsigned other=0;
    for(int j=0;j<input_count;j++) if(inputs+j!=n) other|=inputs[j].buttons;
    unsigned changes=(n->buttons^n->next_buttons)&~other;
    n->buttons=n->next_buttons;
    for(int i=0;i<3;i++) if(changes&(1u<<i))
        pointer_event((n->buttons&(1u<<i))?EV_MOUSE_DOWN:EV_MOUSE_UP,i+1,0,now);
}
static void input_key(InputNode *n,int code,int value,unsigned now)
{
    unsigned mod=modifier_bit(code);
    if(mod) {
        if(value) n->modifiers|=mod;
        else n->modifiers&=~mod;
        return;
    }
    if(!value || (value==2 && (code==KEY_F11 || code==KEY_F8))) return;
    int mods=input_mods(),k=translate_key(code,mods&MOD_SHIFT);
    if(!k) return;
    if(k==K_F8 || (mouse_keys && k==K_ESC)) {
        mouse_keys=!mouse_keys;
        gui_mouse_keys(mouse_keys);
        if(mouse_keys) pointer_center(now);
        return;
    }
    if(mouse_keys) {
        int step=(mods&MOD_SHIFT)?2:24;
        if(k==K_ENTER) {
            if(value==1) {
                pointer_event(EV_MOUSE_DOWN,1,0,now);
                pointer_event(EV_MOUSE_UP,1,0,now);
            }
            return;
        }
        if(k==K_LEFT || k==K_RIGHT || k==K_UP || k==K_DOWN) {
            ptr_x=pointer_limit(ptr_x+step*((k==K_RIGHT)-(k==K_LEFT)),g_fb_w);
            ptr_y=pointer_limit(ptr_y+step*((k==K_DOWN)-(k==K_UP)),g_fb_h);
            pointer_event(EV_MOUSE_MOVE,0,0,now);
            return;
        }
    }
    Event key={.type=EV_KEY,.now_ms=now,.key=k,.mods=mods};
    gui_event(&key);
}
/* Keep fractional motion per device so 1-count reports from a high
 * polling-rate mouse still add up. Tablet coordinates are never scaled. */
static int scale_axis(int delta,int percent,int *remainder)
{
    int scaled=delta*percent+*remainder;
    *remainder=scaled%100;
    return scaled/100;
}
static void flush_motion(InputNode *n,unsigned now)
{
    if(n->pending_move) pointer_event(EV_MOUSE_MOVE,0,0,now);
    n->pending_move=0;
}
/* A report may put BTN_LEFT before X/Y. Dispatch its final position first
 * so a click and the visible pointer always use the same coordinates. */
static void input_report(InputNode *n,unsigned now)
{
    if(mouse_keys && (n->abs_changed || n->dx || n->dy || n->wheel || n->buttons!=n->next_buttons))
        gui_pointer_report();
    DesktopPrefs pref=desktop_preferences();
    int ox=ptr_x,oy=ptr_y;
    if(n->last_speed!=pref.speed || n->abs_changed) {
        n->rem_x=n->rem_y=0;
        n->last_speed=pref.speed;
    }
    if(n->abs_changed) {
        ptr_x=axis_position(&n->ax,g_fb_w);
        ptr_y=axis_position(&n->ay,g_fb_h);
    } else {
        ptr_x=pointer_limit((int64_t)ptr_x+scale_axis(n->dx,pref.speed,&n->rem_x),g_fb_w);
        ptr_y=pointer_limit((int64_t)ptr_y+scale_axis(n->dy,pref.speed,&n->rem_y),g_fb_h);
        if((!ptr_x && n->rem_x<0) || (ptr_x==g_fb_w-1 && n->rem_x>0)) n->rem_x=0;
        if((!ptr_y && n->rem_y<0) || (ptr_y==g_fb_h-1 && n->rem_y>0)) n->rem_y=0;
    }
    if(ptr_x!=ox || ptr_y!=oy) n->pending_move=1;
    if(!n->batch || n->wheel || n->buttons!=n->next_buttons) flush_motion(n,now);
    if(n->wheel) pointer_event(EV_WHEEL,0,pref.reverse?n->wheel:-n->wheel,now);
    commit_buttons(n,now);
    n->abs_changed=n->dx=n->dy=n->wheel=0;
}
static int add_delta(int value,int delta,int limit)
{
    int64_t sum=(int64_t)value+delta;
    return sum>limit?limit:sum < -limit?-limit:(int)sum;
}
static void input_record(InputNode *n,const struct input_event *ev,unsigned now)
{
    int type=ev->type,code=ev->code,v=ev->value;
    if(type==EV_SYN && code==SYN_DROPPED) {
        flush_motion(n,now);
        n->rem_x=n->rem_y=0;
        n->dropped=1;
        n->modifiers=n->next_buttons=0;
        n->abs_changed=n->dx=n->dy=n->wheel=0;
        commit_buttons(n,now);
        return;
    }
    if(n->dropped) {
        if(type==EV_SYN && code==SYN_REPORT) {
            n->dropped=0;
            if(n->absolute) {
                read_axis(n->fd,ABS_X,&n->ax);read_axis(n->fd,ABS_Y,&n->ay);
            }
        }
        return;
    }
    if(type==EV_SYN && code==SYN_REPORT) input_report(n,now);
    else if(type==EV_KEY) {
        unsigned bit=(code==BTN_LEFT || (n->touch && code==BTN_TOUCH))?1u:code==BTN_MIDDLE?2u:code==BTN_RIGHT?4u:0;
        if(bit) {
            if(v) n->next_buttons|=bit;
            else n->next_buttons&=~bit;
        } else if(n->keyboard) {flush_motion(n,now);input_key(n,code,v,now);}
    } else if(type==EV_ABS && n->absolute) {
        if(code==ABS_X) {n->ax.value=v;n->abs_changed=1;}
        if(code==ABS_Y) {n->ay.value=v;n->abs_changed=1;}
    } else if(type==EV_REL) {
        if(code==REL_X) n->dx=add_delta(n->dx,v,65536);
        if(code==REL_Y) n->dy=add_delta(n->dy,v,65536);
        if(code==REL_WHEEL) n->wheel=add_delta(n->wheel,v,120);
    }
}
static int input_read(InputNode *n,unsigned now)
{
    struct input_event batch[32];
    for(int pass=0;pass<8;pass++) {
        ssize_t bytes=read(n->fd,batch,sizeof batch);
        if(bytes<0) return errno==EAGAIN || errno==EINTR;
        if(!bytes || (size_t)bytes%sizeof *batch) return 0;
        /* Collapse adjacent motion within one read. Preserve the final
         * coordinate at each keyboard, button and scroll boundary. */
        n->batch=1;
        for(size_t j=0;j<(size_t)bytes/sizeof *batch;j++) input_record(n,batch+j,now);
        flush_motion(n,now);
        n->batch=0;
        if((size_t)bytes<sizeof batch) break;
    }
    return 1;
}
static void input_dispatch(struct pollfd *pfd,int count,unsigned now)
{
    int detached=0;
    for(int i=0;i<count;i++) {
        InputNode *n=inputs+i;
        short flags=pfd[i].revents;
        if((flags&(POLLHUP|POLLERR|POLLNVAL)) || ((flags&POLLIN) && !input_read(n,now))) {
            n->modifiers=n->next_buttons=0;
            commit_buttons(n,now);
            close(n->fd);
            n->fd=-1;detached=1;
        }
    }
    if(detached) {
        int out=0;
        for(int i=0;i<input_count;i++) if(inputs[i].fd>=0) inputs[out++]=inputs[i];
        input_count=out;
        input_status();
        find_inputs();
    }
}
