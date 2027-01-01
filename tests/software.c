/* Tools in the host preview must never spawn an installer, start X or
 * touch a guest volume. Use an in-memory packet and the real event paths. */
#include "../gui/app_software.c"
#include <assert.h>

static void key(int k,int mods)
{
    Event e={.type=EV_KEY,.key=k,.mods=mods};
    event(&app_software,&e);
}
static void click_box(Box b)
{
    Event e={.type=EV_MOUSE_DOWN,.x=b.x+b.w/2,.y=b.y+b.h/2,.button=1};
    event(&app_software,&e);
}
static void simulated_results(void)
{
    FILE *fp=tmpfile();
    assert(fp);
    fputs("..\t1\tblocked\n--root\t2\tblocked\ninvalid\n",fp);
    fputs("libreoffice-writer\t25.2\tWord processor\n",fp);
    for(int i=0;i<60;i++)fprintf(fp,"test-%d\t2.1-r1\tPackage %d\n",i,i);
    rewind(fp);
    read_hits(fp);fclose(fp);
    assert(hits==MAX_HITS);
    assert(!strcmp(hints[0].description,"Word processor"));
}
int main(void)
{
    unsigned *pixels=calloc(2560*1440,sizeof(*pixels));
    assert(pixels);
    Canvas c;
    canvas_init(&c,pixels,640,480);
    gui_init(&c);
    wm_open("apps");
    Layout v=layout();
    assert(st.tab==0 && row_count==FIXED && v.cols==1);
    key(K_ENTER,0);
    assert(!strcmp(st.phase,"volume") && !st.busy);
    st.persistent=1;
    strcpy(entries[0].version,"25.2");
    strcpy(entries[3].version,"1.1");
    click_box(v.tab[1]);
    v=layout();
    assert(row_count==2 && rows[0]==0 && rows[1]==3);
    key(K_DELETE,0);assert(st.confirm==0);
    key(K_ESC,0);assert(st.confirm==-1);
    click_box(v.clean);assert(st.confirm==-3);
    click_box(v.tab[0]);assert(st.confirm==-1);
    key('l',MOD_CTRL);key('x',0);key(K_ENTER,0);
    assert(!strcmp(st.phase,"query"));
    key(K_ESC,0);
    simulated_results();
    key('3',MOD_CTRL);
    for(int j=0;j<4;j++){
        const int widths[]={640,1024,1280,2560},heights[]={480,640,720,1440};
        canvas_init(&c,pixels,widths[j],heights[j]);
        gui_resize(&c);
        set_lang(j&1?LANG_ZH:LANG_EN);
        v=layout();
        assert(st.tab==2 && rows[0]==0 && rows[1]==MAX_ENTRIES+1);
        assert(row_count==MAX_HITS);
        key(K_END,0);v=layout();
        assert(st.selected==rows[row_count-1]);
        Box last=card(v,row_count-1);
        assert(last.y>=v.y && last.y+last.h<=v.clean.y);
        assert(action(v,row_count-1,0).x+action(v,row_count-1,0).w<last.x+last.w);
        key(K_HOME,0);v=layout();
        assert(st.selected==0 && st.top==0);
        key(K_DOWN,0);
        assert(st.selected==rows[v.cols]);
        for(int i=0;i<30;i++)key(K_PGDN,0);
        v=layout();
        assert(st.selected==rows[row_count-1] && st.top>=0);
        gui_frame(500+j*640);
    }
    key('2',MOD_CTRL);v=layout();assert(installed_count==2);
    assert(!strcmp(entries[0].version,"25.2"));
    puts("PASS: package filters, registry mapping, confirmation, paging and four screen sizes");
    free(pixels);
    return 0;
}
