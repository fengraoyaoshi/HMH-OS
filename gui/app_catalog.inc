/* The registry owns installed versions. A search result references the
 * matching library entry when there is one, or a separate transient slot.
 * Changing filters and scrolling never change what an Install button means. */
typedef struct {
    char version[80],description[202];
} HitInfo;
static HitInfo hints[MAX_HITS];
static int hits,rows[MAX_ENTRIES],row_count,installed_count;
static long long disk_free,disk_total;

static void update_space(void)
{
    disk_free=disk_total=0;
#ifndef HMH_HOST
    struct statvfs info;
    if(st.persistent && !statvfs("/persist",&info)){
        disk_free=(long long)info.f_bavail*info.f_frsize;
        disk_total=(long long)info.f_blocks*info.f_frsize;
    }
#endif
}

static void read_hits(FILE *stream)
{
    char line[480];
    hits=0;
    while(stream && hits<MAX_HITS && fgets(line,sizeof line,stream)){
        char *v=strchr(line,'\t');
        if(!v)continue;
        *v++=0;
        char *desc=strchr(v,'\t');
        if(!desc || !valid_name(line))continue;
        *desc++=0;
        desc[strcspn(desc,"\r\n")]=0;
        if(!*v || strlen(v)>=sizeof hints[0].version || strlen(desc)>=sizeof hints[0].description)continue;
        strcpy(entries[MAX_ENTRIES+hits].name,line);
        strcpy(hints[hits].version,v);
        strcpy(hints[hits].description,desc);
        hits++;
    }
}
static void show_results(void)
{
    FILE *fp=fopen("/run/apps.results","r");
    read_hits(fp);
    if(fp)fclose(fp);
    else message("storage");
    st.tab=2;st.top=st.edit=0;st.selected=-1;
}
static void filter_entries(void)
{
    row_count=installed_count=0;
    for(int i=0;i<st.n;i++){
        int installed=entries[i].version[0]!=0;
        installed_count+=installed;
        if(st.tab==0 && i<FIXED)rows[row_count++]=i;
        if(st.tab==1 && installed)rows[row_count++]=i;
    }
    if(st.tab==2)for(int i=0;i<hits;i++){
        int j=find_entry(entries[MAX_ENTRIES+i].name);
        rows[row_count++]=j>=0?j:MAX_ENTRIES+i;
    }
}
static int position(int i)
{
    for(int n=0;n<row_count;n++)if(rows[n]==i)return n;
    return -1;
}

typedef struct {int x,y,w,h;} Box;
typedef struct {
    int w,h,x,y,width,step,count,small,cols,gap,tile;
    Box topbtn,stop,entry,go,retry,clean,tab[3];
} Layout;
static int inside(Box b,int x,int y){return x>=b.x && y>=b.y && x<b.x+b.w && y<b.y+b.h;}
static Layout layout(void)
{
    Layout v={.w=wm_client_width(),.h=wm_client_height()};
    v.small=v.h<535 || v.w<675;
    v.width=min(v.w-(v.small?22:58),1100);
    v.x=(v.w-v.width)/2;
    v.cols=v.width>=888?2:1;
    v.gap=v.small?6:12;
    v.tile=(v.width-(v.cols-1)*v.gap)/v.cols;
    v.y=v.small?157:213;
    v.step=v.small?54:v.h<610?71:v.cols==1?79:min(112,max(84,(v.h-v.y-46)/4));
    v.count=max(1,(v.h-v.y-(v.small?34:46))/v.step);
    filter_entries();
    int pos=position(st.selected);
    if(pos<0 && row_count){pos=0;st.selected=rows[0];}
    if(st.reveal && pos>=0){
        st.top=min(pos/v.cols,max(st.top,pos/v.cols-v.count+1));
        st.reveal=0;
    }
    int n=(row_count+v.cols-1)/v.cols;
    st.top=min(max(0,st.top),max(0,n-v.count));
    int bw=v.small?82:114,ht=v.small?29:36;
    v.topbtn=(Box){v.x+v.width-bw,v.small?8:18,bw,ht};
    if(session_active())v.stop=(Box){v.topbtn.x-bw-10,v.topbtn.y,bw+4,ht};
    v.entry=(Box){v.x,v.small?46:72,v.width-bw-10,v.small?34:44};
    v.go=(Box){v.x+v.width-bw,v.entry.y,bw,v.entry.h};
    int tw=min(v.small?91:118,(v.width-8)/3);
    for(int i=0;i<3;i++)v.tab[i]=(Box){v.x+i*(tw+4),v.small?88:130,tw,ht};
    v.clean=(Box){v.x+v.width-123,v.h-(v.small?32:39),123,v.small?27:31};
    v.retry=(Box){v.x+v.width-77,v.small?121:171,77,v.small?26:30};
    return v;
}
static Box card(Layout v,int p)
{
    return (Box){v.x+(v.tile+v.gap)*(p%v.cols),v.y+(p/v.cols-st.top)*v.step,v.tile,v.step-v.gap};
}
static Box action(Layout v,int p,int remove)
{
    Box b=card(v,p);
    int w=v.tile<410?62:v.tile<560 || v.small?78:96,h=v.small?28:35;
    return (Box){b.x+b.w-w-10-(remove?w+6:0),b.y+(b.h-h)/2,w,h};
}
