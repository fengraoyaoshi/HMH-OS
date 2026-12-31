/* Use the actual editor, queue, layout and transfer protocol without starting
 * a guest process or touching the host download directory. */
#include "../gui/app_downloads.c"
#include <assert.h>
static void press(int key,int mods) {
    Event e={.type=EV_KEY,.key=key,.mods=mods};
    app_downloads.event(&app_downloads,&e);
}
static void click(Box b) {
    Event e={.type=EV_MOUSE_DOWN,.x=b.x+b.w/2,.y=b.y+b.h/2,.button=1};
    app_downloads.event(&app_downloads,&e);
}
int main(void) {
    unsigned *px=calloc(2560*1440,sizeof(*px));
    assert(px);
    Canvas screen;
    canvas_init(&screen,px,640,480);
    gui_init(&screen);
    wm_open_arg("downloads","https://example.org/tool?code=private");
    assert(!dm.count && dm.edit);
    press(K_ENTER,0);
    assert(dm.count==1 && !strcmp(dm.rows[0].name,"tool"));
    press(K_DOWN,0);
    press(K_ENTER,0);
    assert(dm.rows[0].stage==PAUSED);
    press(K_F2,0);press(K_ENTER,0);
    assert(dm.count==1 && dm.rows[0].stage==QUEUED);
    status_line(dm.rows,"P 131072 524288 300000");
    assert(dm.rows[0].bytes==131072 && dm.rows[0].stage==RUNNING);
    status_line(dm.rows,"W 1 interrupted");
    assert(dm.rows[0].attempt==1 && dm.rows[0].stage==AGAIN);
    status_line(dm.rows,"E 404");
    assert(dm.rows[0].stage==FAILED);
    wm_close_window();
    wm_open("downloads");
    Layout v=layout();
    click(action(&v,0,0));
    assert(dm.rows[0].stage==QUEUED);
    status_line(dm.rows,"D 524288 package-1.tar.gz");
    assert(dm.rows[0].stage==DONE && downloads_generation()==1);
    fill("abc");press(K_HOME,0);press(K_DELETE,0);press('d',0);
    assert(!strcmp(dm.url,"dbc"));
    press('a',MOD_CTRL);press('z',0);
    assert(!strcmp(dm.url,"z"));
    for(int i=0;i<ADDRESS;i++)press('x',0);
    press(K_ENTER,0);
    assert(dm.count==1 && dm.notice==1);
    for(int i=1;i<=CAPACITY;i++){
        char url[80];snprintf(url,sizeof url,"example.org/%d",i);
        fill(url);press(K_ENTER,0);
    }
    assert(dm.count==CAPACITY && dm.notice==3);
    press(K_DOWN,0);
    for(int i=0;i<3;i++){
        int w[]={640,1024,2560},h[]={480,640,1440};
        canvas_init(&screen,px,w[i],h[i]);gui_resize(&screen);
        set_lang(i==1?LANG_ZH:LANG_EN);
        v=layout();
        assert(v.rows>=1 && action(&v,0,0).x>v.x+100 && dm.top==0);
        gui_frame(1000+i*400);
    }
    click(action(&v,0,1));
    assert(dm.count==CAPACITY && dm.confirm==0);
    click(action(&v,0,1));
    assert(dm.count==CAPACITY-1 && dm.rows[0].id==2);
    assert(!installable(dm.rows));
    status_line(dm.rows,"D 2000 xcalc-1.1.2-r0.apk");
    assert(installable(dm.rows));
    control(0);
    assert(!strcmp(wm_active_id(),"apps"));
    assert(!strcmp(wm_launch_arg(),"install:/data/Downloads/xcalc-1.1.2-r0.apk"));
    for(int i=0;i<3;i++){
        int w[]={640,1024,2560},h[]={480,640,1440};
        canvas_init(&screen,px,w[i],h[i]);gui_resize(&screen);
        set_lang(i==1?LANG_ZH:LANG_EN);
        gui_frame(3500+i*400);
    }
    puts("PASS: explicit APK handoff and responsive Apps layout");
    puts("PASS: link editor, queue, pause/retry, size limits, confirm delete and compact layout");
    free(px);
    return 0;
}
