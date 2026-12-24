/* Explicit bookmarks only. Never persist history, cookies, form values or
 * automatic playback positions. A missing data mount gives a session list.
 * A file that is not ours must not be overwritten. */
#define _GNU_SOURCE
#include "wave_ui.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define STORE ".hmh-wave-bookmarks"
#define SIGNATURE "HMH Wave bookmarks v1\n"

static int data_dir(void)
{
#ifdef HMH_HOST
    const char *directory=getenv("WAVE_TEST_LIBRARY");
    if(!directory || !*directory) return -1;
#else
    const char *directory="/data";
#endif
    int fd=open(directory,O_DIRECTORY|O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
#ifndef HMH_HOST
    struct stat volume,root;
    struct statvfs mount;
    if(fd>=0 && (fstat(fd,&volume) || stat("/",&root) || volume.st_dev==root.st_dev ||
                 fstatvfs(fd,&mount) || (mount.f_flag&ST_RDONLY))) {
        close(fd);return -1;
    }
#endif
    return fd;
}
int wave_bookmark_index(const WLibrary *book,const char *url)
{
    for(int i=0;i<book->count;i++) if(!strcmp(book->items[i].url,url)) return i;
    return -1;
}
static void copy_title(char title[160],const char *s)
{
    int n=0;
    while(*s && n<159) {
        unsigned char ch=(unsigned char)*s;
        if(ch>=128) {
            const char *end=s;
            wave_codepoint(&end);
            int len=(int)(end-s);
            if(len<=0 || len>4 || n+len>159) break;
            memcpy(title+n,s,(size_t)len);s=end;n+=len;
        } else {
            title[n++]=ch<32 || ch==127?' ':(char)ch;
            ++s;
        }
    }
    title[n]=0;
}
void wave_library_load(WLibrary *book)
{
    /* Leave unused entries on untouched zero pages in a new WaveUI. */
    book->count=book->storage=0;book->device=book->inode=0;
    int dir=data_dir();
    if(dir<0) return;
    struct stat st;
    if(fstat(dir,&st)) {close(dir);return;}
    book->device=st.st_dev;
    int fd=openat(dir,STORE,O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    int missing=fd<0 && errno==ENOENT;
    close(dir);
    if(fd<0) {book->storage=missing?1:-1;return;}
    book->storage=-1;
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size>80*1024 || st.st_nlink!=1) {
        close(fd);return;
    }
    FILE *fp=fdopen(fd,"r");
    if(!fp) {close(fd);return;}
    char line[WAVE_URL+192];
    if(!fgets(line,sizeof line,fp) || strcmp(line,SIGNATURE)) goto out;
    while(fgets(line,sizeof line,fp)) {
        char *tab=strchr(line,'\t'),*nl=strchr(line,'\n');
        if(!tab || !nl || tab>=nl || book->count==W_BOOKMARKS) goto out;
        *nl=0;*tab=0;++tab;
        if(wave_origin(line)<W_LOCAL || wave_bookmark_index(book,line)>=0) goto out;
        WBookmark *entry=book->items+book->count++;
        strcpy(entry->url,line);copy_title(entry->title,tab);
    }
    if(!ferror(fp)) {book->storage=1;book->inode=st.st_ino;}
out:
    if(book->storage<0) book->count=0;
    fclose(fp);
}
static int persist(WLibrary *book)
{
    if(book->storage==0) return 1;
    if(book->storage<0) return 0;
    int dir=data_dir();
    if(dir<0) return 0;
    int ok=0;
    struct stat st;
    if(fstat(dir,&st) || (uint64_t)st.st_dev!=book->device) goto out;
    if(!fstatat(dir,STORE,&st,AT_SYMLINK_NOFOLLOW)) {
        if(!S_ISREG(st.st_mode) || !book->inode || (uint64_t)st.st_ino!=book->inode) goto out;
    } else if(errno!=ENOENT || book->inode) goto out;
    char temp[96];
    snprintf(temp,sizeof temp,".hmh-wave-tmp-%ld-%u",(long)getpid(),(unsigned)book->count);
    int fd=openat(dir,temp,O_WRONLY|O_NOFOLLOW|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if(fd<0) goto out;
    FILE *fp=fdopen(fd,"w");
    if(fp) {
        ok=fputs(SIGNATURE,fp)>=0;
        for(int i=0;ok && i<book->count;i++) {
            WBookmark *entry=book->items+i;
            ok=fprintf(fp,"%s\t%s\n",entry->url,entry->title)>0;
        }
        if(fflush(fp) || fsync(fd)) ok=0;
        if(fclose(fp)) ok=0;
    } else close(fd);
    if(ok && !renameat(dir,temp,dir,STORE)) {
        (void)fsync(dir);
        if(!fstatat(dir,STORE,&st,AT_SYMLINK_NOFOLLOW)) book->inode=st.st_ino;
        else book->storage=-1;
    } else {
        unlinkat(dir,temp,0);ok=0;
    }
out:
    close(dir);
    return ok;
}
int wave_bookmark_change(WLibrary *book,int remove,const char *url,const char *title)
{
    if(remove<0) {
        if(book->count>=W_BOOKMARKS || wave_origin(url)<W_LOCAL ||
           wave_bookmark_index(book,url)>=0) return 0;
        WBookmark *entry=book->items+book->count++;
        strcpy(entry->url,url);
        copy_title(entry->title,*title?title:url);
        if(persist(book)) return 1;
        book->count--;return 0;
    }
    if(remove>=book->count) return 0;
    WBookmark *start=book->items+remove,saved=*start;
    size_t bytes=(size_t)(--book->count-remove)*sizeof *start;
    memmove(start,start+1,bytes);
    if(persist(book)) return 1;
    memmove(start+1,start,bytes);*start=saved;book->count++;
    return 0;
}

static void escaped(FILE *out,const char *s)
{
    /* Both the visible label and the attribute are untrusted, independently. */
    for(;*s;s++) switch(*s) {
        case '&': fputs("&amp;",out);break;
        case '\'': fputs("&#39;",out);break;
        case '"': fputs("&quot;",out);break;
        case '<': fputs("&lt;",out);break;
        case '>': fputs("&gt;",out);break;
        default: fputc((unsigned char)*s,out);break;
    }
}
int wave_library_page(WaveUI *u)
{
    char *text=NULL;
    size_t len=0;
    FILE *out=open_memstream(&text,&len);
    if(!out) return 0;
    int zh=lang()==LANG_ZH;
    WLibrary *book=&u->library;
    fputs("<style>body{color:#18304b;background:linear-gradient(150deg,#e1efff,#f6f7fa,#e6f6f3)}"
          "main{max-width:720px;margin:0 auto}a{color:#075bbb;text-decoration:none}"
          "h1{font-size:28px;margin:16px 0 6px}p{color:#446080;margin:6px 0 14px}"
          "section{display:grid;grid-template-columns:1fr 106px;gap:10px;align-items:center;"
          "background:white;padding:14px 20px;border-radius:16px;margin:0 0 9px}"
          "small{display:block;color:#58748f;margin-top:4px;font-size:13px}"
          "@media(max-width:440px){section{grid-template-columns:1fr}}</style>",out);
    fputs(zh?"<title>收藏夹</title><body><main><a href='wave:home'>&larr; 主页</a><h1>收藏夹</h1>"
             "<p>按 Ctrl+D 收藏当前网页或媒体地址，按 Ctrl+B 打开收藏夹。</p>":
             "<title>Bookmarks</title><body><main><a href='wave:home'>&larr; Home</a><h1>Bookmarks</h1>"
             "<p>Use Ctrl+D to save a page or media address. Ctrl+B opens this list.</p>",out);
    if(book->storage==0) fputs(zh?"<p>没有可写数据分区，收藏仅保留到关闭 Wave 时。</p>":
                                  "<p>No writable data drive. These bookmarks last until Wave closes.</p>",out);
    if(book->storage<0) fputs(zh?"<p>无法读取收藏文件，已保留原文件。</p>":
                                 "<p>Cannot read the bookmark file. Its contents have been preserved.</p>",out);
    if(!book->count) fputs(zh?"<p>还没有收藏。<a href='file:///usr/share/hmh/wave/field.html'>浏览示例网页</a></p>":
                               "<p>No bookmarks yet. <a href='file:///usr/share/hmh/wave/field.html'>Explore Field notes</a></p>",out);
    for(int i=book->count-1;i>=0;i--) {
        WBookmark *entry=book->items+i;
        fputs("<section><div><a href='",out);escaped(out,entry->url);
        fputs("'><b>",out);escaped(out,entry->title);
        fputs("</b></a><small>",out);
        char snippet[160];
        copy_title(snippet,entry->url);escaped(out,snippet);
        fprintf(out,"</small></div><button type='button' value='%d'>%s</button></section>",i,zh?"移除":"Remove");
    }
    fputs("</main></body>",out);
    int ok=!ferror(out);
    if(fclose(out)) ok=0;
    if(ok) ok=text && len<WAVE_DOCUMENT && wave_parse(&u->doc,u->url,text,0);
    free(text);
    return ok;
}
