/* Keep the RAM canvas coherent for cursor, Dock and transition updates.
 * Bounds are half-open and in logical screen coordinates. */
static GuiDamage combine_damage(GuiDamage a,GuiDamage b)
{
    if(a.w<=0 || a.h<=0) return b;
    if(b.w<=0 || b.h<=0) return a;
    int x=a.x<b.x?a.x:b.x,y=a.y<b.y?a.y:b.y;
    int right=a.x+a.w>b.x+b.w?a.x+a.w:b.x+b.w;
    int bottom=a.y+a.h>b.y+b.h?a.y+a.h:b.y+b.h;
    return (GuiDamage){x,y,right-x,bottom-y};
}
static GuiDamage cursor_bounds(void)
{
    return (GuiDamage){saved_x,saved_y,saved_w,saved_h};
}
static void erase_cursor(void)
{
    for(int i=0;i<saved_h;i++)
        memcpy(g_screen.px+(size_t)(saved_y+i)*g_screen.w+saved_x,under_cursor[i],saved_w*4);
}
static void capture_dock(void)
{
    dock_rows=0;
    if(g_screen.h<TASKBAR_H+64) return;
    int rows=TASKBAR_H+64;
    size_t bytes=(size_t)rows*g_screen.w*4;
    if(!dock_base) dock_base=malloc(bytes);
    if(dock_base) {
        dock_rows=rows;
        memcpy(dock_base,g_screen.px+(size_t)(g_screen.h-rows)*g_screen.w,bytes);
    }
}
static void restore_dock(void)
{
    size_t count=(size_t)dock_rows*g_screen.w;
    memcpy(g_screen.px+(size_t)(g_screen.h-dock_rows)*g_screen.w,dock_base,count*4);
}
/* Track the actual silhouette and tooltip. The two corner controls are
 * stationary unless the Dock is sliding or the power target changes. */
static GuiDamage dock_footprint(void)
{
    int top=g_screen.h-TASKBAR_H-46,left=dock_start()-24;
    for(int i=0;i<g_ntb;i++) {
        int margin=text_w(g_apps[i]->title,1)/2+22;
        int l=g_tb[i].x+g_tb[i].w/2-margin;
        int r=g_screen.w-(g_tb[i].x+g_tb[i].w/2+margin);
        if(l<left) left=l;
        if(r<left) left=r;
    }
    if(left<0) left=0;
    if(top<0) top=0;
    return (GuiDamage){left,top,g_screen.w-left*2,g_screen.h-top};
}
static GuiDamage old_dock;
static void paint_dock(void)
{
    draw_taskbar();
    old_dock=dock_footprint();
}
/* Static layers below the transition were composed on the first frame.
 * Restore only the previous footprint, snapshot the next one, then draw
 * the Dock and cursor in their ordinary stacking order. */
static int composite_transition(void)
{
    GuiDamage before=transition_prev,mouse=cursor_bounds();
    erase_cursor();
    for(int j=0;j<before.h;j++)
        memcpy(g_screen.px+(size_t)(before.y+j)*g_screen.w+before.x,
               transition_under+(size_t)j*before.w,(size_t)before.w*4);
    restore_dock();
    transition_prev=motion_blit();
    GuiDamage band=old_dock;
    paint_dock();
    draw_cursor();
    damage[0]=combine_damage(before,transition_prev);
    if(mouse.x<160 || g_mouse_x<160) band=(GuiDamage){0,g_screen.h-dock_rows,g_screen.w,dock_rows};
    damage[1]=combine_damage(combine_damage(band,old_dock),combine_damage(mouse,cursor_bounds()));
    damaged=damage[0].w?3:1;
    if(damaged==1) damage[0]=damage[1];
    g_dirty=next_frame;
    return 1;
}
/* A hover can animate more than one cell when the pointer quickly
 * reverses. Include each unsettled spring and both ends of every move.
 * Keep ordinary composition whenever a glass window could overlap. */
static int composite_icons(unsigned now)
{
    if(!g_wall || menu_lift.x || menu_lift.v || dock_wave.x || dock_wave.v || dock_span.v ||
       g_mouse_y>=g_screen.h-TASKBAR_H-10 || g_mouse_down) return 0;
    for(int i=0;i<g_ntb;i++) if(dock_lift[i].x || dock_lift[i].v) return 0;
    GuiDamage b={0};
    for(int i=0;i<N_DESK;i++) {
        if(!(desk_pending&(1u<<i)) && !desk_lift[i].v && !desk_lift[i].x && i!=g_desk_hover) continue;
        int x,y,w,h;
        desk_cell(i,&x,&y,&w,&h);
        b=combine_damage(b,(GuiDamage){x-18,y-20,w+36,h+44});
    }
    if(!b.w || b.x<0 || b.y<0 || b.x+b.w>g_screen.w ||
       b.y+b.h>g_screen.h-dock_rows || b.y+b.h>=g_screen.h-TASKBAR_H-12) return 0;
    for(int i=0;i<nwindows;i++) {
        Window *p=windows+i;
        if(!visible_window(i)) continue;
        if(p->large || (b.x<p->x+p->w+14 && b.x+b.w>p->x-14 &&
                       b.y<p->y+p->h+14 && b.y+b.h>p->y-14)) return 0;
    }
    GuiDamage before=cursor_bounds();
    erase_cursor();
    motion_step(now);
    for(int y=b.y;y<b.y+b.h;y++) wall_row(g_screen.px+(size_t)y*g_screen.w,y,b.x,b.x+b.w);
    canvas_clip(&g_screen,b.x,b.y,b.w,b.h);
    draw_desktop_icons();
    canvas_clip_reset(&g_screen);
    draw_cursor();
    damage[0]=b;
    damage[1]=combine_damage(before,cursor_bounds());
    damaged=3;
    desk_pending=pending_pointer=0;
    return 1;
}
