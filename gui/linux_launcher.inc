/* Small subset of desktop entries for launching an installed package
 * without a document. Only a literal executable and an optional document
 * field code are accepted. No shell, environment expansion or option
 * interpretation. The caller always executes the result inside the chroot. */
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char path[160];
    int terminal;
} LinuxLauncher;

static int launcher_exec(const char *value,LinuxLauncher *out)
{
    value+=strspn(value," \t");
    int quoted=(*value=='"');
    if(quoted)value++;
    if(!strncmp(value,"/usr/bin/",9))value+=9;
    size_t n=strspn(value,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_+");
    if(!n || value[0]=='-' || value[0]=='.' || n+9>=sizeof out->path)return 0;
    const char *p=value+n;
    if(quoted && *p++!='"')return 0;
    if(*p && *p!=' ' && *p!='\t')return 0;
    p+=strspn(p," \t");
    if(*p && (p[0]!='%' || !p[1] || !strchr("uUfF",p[1]) || p[2]))return 0;
    memcpy(out->path,"/usr/bin/",9);
    memcpy(out->path+9,value,n);
    out->path[9+n]=0;
    return 1;
}

static int launcher_parse(FILE *fp,const char *filename,const char *package,LinuxLauncher *out)
{
    size_t len=strlen(filename),n=strlen(package);
    if(!n || len<=8 || strcmp(filename+len-8,".desktop"))return 0;
    len-=8;
    int section=0,application=0;
    char line[1024];
    *out=(LinuxLauncher){0};
    while(fgets(line,sizeof line,fp)){
        size_t end=strlen(line);
        if(!end || (line[end-1]!='\n' && !feof(fp)))return 0;
        while(end && strchr(" \r\n\t",line[end-1]))line[--end]=0;
        if(line[0]=='['){
            if(section)break;
            section=!strcmp(line,"[Desktop Entry]");
        }else if(section){
            if(!strcmp(line,"Type=Application"))application=1;
            if(!strcmp(line,"Hidden=true"))return 0;
            if(!strcmp(line,"Terminal=true"))out->terminal=1;
            if(!strncmp(line,"Exec=",5) && (out->path[0] || !launcher_exec(line+5,out)))return 0;
        }
    }
    if(!application || !out->path[0] || ferror(fp))return 0;
    if(len==n && !strncasecmp(filename,package,n))return 3;
    if(len>n && filename[len-n-1]=='.' && !strncasecmp(filename+len-n,package,n))return 2;
    return !strcmp(out->path+9,package);
}
