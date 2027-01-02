/* Pinned icons remain available at every size. Wider screens gain a
 * resizable task strip for every inactive client. One layout drives both
 * painting and pointer hits, including during the slide and width spring. */
static Button tasks[MAX_APPS];
static App *task_apps[MAX_APPS];
static int task_count;
/* Reserve one full slot plus a narrow divider before the application pins. */
static int home_span(void) {return TB_APP_W+14;}
static int pinned_width(void) {return home_span()+g_napps*(TB_APP_W+6)-6;}
static int dock_capacity(void)
{
    int room=g_screen.w-pinned_width()-(g_screen.w>=640?240:40);
    return room>0?room:0;
}
static int dock_extra_width(void)
{
    int n=nwindows-(g_active!=NULL),space=dock_capacity();
    if(!n || space<14+n*40) return 0;
    int ideal=n*132+14;
    return ideal>space?space:ideal;
}
static int dock_extension(void)
{
    int span=(int)roundf(dock_span.x);
    if(span<0) return 0;
    return span>dock_capacity()?dock_capacity():span;
}
static int dock_start(void)
{
    return (g_screen.w-pinned_width()-dock_extension())/2;
}
static void layout_taskbar(void)
{
    int x=dock_start(),y=dock_top()+(TASKBAR_H-TB_BTN_H)/2;
    g_home=(Button){.x=x,.y=y,.w=TB_APP_W,.h=TB_BTN_H,.label="Power",.enabled=1};
    x+=home_span();
    g_ntb=task_count=0;
    for(int i=0;i<g_napps;i++) {
        g_tb[g_ntb++]=(Button){.x=x,.y=y,.w=TB_APP_W,.h=TB_BTN_H,
                              .label=g_apps[i]->title,.enabled=1};
        x+=TB_APP_W+6;
    }
    int n=nwindows-(g_active!=NULL),space=dock_extension()-14;
    if(n<=0 || space<40*n) return;
    int slot=space/n;
    x+=8;
    for(int i=nwindows-1;i>=0;i--) {
        App *a=windows[i].app;
        if(a==g_active) continue;
        task_apps[task_count]=a;
        tasks[task_count++]=(Button){.x=x,.y=y+6,.w=slot-5,.h=TB_BTN_H-12,
                                     .label=a->title,.enabled=1};
        x+=slot;
    }
}
/* Downsample the already cached Dock tile. No duplicate icon cache or
 * hidden-window surface is needed to identify a background task. */
static void task_icon(App *a,int x,int y,int side)
{
    int id=0;
    while(id<N_DESK && strcmp(g_desk_items[id].app_id,a->id)) id++;
    if(id==N_DESK || !pinned_icons[id] || pinned_icons[id]->id!=id) {
        disc(&g_screen,x+side/2,y+side/2,side/2,a->icon);
        return;
    }
    const IconCache *cache=pinned_icons[id];
    int s=cache->size;
    for(int j=0;j<side;j++) {
        if((unsigned)(y+j)>=(unsigned)g_screen.h) continue;
        unsigned *row=g_screen.px+(size_t)(y+j)*g_screen.w;
        int y0=(4*j+1)*s/(4*side),y1=(4*j+3)*s/(4*side);
        for(int i=0;i<side;i++) {
            if((unsigned)(x+i)>=(unsigned)g_screen.w) continue;
            int x0=(4*i+1)*s/(4*side),x1=(4*i+3)*s/(4*side);
            unsigned a0=cache->px[y0*s+x0],a1=cache->px[y0*s+x1];
            unsigned b0=cache->px[y1*s+x0],b1=cache->px[y1*s+x1];
            unsigned alpha=((a0>>24)+(a1>>24)+(b0>>24)+(b1>>24)+2)/4;
            unsigned color=half_rgb(half_rgb(a0,a1),half_rgb(b0,b1))&0xffffff;
            row[x+i]=blend(row[x+i],color,alpha);
        }
    }
}
static void draw_tasks(void)
{
    if(!task_count) return;
    int y=tasks[0].y,h=tasks[0].h;
    rect_alpha(&g_screen,tasks[0].x-11,y+4,1,h-8,C_WHITE,134);
    for(int i=0;i<task_count;i++) {
        Button b=tasks[i];
        App *a=task_apps[i];
        int k=window_index(a),mini=k>=0 && windows[k].minimized;
        int hot=ui_button_hit(&b,g_mouse_x,g_mouse_y);
        int cy=y+h/2;
        wm_glass(&g_screen,b.x,y,b.w,h,h/2,hot?0x195480:0x0b2245,hot?140:175,
                 hot?GLASS_ACTION:GLASS_CARD);
        int side=h>=40?28:20;
        int cx=b.w<78?b.x+b.w/2:b.x+side/2+8;
        task_icon(a,cx-side/2,cy-side/2,side);
        int ix=cx+side/2-2,iy=cy+side/2-2;
        disc(&g_screen,ix,iy,6,0x102644);
        if(mini) rect_round(&g_screen,ix-4,iy-1,9,3,1,0xffcf78);
        else disc(&g_screen,ix,iy,3,0x67f2d3);
        if(b.w>=78) {
            int l=b.x+side+14,space=b.w-side-22;
            int width=text_w(a->title,1);
            if(width<space && width>0 && strspn(a->title,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .-")==strlen(a->title))
                shell_text(l+space/2,cy+5,a->title,15,0);
            else text_ellipsis(&g_screen,l,cy-8,space,a->title,C_WHITE,1);
        }
    }
}
static int taskbar_click(int x,int y)
{
    if(!dock_target(y)) return 0;
    layout_taskbar();
    if(ui_button_hit(&g_home,x,y)) {
        g_power_menu=1;
        g_power_sel=-1;
        /* Do not let a second click land on a stale action during reveal. */
        memset(g_pm,0,sizeof g_pm);
        return 1;
    }
    for(int i=0;i<g_ntb;i++) if(ui_button_hit(g_tb+i,x,y)) {
        if(g_active==g_apps[i]) wm_minimize();
        else wm_open(g_apps[i]->id);
        return 1;
    }
    for(int i=0;i<task_count;i++) if(ui_button_hit(tasks+i,x,y)) {
        wm_open(task_apps[i]->id);
        return 1;
    }
    return g_fullscreen;
}
