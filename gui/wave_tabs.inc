/* Only the active tab owns a DOM, script context, images and player.
 * Dormant tabs keep their location stack and an optional seek bookmark.
 * Page scripts, unsent forms and in-memory DOM mutations are not saved. */
static void tab_save(WaveUI *u)
{
    WTab *t=&u->tabs[u->tab];
    t->pos=u->pos;t->count=u->count;t->zoom=u->zoom;
    t->visits[t->pos].scroll=u->loading?w_max(0,u->restore_scroll):u->scroll;
    snprintf(t->title,sizeof t->title,"%s",u->doc.title);
    if(u->playing>=0 && (u->tracks&WT_SEEK) && !u->finished && !u->failed &&
       u->time_ms>=200 && u->time_ms+150<u->duration_ms) {
        const WAsset *asset=&u->doc.assets[u->playing];
        if(asset->src) {
            snprintf(t->media,sizeof t->media,"%s",asset->src);
            t->resume=u->time_ms;
        }
    }
}
static void tab_open(WaveUI *u,int i)
{
    WTab *t=&u->tabs[i];
    u->tab=i;u->history=t->visits;
    u->pos=t->pos;u->count=t->count;u->zoom=t->zoom;
    const Visit *active=t->visits+t->pos;
    load_page(u,active->url,active->scroll,2);
}
static void tab_select(WaveUI *u,int i)
{
    if(i==u->tab || i<0 || i>=u->ntabs) return;
    tab_save(u);
    tab_open(u,i);
}
static void tab_add(WaveUI *u,const char *url,int focus)
{
    if(u->ntabs==W_TABS) {
        message(u,lang()==LANG_ZH?"最多打开 8 个标签页":"You can open up to eight tabs");
        return;
    }
    if(!wave_origin(url)) {message(u,"Blocked or unsupported address");return;}
    Visit *v=calloc(W_HISTORY,sizeof *v);
    if(!v) {message(u,"Not enough memory for another tab");return;}
    snprintf(v->url,sizeof v->url,"%s",url);
    int i=u->ntabs++;
    u->tabs[i]=(WTab){.visits=v,.count=1,.zoom=100};
    if(focus) {tab_select(u,i);edit_address(u);}
    else message(u,lang()==LANG_ZH?"链接已在新标签页中打开":"Link saved in a new tab");
    wm_invalidate();
}
static void tab_close(WaveUI *u,int i)
{
    if(i<0 || i>=u->ntabs) return;
    if(u->ntabs==1) {wm_close_window();return;}
    free(u->tabs[i].visits);
    u->ntabs--;
    memmove(u->tabs+i,u->tabs+i+1,(size_t)(u->ntabs-i)*sizeof(WTab));
    memset(u->tabs+u->ntabs,0,sizeof(WTab));
    if(i==u->tab) tab_open(u,w_min(i,u->ntabs-1));
    else if(i<u->tab) u->tab--;
    wm_invalidate();
}
static void tab_click(WaveUI *u,int x,int y)
{
    WTabMenu m=wave_tab_menu(u);
    u->menu=0;wm_invalidate();
    if(y<m.y || x<m.x || x>=m.x+m.width) return;
    int row=(y-m.y)/m.row;
    if(row<u->ntabs) {
        if(x>=m.x+m.width-40) tab_close(u,row);
        else tab_select(u,row);
    } else if(row==u->ntabs) tab_add(u,"wave:home",1);
}
