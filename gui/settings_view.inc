/* Settings uses the existing proportional font cache and local coordinates. */
static int smaller(int x,int y) {return x<y?x:y;}
static int larger(int x,int y) {return x>y?x:y;}
static unsigned tint(unsigned a,unsigned b,int k)
{
    int n=255-k;
    return RGB((((a>>16)&255)*n+((b>>16)&255)*k)/255,
               (((a>>8)&255)*n+((b>>8)&255)*k)/255,
               ((a&255)*n+(b&255)*k)/255);
}
static unsigned dim(void) {return tint(theme.text,theme.panel,48);}
static unsigned edge_color(void) {return tint(theme.panel,theme.text,55);}
static void label_at(Canvas *c,int x,int cy,int w,const char *str,unsigned col,int sz,int bold,int align)
{
    if(!str || w<1) return;
    const char *t=tr(str);
    int flags=bold?W_BOLD:0;
    int tw=ui_measure(t,sz,flags);
    if(tw>w && sz>13) {sz-=2;tw=ui_measure(t,sz,flags);}
    char shortened[256];
    if(tw>w && *t) {
        int pos=0,total=ui_measure("...",sz,flags);
        const char *p=t;
        while(*p && pos<249) {
            int step=ui_advance(ui_codepoint(&p),sz,flags);
            if(total+step>w || p-t>249) break;
            total+=step;
            pos=(int)(p-t);
        }
        memcpy(shortened,t,(size_t)pos);
        memcpy(shortened+pos,"...",4);
        t=shortened;
        tw=total;
    }
    int offset=align==1?(w-tw)/2:align==2?w-tw:0;
    if(offset<0) offset=0;
    ui_label(c,x+offset,cy-sz/2,w-offset,t,col,sz,flags);
}
static void tile_fill(Canvas *c,int x,int y,int w,int h,int r,unsigned bg,unsigned rim)
{
    if(w<4 || h<4) return;
    rect_round(c,x,y,w,h,r,rim);
    rect_round(c,x+1,y+1,w-2,h-2,r-1,bg);
}
static void dot(Canvas *c,int x,int y,int r,unsigned ink)
{
    rect_round(c,x-r,y-r,2*r+1,2*r+1,r,ink);
}
static void check_mark(Canvas *c,int x,int y,unsigned ink)
{
    for(int i=0;i<2;i++) {
        line(c,x-4,y+i,x-1,y+3+i,ink);
        line(c,x-1,y+3+i,x+5,y-4+i,ink);
    }
}
static void category_icon(Canvas *c,int id,int x,int y,int size)
{
    static const unsigned palette[]={0x607596,0x9862ef,0x347ce5,0x16a780,0x278cef,0xe68731,0x008c9f,0x6276df,0xec5575};
    unsigned b=palette[id],fg=0xffffff;
    int l=x-size/2,t=y-size/2;
    tile_fill(c,l,t,size,size,size/3,b,tint(b,fg,74));
    hline(c,l+size/3,t+1,size/3,tint(b,fg,63));
    if(size<18) {dot(c,x,y,2,fg);return;}
    switch(id) {
    case CAT_SYSTEM:
        rect_round(c,x-5,y-5,11,11,3,fg);
        rect_round(c,x-3,y-3,7,7,2,b);
        for(int i=-3;i<=3;i+=3) {
            vline(c,x+i,y-7,3,fg);vline(c,x+i,y+5,3,fg);
            hline(c,x-7,y+i,3,fg);hline(c,x+5,y+i,3,fg);
        }
        break;
    case CAT_APPEARANCE:
        dot(c,x,y,7,fg);dot(c,x,y,5,b);
        for(int j=-5;j<=5;j++) hline(c,x,y+j,1+(int)sqrtf(25-j*j),fg);
        break;
    case CAT_DISPLAY:
        rect_round(c,x-7,y-6,15,10,2,fg);rect(c,x-5,y-4,11,6,b);
        rect(c,x-1,y+4,3,2,fg);hline(c,x-4,y+6,9,fg);break;
    case CAT_NETWORK:
        line(c,x,y-5,x-5,y+4,fg);line(c,x,y-5,x+5,y+4,fg);
        hline(c,x-5,y+4,11,fg);
        dot(c,x,y-5,2,fg);dot(c,x-5,y+4,2,fg);dot(c,x+5,y+4,2,fg);break;
    case CAT_WIFI:
        for(int i=-7;i<=7;i++) {
            vline(c,x+i,y-6+i*i/14,2,fg);
            if(abs(i)<=4) vline(c,x+i,y-2+i*i/9,2,fg);
        }
        dot(c,x,y+4,2,fg);break;
    case CAT_STORAGE:
        for(int i=-5;i<=5;i+=5) {
            rect_round(c,x-6,y+i-1,13,4,2,fg);px(c,x+3,y+i,b);
        } break;
    case CAT_POINTER:
        rect_round(c,x-5,y-7,11,15,5,fg);
        rect_round(c,x-3,y-5,7,11,3,b);
        rect_round(c,x-1,y-4,3,5,1,fg);
        break;
    case CAT_ABOUT:
        dot(c,x,y-5,1,fg);rect(c,x-1,y-1,3,8,fg);
        hline(c,x-3,y-1,4,fg);hline(c,x-3,y+6,7,fg);break;
    default:
        dot(c,x,y,7,fg);dot(c,x,y,6,b);
        for(int i=-6;i<=6;i++) {
            int off=(int)(.5f*sqrtf(36-i*i));
            px(c,x-off,y+i,fg);px(c,x+off,y+i,fg);
        }
        hline(c,x-6,y,13,fg);break;
    }
}
/* Show the current wallpaper. Bound each scanline before touching pixels. */
static void landscape(Canvas *c,int x,int y,int w,int h,int r,int light)
{
    if(w<10 || h<10) return;
    int ax=c->ox+x,ay=c->oy+y;
    r=smaller(r,smaller(w,h)/2);
    for(int j=0;j<h;j++) {
        int sy=ay+j;
        if(sy<c->cy0 || sy>=c->cy1) continue;
        int edge=smaller(j,h-j-1);
        int d=edge>=r?0:r-(int)sqrtf(r*r-(r-edge)*(r-edge));
        int left=larger(c->cx0-ax,d),right=smaller(w-d,c->cx1-ax);
        unsigned *row=c->px+(size_t)sy*c->w;
        int v=j*1024/h;
        for(int i=left;i<right;i++) {
            int t=i*1024/w;
            unsigned p=wm_wall_sample(t,v,0);
            if(light<0) p=tint(p,0x070e37,larger(0,197-t/3));
            if(light>0) p=tint(p,0xe1faff,70);
            if(!j || i==d || i==w-1-d) p=tint(p,0xffffff,55);
            row[ax+i]=p;
        }
    }
}
static float press_pulse(const Settings *s)
{
    unsigned elapsed=wm_frame_ms()-s->picked;
    if(!s->pulsing || elapsed>=220) return 0;
    float k=elapsed/220.f;
    return sinf(3.141593f*k)*(1-k);
}
static float ease_at(const Settings *s,unsigned now)
{
    unsigned elapsed=now-s->transition;
    if(!s->sliding || elapsed>=205) return 1;
    float k=1-elapsed/205.f;
    return 1-k*k*k;
}
/* Closed-form damped spring in row units. Reversals inherit the current
 * velocity, with travel bounded at the first and last row. */
enum { SLIDE_MS=390, RELEASE_MS=380 };
static float selection_position(const Settings *s,unsigned now,float *velocity)
{
    unsigned elapsed=now-s->transition;
    if(!s->sliding || elapsed>=SLIDE_MS) { *velocity=0; return s->cat; }
    float t=elapsed*.001f;
    float d=s->row_from-s->cat,a=(s->row_velocity+18*d)/14;
    float decay=expf(-18*t),co=cosf(14*t),si=sinf(14*t);
    float offset=decay*(d*co+a*si);
    *velocity=14*decay*(a*co-d*si)-18*offset;
    return fmaxf(-.05f,fminf(CAT_COUNT-1+.05f,s->cat+offset));
}
static GlassFlow released(const Settings *s,int w)
{
    unsigned age=wm_frame_ms()-s->picked;
    if(!s->pulsing || age>=RELEASE_MS) return (GlassFlow){0};
    float t=(float)age/RELEASE_MS;
    float power=sinf(t*3.141593f);
    return (GlassFlow){w*(1.30f*t-.15f),w*.36f,power,5*power};
}
static int hover_id(const Ui *u,const Settings *s,int x,int y)
{
    int i=row_hit(u,x,y);
    if(i>=0) return i+1;
    switch(s->cat) {
    case CAT_POINTER:
        i=button_index(u->pointer,8,x,y);if(i>=0) return 150+i;
        break;
    case CAT_SYSTEM:
        i=button_index(u->quick,3,x,y);if(i>=0) return 170+i;
        break;
    case CAT_DISPLAY:
        i=disp_tile_hit(u,x,y);if(i>=0) return 20+i;
        i=disp_hz_hit(u,x,y);if(i>=0) return 30+i;
        break;
    case CAT_APPEARANCE:
        if(ui_button_hit(&u->dark_btn,x,y)) return 40;
        if(ui_button_hit(&u->light_btn,x,y)) return 41;
        i=swatch_hit(u,x,y);if(i>=0)return 50+i;
        break;
    case CAT_LANGUAGE:
        i=lang_hit(u,x,y);if(i>=0)return 60+i;
        break;
    case CAT_WIFI:
        if(ui_button_hit(&u->wifi_scan_btn,x,y))return 70;
        if(ui_button_hit(&u->wifi_disc_btn,x,y))return 71;
        if(ui_button_hit(&u->wifi_conn_btn,x,y))return 72;
        if(ui_button_hit(&u->wifi_show_btn,x,y))return 73;
        i=wifi_row_hit(u,s,x,y);if(i>=0)return 80+i;
        break;
    case CAT_ABOUT:return ui_button_hit(&u->reboot_btn,x,y)?90:0;
    }
    return 0;
}
static void navigation(Canvas *c,const Ui *u,Settings *s)
{
    int side=u->side_w,tall=u->row_y>70,rh=u->row_h;
    int pitch=rh+u->row_gap,x=u->row_x,w=u->row_w;
    unsigned top=s->light?0xf1faff:0x071331;
    unsigned bottom=s->light?0xd7dcff:0x111938;
    wm_glass(c,4,4,side-8,u->h-8,19,top,s->light?154:137,GLASS_CARD);
    label_at(c,x+10,u->row_y/2,side-24,"Settings",theme.text,side>=200?27:20,1,0);
    int hot=row_hit(u,s->mx,s->my);
    if(hot>=0 && hot!=s->cat)
        wm_glass(c,x,u->row_y+pitch*hot,w,rh,rh/2,tint(top,theme.text,26),146,GLASS_CARD);
    unsigned now=wm_frame_ms();
    float velocity;
    float pos=selection_position(s,now,&velocity);
    int sy=u->row_y+(int)roundf(pitch*pos);
    float t=s->sliding?(now-s->transition)/(float)SLIDE_MS:1;
    float dir=s->cat>=s->row_from?1.f:-1.f;
    float wave=t>=1?0:sinf(3.141593f*t);
    float speed=tanhf(velocity*.10f);
    int tail=(int)roundf(rh*.52f*fabsf(speed));
    int pinch=(int)roundf(w*.047f*fabsf(speed));
    int width=w-2*pinch;
    int height=rh+tail;
    if(velocity>0) sy-=tail;
    if(sy<u->row_y-4) sy=u->row_y-4;
    int max_y=u->row_y+pitch*(CAT_COUNT-1)+rh+4-height;
    if(sy>max_y) sy=max_y;
    unsigned fill=tint(top,theme.accent,s->light?63:83);
    GlassFlow flow={width*(.5f+dir*(t-.5f)*1.28f),width*.39f,wave,
                    wave*rh*.20f*(1-1.6f*t)};
    wm_flow_glass(c,x+pinch,sy,width,height,height/2,fill,173,GLASS_ACTION,flow);
    for(int i=0;i<CAT_COUNT;i++) {
        int cy=u->row_y+i*pitch+rh/2;
        int size=smaller(rh-6,side<185?22:28);
        int ix=x+size/2+(side<185?7:12),tx=ix+size/2+(side<185?7:12);
        category_icon(c,i,ix,cy,size);
        label_at(c,tx,cy,x+w-tx-4,CAT_NAMES[i],theme.text,side<185?14:16,i==s->cat,0);
        if(i==s->cat && side>=185) {
            line(c,x+w-16,cy-4,x+w-12,cy,theme.text);
            line(c,x+w-16,cy+4,x+w-12,cy,theme.text);
        }
    }
    if(tall && u->quick_h>=52) {
        int y=u->h-55;
        hline(c,x+9,y-13,w-18,tint(bottom,theme.text,35));
        category_icon(c,CAT_ABOUT,x+24,y+11,26);
        label_at(c,x+48,y+3,w-53,"HMH OS",theme.text,15,1,0);
        label_at(c,x+48,y+23,w-53,s->info.host,dim(),13,0,0);
    }
}
static void data_rows(Canvas *c,int x,int y,int w,int pitch,const char **labels,const char **values,int n)
{
    int light=theme.panel>0x808080;
    wm_glass(c,x,y,w,pitch*n,smaller(23,pitch/2),light?0xffffff:0x152043,light?191:162,GLASS_CARD);
    int pad=w<400?12:20;
    int font=pitch<29?13:w<390?14:16;
    for(int i=0;i<n;i++) {
        int cy=y+i*pitch+pitch/2;
        int space=smaller(w/2,ui_measure(tr(labels[i]),font,0)+12);
        label_at(c,x+pad,cy,space,labels[i],dim(),font,0,0);
        label_at(c,x+pad+space,cy,w-space-pad*2,values[i],theme.text,font,0,2);
        if(i) rect_alpha(c,x+pad,y+i*pitch,w-2*pad,1,theme.text,39);
    }
}
static void usage_track(Canvas *c,int x,int y,int w,int height,int used,unsigned ink)
{
    rect_round(c,x,y,w,height,height/2,edge_color());
    int fill=(w*used+50)/100;
    if(fill>0) rect_round(c,x,y,fill,height,smaller(height,fill)/2,ink);
}
static void overview(Canvas *c,const Ui *u,const Settings *s)
{
    const Info *n=&s->info;
    int x=u->content_x,y=u->content_y,w=u->content_w,h=u->banner_h;
    int wide=w>=580,zh=lang()==LANG_ZH;
    char up[48],procs[24],id[176],render[40],disk[40],ram[40];
    fmt_uptime(up,sizeof up,n->uptime);
    snprintf(procs,sizeof procs,"%d",n->procs);
    snprintf(id,sizeof id,"%s    /    %s",n->host,n->arch);
    int gap=w<520?6:12;
    landscape(c,x,y,w,h,smaller(22,h/4),-1);
    int pad=h<90?14:26;
    int fs=h<74?18:h<100?23:34;
    label_at(c,x+pad,y+h/2-fs/3,w-2*pad,"HMH OS   0.3.5",0xffffff,fs,1,0);
    label_at(c,x+pad,y+h/2+fs/2+5,w-2*pad,id,0xf0faff,h<90?12:16,0,0);
    if(wide && h>=98) {
        int rw=smaller(255,w/3),rx=x+w-pad-rw,ry=y+h/2-36;
        tile_fill(c,rx,ry,rw,72,17,0x15234e,0x7182b6);
        int used=used_percent(n->mem_total_mb,n->mem_free_mb);
        char amount[20];
        snprintf(amount,sizeof amount,"%d%%",used);
        label_at(c,rx+16,ry+23,rw-80,"Memory in use",0xe5edff,14,1,0);
        label_at(c,rx+rw-70,ry+23,54,amount,0xffffff,18,1,2);
        usage_track(c,rx+16,ry+45,rw-32,7,used,0x7fead7);
    }
    snprintf(render,sizeof render,"%d x %d",disp_preset_w(disp_mode()),disp_preset_h(disp_mode()));
    fmt_size(disk,sizeof disk,n->data_free_mb);
    fmt_size(ram,sizeof ram,n->mem_free_mb);
    const char *keys[]={"Render",s->persistent?"Disk free":"Downloads", "Network"};
    const char *vals[]={render,disk,n->link_up && n->ip[0]!='-'?n->ip:(zh?"无地址":"No IP")};
    for(int i=0;i<3;i++) {
        const Button *b=u->quick+i;
        int bx=b->x,by=b->y,bw=b->w,bh=b->h;
        int hot=ui_button_hit(b,s->mx,s->my),big=bw>=145 && bh>=70;
        int inset=big?15:7;
        unsigned fill=s->light?0xffffff:0x18264c;
        if(hot) fill=tint(fill,theme.accent,s->down?119:66);
        wm_glass(c,bx,by,bw,bh,smaller(18,bh/4),fill,hot?212:175,hot?GLASS_ACTION:GLASS_CARD);
        int cy=by+bh/3;
        if(big) category_icon(c,quick_pages[i],bx+inset+11,cy,22);
        int off=inset+(big?31:0);
        label_at(c,bx+off,cy,bw-off-17,keys[i],dim(),big?15:12,0,0);
        line(c,bx+bw-15,cy-4,bx+bw-11,cy,theme.text);
        line(c,bx+bw-15,cy+4,bx+bw-11,cy,theme.text);
        label_at(c,bx+inset,by+bh*7/10,bw-2*inset,vals[i],theme.text,bw>=200?22:big?17:13,1,0);
    }
    y=u->quick[0].y+u->quick[0].h+gap;
    int avail=u->card_y+u->card_h-y;
    const char *names[]={"Kernel","Uptime","Processes","Time","Free memory","Frame limit"};
    char fr[32];snprintf(fr,sizeof fr,"%d FPS",disp_hz());
    const char *values[]={n->kernel,up,procs,n->clock,ram,fr};
    if(wide && avail>=88) {
        int col=(w-gap)/2,pitch=smaller(57,avail/3);
        data_rows(c,x,y,col,pitch,names,values,3);
        data_rows(c,x+col+gap,y,w-col-gap,pitch,names+3,values+3,3);
    } else {
        int count=larger(1,smaller(6,avail/24));
        data_rows(c,x,y,w,smaller(48,avail/count),names,values,count);
    }
}
static void choice(Canvas *c,const Settings *s,int x,int y,int w,int h,int checked,int hover,int pressed,int active)
{
    int light=theme.panel>0x808080;
    unsigned fill=light?0xffffff:0x172243;
    if(checked) fill=tint(fill,theme.accent,light?89:106);
    if(hover||pressed) fill=tint(fill,theme.accent,pressed?65:24);
    GlassFlow pulse=checked && active?released(s,w):(GlassFlow){0};
    if(pressed) pulse=(GlassFlow){s->mx-x,w*.35f,.75f,-4.f};
    wm_flow_glass(c,x,y,w,h,smaller(21,h/2),fill,checked?193:164,
                  checked?GLASS_ACTION:GLASS_CARD,pulse);
}
static void selected_dot(Canvas *c,int x,int y)
{
    dot(c,x,y,8,theme.accent);
    check_mark(c,x,y,swatch_ink(theme.accent));
}
static void appearance(Canvas *c,const Ui *u,Settings *s)
{
    int x=u->content_x,w=u->content_w;
    label_at(c,x,u->content_y+7,w,"THEME",dim(),13,1,0);
    for(int i=0;i<2;i++) {
        const Button *b=i?&u->light_btn:&u->dark_btn;
        int bx=b->x,by=b->y,bw=b->w,bh=b->h,active=(i==s->light);
        int hot=ui_button_hit(b,s->mx,s->my);
        int pressed=s->down && hot && s->press_id==(i?PRESS_LIGHT:PRESS_DARK);
        choice(c,s,bx,by,bw,bh,active,hot,pressed,s->pulse_id==PRESS_DARK || s->pulse_id==PRESS_LIGHT);
        int p=bh>=105?12:7;
        int h=bh-p-34;
        if(h>18) {
            landscape(c,bx+p,by+p,bw-2*p,h,9,i);
            int mw=(bw-2*p)*56/100,mh=h*7/10;
            int mx=bx+(bw-mw)/2,my=by+p+(h-mh)/2;
            unsigned paper=i?0xf8fbff:0x172237;
            rect_round(c,mx,my,mw,mh,5,paper);
            rect_round(c,mx+3,my+3,mw/3,mh-6,3,i?0xdde6fa:0x2b3951);
            rect_round(c,mx+5,my+mh/4,mw/3-4,larger(2,mh/7),2,theme.accent);
            for(int j=0;j<3;j++) rect_round(c,mx+mw/3+9,my+(j+1)*mh/4,mw*(j==1?35:48)/100,larger(1,mh/14),2,i?0xb2bfd4:0x697e99);
        }
        label_at(c,bx+13,by+bh-17,bw-40,b->label,theme.text,15,active,0);
        if(active) selected_dot(c,bx+bw-21,by+bh-17-(int)(4*press_pulse(s)));
    }
    int cy=u->swatch_y,r=u->swatch_r;
    int ty=cy-r-22;
    label_at(c,x,ty,w/2,"ACCENT COLOUR",dim(),13,1,0);
    label_at(c,x+w/2,ty,w/2,ACCENT_NAMES[s->accent_idx],theme.text,15,1,2);
    int hot=swatch_hit(u,s->mx,s->my);
    for(int i=0;i<6;i++) {
        int cx=u->swatch_x0+u->swatch_step*i;
        int radius=r+(i==s->accent_idx && s->pulse_id==PRESS_SWATCH?(int)(5*press_pulse(s)):0)+(hot==i?(s->down?-1:2):0);
        if(i==s->accent_idx) {
            dot(c,cx,cy,radius+5,ACCENTS[i]);dot(c,cx,cy,radius+3,theme.panel);
        }
        GlassFlow glint=i==s->accent_idx && s->pulse_id==PRESS_SWATCH?released(s,2*radius+1):(GlassFlow){0};
        glint.lift*=.4f;
        wm_flow_glass(c,cx-radius,cy-radius,2*radius+1,2*radius+1,radius,
                      ACCENTS[i],238,GLASS_SHELL,glint);
        if(i==s->accent_idx) check_mark(c,cx,cy,swatch_ink(ACCENTS[i]));
        if(cy+r+38<u->h-12 && u->swatch_step>=64)
            label_at(c,cx-u->swatch_step/2,cy+r+23,u->swatch_step,ACCENT_NAMES[i],dim(),13,0,1);
    }
}
static void pointer_page(Canvas *c,const Ui *u,const Settings *s)
{
    int x=u->content_x,w=u->content_w;
    DesktopPrefs d=desktop_preferences();
    int hot=button_index(u->pointer,8,s->mx,s->my);
    const Button *r=&u->pointer[7];
    label_at(c,x,r->y+r->h/2,w-102,"Mouse speed",theme.text,16,1,0);
    choice(c,s,r->x,r->y,r->w,r->h,0,hot==7,hot==7 && s->down,0);
    label_at(c,r->x,r->y+r->h/2,r->w,"Reset",theme.text,13,1,1);
    for(int j=0;j<7;j++) {
        const Button *b=&u->pointer[j];
        int on=j<5?d.speed==speeds[j]:j==5?d.scale==2:d.reverse;
        int cy=b->y+b->h/2;
        choice(c,s,b->x,b->y,b->w,b->h,j<5 && on,j==hot,j==hot && s->down,s->pulse_id==PRESS_INPUT);
        if(j<5) {
            char value[16];snprintf(value,sizeof value,"%d%%",speeds[j]);
            label_at(c,b->x,cy,b->w,value,theme.text,b->w>85?17:13,on,1);
        } else {
            label_at(c,x+16,cy,w-90,j==5?"Large cursor":"Reverse scrolling",theme.text,16,0,0);
            int sx=x+w-63;
            rect_round(c,sx,cy-11,45,22,11,on?tint(theme.accent,0x006258,50):0x697891);
            dot(c,sx+(on?33:11),cy,8,0xffffff);
            if(on) check_mark(c,sx+12,cy,swatch_ink(theme.accent));
        }
    }
    int y=u->pointer[6].y+u->pointer[6].h+12,avail=u->card_y+u->card_h-y;
    char k[16],p[16];
    snprintf(k,sizeof k,"%d",gui_keyboards());snprintf(p,sizeof p,"%d",gui_pointers());
    const char *labels[]={"Keyboards","Pointer devices"};
    const char *values[]={k,p};
    if(avail>=47) {
        int row=smaller(45,(avail>=100?avail-45:avail)/2);
        data_rows(c,x,y,w,row,labels,values,2);
        y+=row*2;
        if(u->card_y+u->card_h-y>=25) {
            label_at(c,x,y+16,w,"Speed only affects relative mice.",dim(),14,0,0);
            if(u->card_y+u->card_h-y>=50)
                label_at(c,x,y+40,w,"F8 enables keyboard mouse controls.",dim(),14,0,0);
        }
    }
}
static void display_page(Canvas *c,const Ui *u,const Settings *s)
{
    int x=u->content_x,w=u->content_w,mode=disp_mode();
    int idx=disp_tile_hit(u,s->mx,s->my),hover=disp_hz_hit(u,s->mx,s->my);
    label_at(c,x,u->disp_res_y+7,w,"RESOLUTION",dim(),13,1,0);
    for(int i=0;i<DISP_PRESETS;i++) {
        int tx=u->disp_tile_x[i],ty=u->disp_tile_y,tw=u->disp_tile_w,th=u->disp_tile_h;
        if(tx<0) continue;
        int sel=i==mode,small=tw<81;
        choice(c,s,tx,ty,tw,th,sel,i==idx,i==idx && s->down,s->pulse_id==PRESS_DISP_PRESET);
        if(th>=90 && tw>=64) {
            int mh=th-64;
            int mw=smaller(tw-22,mh*16/10);
            int mx=tx+(tw-mw)/2,my=ty+10;
            landscape(c,mx,my,mw,mh,5,s->light);
            hline(c,tx+tw/2-6,my+mh+3,12,dim());
            if(sel && tw>=95) selected_dot(c,tx+tw-16,ty+16);
        }
        int cy=th<90?ty+th/2-9:ty+th-34;
        label_at(c,tx+1,cy,tw-2,disp_name(i),theme.text,small?12:16,sel,1);
        char val[48];
        snprintf(val,sizeof val,"%dx%d",disp_preset_w(i),disp_preset_h(i));
        if(ui_measure(val,12,0)>tw-4) snprintf(val,sizeof val,"%dp",disp_preset_h(i));
        label_at(c,tx+1,cy+18,tw-2,val,dim(),small?11:13,0,1);
    }
    int hy=u->disp_hz_y,hh=u->disp_hz_h;
    if(u->disp_hz_label)
        label_at(c,x,hy+hh/2,w/3,"FRAME LIMIT",dim(),13,1,0);
    for(int j=0;j<3;j++) {
        int bx=u->disp_hz_x[j],bw=u->disp_hz_w;
        int on=disp_hz()==HZ_CHOICES[j];
        int dy=on?(int)(3*press_pulse(s)):0;
        choice(c,s,bx,hy-dy,bw,hh+2*dy,on,j==hover,j==hover && s->down,s->pulse_id==PRESS_DISP_HZ);
        label_at(c,bx,hy+hh/2,bw,HZ_LABELS[j],theme.text,14,on,1);
    }
    int y=hy+hh+(hh<40?12:24);
    int avail=u->h-y-10;
    char panel[40],render[52];
    snprintf(panel,sizeof panel,"%d x %d",disp_preset_w(DISP_NATIVE),disp_preset_h(DISP_NATIVE));
    snprintf(render,sizeof render,"%d x %d   (%.2fx)",disp_preset_w(mode),disp_preset_h(mode),
             (double)disp_preset_w(DISP_NATIVE)/disp_preset_w(mode));
    const char *names[]={"Panel","Render"};
    const char *values[]={panel,render};
    if(avail>=48) {
        int row=smaller(51,avail/2);
        data_rows(c,x,y,w,row,names,values,2);
        if(avail>=2*row+35) label_at(c,x,y+2*row+22,w,"Tab cycles sizes. 6 selects Auto.",dim(),14,0,0);
    }
}
static void network_page(Canvas *c,const Ui *u,const Settings *s)
{
    const Info *n=&s->info;
    const char *names[]={"Interface","State","IPv4 address","Netmask","MAC address","Gateway","DNS server 1","DNS server 2"};
    int zh=lang()==LANG_ZH;
    const char *state=!n->link_up?(zh?"无链路":"No link"):
        n->ip[0]=='-'?(zh?"等待地址":"Awaiting IP"):
        n->gw[0]=='-'?(zh?"无默认路由":"No route"):
        n->dns1[0]=='-'?(zh?"未配置 DNS":"DNS missing"):(zh?"网络已配置":"Configured");
    const char *vals[]={n->ifname,state,n->ip,n->mask,n->mac,n->gw,n->dns1,n->dns2};
    int pitch=smaller(54,(u->card_h+u->card_y-u->content_y-14)/8);
    data_rows(c,u->content_x,u->content_y,u->content_w,pitch,names,vals,5);
    data_rows(c,u->content_x,u->content_y+5*pitch+14,u->content_w,pitch,names+5,vals+5,3);
}
static void storage_page(Canvas *c,const Ui *u,const Settings *s)
{
    const Info *n=&s->info;
    int x=u->content_x,y=u->content_y,w=u->content_w;
    int room=u->card_h+u->card_y-y;
    int row=smaller(50,room/9);
    for(int i=0;i<2;i++) {
        unsigned long a=i?n->mem_free_mb:n->data_free_mb,b=i?n->mem_total_mb:n->data_total_mb;
        char left[48],total[48],info[128];
        int used=used_percent(b,a);
        fmt_size(left,sizeof left,b>=a?b-a:0);fmt_size(total,sizeof total,b);
        snprintf(info,sizeof info,"%s / %s   %d%%",left,total,used);
        label_at(c,x,y+9,w/3,i?"RAM used":s->persistent?"Disk used":"Downloads",theme.text,15,1,0);
        label_at(c,x+w/3,y+9,w-w/3,info,dim(),14,0,2);
        usage_track(c,x,y+row-1,w,8,used,i?0x9676ed:theme.accent);
        y+=2*row;
    }
    char count[24];snprintf(count,sizeof count,"%d",n->nmounts);
    const char *names[4]={"Mounted filesystems"},*values[4]={count};
    for(int i=0;i<n->nshow && i<3;i++) {names[1+i]=n->mount_mnt[i];values[1+i]=n->mount_type[i];}
    data_rows(c,x,y+6,w,row,names,values,smaller(n->nshow,3)+1);
}
static void language_page(Canvas *c,const Ui *u,const Settings *s)
{
    for(int i=0;i<2;i++) {
        int x=u->lang_x[i],y=u->lang_y,w=u->lang_w,h=u->lang_h;
        int hot=lang_hit(u,s->mx,s->my)==i,on=(lang()==LANG_ZH)==i;
        choice(c,s,x,y,w,h,on,hot,hot && s->down,1);
        label_at(c,x,y+h/2-13,w,i?"文":"Aa",theme.text,32,1,1);
        const char *name=i?"简体中文":"English";
        ui_label(c,x+(w-ui_measure(name,16,0))/2,y+h/2+10,w,name,dim(),16,0);
        if(on) selected_dot(c,x+w-19,y+18);
    }
}
static void about_page(Canvas *c,const Ui *u,const Settings *s)
{
    int x=u->content_x,y=u->content_y,w=u->content_w;
    int pitch=smaller(50,(u->reboot_btn.y-y-18)/5);
    const char *labels[]={"HMH OS","Kernel","Architecture","Credits","Font"};
    const char *vals[]={"0.3.5",s->info.kernel,s->info.arch,"HMH OS contributors","Noto Sans SC"};
    data_rows(c,x,y,w,pitch,labels,vals,5);
    Button b=u->reboot_btn;
    if(s->confirm_reboot) b.label=tr("Confirm restart");
    b.hot=ui_button_hit(&b,s->mx,s->my);
    b.pressed=b.hot && s->down;
    ui_button(c,&b);
    if(s->confirm_reboot && !s->reboot_note)
        label_at(c,x+156,b.y+18,w-156,"Save your work first.",theme.text,14,1,0);
    if(s->reboot_note) label_at(c,x+154,b.y+18,w-154,"Restarting the system...",theme.danger,14,0,0);
}
static void draw(App *a,Canvas *c)
{
    Settings *s=a->state;
    if(!s) return;
    Ui box;
    layout(&box,s);
    const Ui *u=&box;
    float progress=ease_at(s,wm_frame_ms());
    if(s->pulsing && wm_frame_ms()-s->picked>=RELEASE_MS) s->pulsing=0;
    if(s->pulsing) wm_next_frame();
    if(s->sliding && wm_frame_ms()-s->transition<SLIDE_MS) wm_next_frame();
    else s->sliding=0;
    float phase=s->sliding?(wm_frame_ms()-s->transition)/(float)SLIDE_MS:1;
    float direction=s->cat>=s->row_from?1.f:-1.f;
    GlassFlow tide={u->h*(.5f+direction*(phase-.5f)*1.36f),u->h*.23f,
                    sinf(3.141593f*phase),direction*26};
    wm_flow_glass(c,0,0,u->w,u->h,0,s->light?0xf3f6ff:0x060d29,
                  s->light?159:148,GLASS_BASE,tide);
    /* Side and bottom reflections continue the titlebar around the sheet. */
    rect_alpha(c,0,0,1,u->h-14,0xeeffff,143);
    rect_alpha(c,u->w-1,0,1,u->h-14,0xeeffff,98);
    rect_alpha(c,15,u->h-1,u->w-30,1,0xbafaff,132);
    navigation(c,u,s);
    int x=u->content_x,y=u->card_y,w=u->content_w;
    Canvas body=*c;
    int shift=(int)roundf((1-progress)*(s->cat>s->row_from?14:-14));
    body.oy+=shift;
    int tall=u->h>=520;
    int bad=preferences_failed(),stored=s->persistent;
    int pill=w<365?111:153,cy=y+(u->h<400?17:21),px=x+w-pill;
    unsigned tone=bad?0xe76c64:stored?0x37dcb8:0xffc36d;
    unsigned base=s->light?0xf8ffff:0x101c39;
    tile_fill(&body,px,cy-14,pill,28,14,tint(base,tone,25),tint(base,tone,94));
    dot(&body,px+14,cy,4,s->light?tint(tone,0x202342,80):tone);
    label_at(&body,px+24,cy,pill-30,bad?"Save failed":stored?"Saved on disk":"Live session",theme.text,w<365?12:14,1,0);
    label_at(&body,x,cy,w-pill-6,CAT_NAMES[s->cat],theme.text,u->h<400?22:30,1,0);
    if(tall) label_at(&body,x,y+54,w,CAT_SUBS[s->cat],dim(),15,0,0);
    switch(s->cat) {
    case CAT_POINTER: pointer_page(&body,u,s);break;
    case CAT_SYSTEM: overview(&body,u,s);break;
    case CAT_DISPLAY: display_page(&body,u,s);break;
    case CAT_APPEARANCE: appearance(&body,u,s);break;
    case CAT_NETWORK:network_page(&body,u,s);break;
    case CAT_STORAGE:storage_page(&body,u,s);break;
    case CAT_LANGUAGE:language_page(&body,u,s);break;
    case CAT_ABOUT:about_page(&body,u,s);break;
    case CAT_WIFI:
        draw_wifi(&body,u,s);
        label_at(&body,x,y+u->card_h-21,w,wifi_available()?"Up/Down pick a network, Enter connects, S rescans, Esc cancels.":"No wireless adapter: check dmesg | grep iwlwifi and the BIOS/UEFI setting.",dim(),13,0,0);
        break;
    }
}
