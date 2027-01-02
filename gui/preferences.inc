/* Preference files are short and versioned. Keep the old value until the
 * entire replacement is written. Reject pipes and symlinks on removable media. */
#include <fcntl.h>
#include <errno.h>
#ifdef HMH_HOST
#define PREF_PATH(name) name ".txt"
#else
#define PREF_PATH(name) "/data/hmh/" name
#endif
enum { WRITE_DESKTOP=1, WRITE_DISPLAY=2, WRITE_LANG=4 };
static int prefs_failed;
int preferences_failed(void) { return prefs_failed!=0; }

static int read_pref(const char *path,char *buf,size_t size)
{
    int fd=open(path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if(fd<0) return 0;
    struct stat st;
    int valid=!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>0 && st.st_size<(off_t)size;
    ssize_t n=valid?read(fd,buf,size-1):0;
    close(fd);
    if(n<=0 || n!=st.st_size || memchr(buf,0,(size_t)n)) return 0;
    buf[n]=0;
    return 1;
}
static void write_pref(const char *path,const char *value,int bit)
{
    char tmp[96];
    prefs_failed|=bit;
    if(snprintf(tmp,sizeof tmp,"%s.XXXXXX",path)>=(int)sizeof tmp) return;
    int fd=mkstemp(tmp);
    if(fd<0) return;
    size_t len=strlen(value);
    int ok=write(fd,value,len)==(ssize_t)len;
    if(close(fd)) ok=0;
    if(!ok || rename(tmp,path)) unlink(tmp);
    else prefs_failed&=~bit;
}

const unsigned desktop_accents[ACCENT_COUNT]={
    RGB(0,190,220),RGB(88,120,250),RGB(168,92,240),
    RGB(240,88,150),RGB(248,160,48),RGB(64,200,120)
};
static DesktopPrefs prefs;
DesktopPrefs desktop_preferences(void) { return prefs; }

static int valid_preferences(DesktopPrefs d)
{
    return (d.light==0 || d.light==1) && (unsigned)d.accent<ACCENT_COUNT &&
           (d.speed==50 || d.speed==75 || d.speed==100 || d.speed==150 || d.speed==200) &&
           (d.scale==1 || d.scale==2) && (d.reverse==0 || d.reverse==1);
}
static void use_preferences(DesktopPrefs d)
{
    prefs=d;
    if(d.light) theme_light(); else theme_dark();
    theme_accent(desktop_accents[d.accent]);
}
static void desktop_load(void)
{
#ifdef HMH_HOST
    if(!getenv("HMH_TEST_PREFS")) {use_preferences((DesktopPrefs){0,0,100,1,0});return;}
#endif
    char buf[80],extra;
    DesktopPrefs d;
    if(!read_pref(PREF_PATH("desktop"),buf,sizeof buf) ||
       sscanf(buf,"v1 %1d %1d %3d %1d %1d %c",&d.light,&d.accent,&d.speed,
              &d.scale,&d.reverse,&extra)!=5 || !valid_preferences(d))
        d=(DesktopPrefs){0,0,100,1,0};
    use_preferences(d);
}
void desktop_apply(DesktopPrefs d)
{
    if(!valid_preferences(d)) return;
    use_preferences(d);
#ifdef HMH_HOST
    /* Host renderer replays may run in parallel. Persist only in the isolated test. */
    if(!getenv("HMH_TEST_PREFS")) {wm_invalidate();return;}
#endif
    char line[64];
    snprintf(line,sizeof line,"v1 %d %d %d %d %d\n",d.light,d.accent,d.speed,d.scale,d.reverse);
    write_pref(PREF_PATH("desktop"),line,WRITE_DESKTOP);
    wm_invalidate();
}
