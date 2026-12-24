/* Compound selectors. No scanning across siblings for nth-child: reflow
 * indexes each element once, excluding text and comment nodes. */
static int attribute_matches(const WNode *n,const char *begin,const char *end)
{
    char key[32],value[160];
    const char *p=begin;
    while(p<end && (isalnum((unsigned char)*p) || *p=='-' || *p=='_')) p++;
    size_t size=(size_t)(p-begin);
    if(!size || size>=sizeof key) return 0;
    for(size_t i=0;i<size;i++) key[i]=(char)tolower((unsigned char)begin[i]);
    key[size]=0;
    if(!wave_has(n,key)) return 0;
    if(p==end) return 1;
    char op=0;
    if(strchr("~*$^|",*p)) op=*p++;
    if(p==end || *p++!='=') return 0;
    if(p<end && (*p=='\'' || *p=='"')) {
        if(end-p<2 || *p!=end[-1]) return 0;
        p++;end--;
    }
    size=(size_t)(end-p);
    if(size>=sizeof value || (op && !size)) return 0;
    memcpy(value,p,size);value[size]=0;
    const char *actual=wave_attr(n,key);
    if(op=='~') return wave_token(actual,value);
    if(op=='*') return strstr(actual,value)!=NULL;
    if(op=='^') return !strncmp(actual,value,size);
    if(op=='$') {
        size_t len=strlen(actual);
        return len>=size && !memcmp(actual+len-size,value,size);
    }
    if(op=='|') return !strncmp(actual,value,size) && (!actual[size] || actual[size]=='-');
    return !strcmp(actual,value);
}
static int match_one(const WNode *n,const char *p)
{
    if(!n) return 0;
    if(*p=='*') p++;
    if(*p && !strchr("#.[:",*p)) {
        size_t len=strcspn(p,"#.[:");
        if(strlen(n->name)!=len || strncasecmp(n->name,p,len)) return 0;
        p+=len;
    }
    while(*p) {
        int marker=*p++;
        if(marker=='[') {
            const char *end=strchr(p,']');
            if(!end || !attribute_matches(n,p,end)) return 0;
            p=end+1;
            continue;
        }
        size_t len=strcspn(p,"#.[:");
        if(!len || len>95) return 0;
        char token[96];
        memcpy(token,p,len);token[len]=0;
        if(marker=='#') {
            if(strcmp(wave_attr(n,"id"),token)) return 0;
        } else if(marker=='.') {
            if(!wave_token(wave_attr(n,"class"),token)) return 0;
        } else if(marker==':') {
            if(!strcmp(token,"root")) {
                if(n->parent && (!wave_tag(n,"html") || n->parent->parent)) return 0;
                if(!n->parent && n->first && wave_tag(n->first,"html")) return 0;
            } else if(!strcmp(token,"empty")) {
                if(n->first) return 0;
            } else if(!strcmp(token,"link")) {
                if(!wave_tag(n,"a") || !n->link) return 0;
            } else if(!n->parent || !n->ordinal) return 0;
            else if(!strcmp(token,"first-child")) {
                if(n->ordinal!=1) return 0;
            } else if(!strcmp(token,"last-child")) {
                if(n->ordinal!=n->parent->child_count) return 0;
            } else if(!strcmp(token,"only-child")) {
                if(n->parent->child_count!=1) return 0;
            } else if(!strncmp(token,"nth-child(",10) && len>11 && token[len-1]==')') {
                token[len-1]=0;
                const char *arg=token+10;
                if(!strcmp(arg,"even") || !strcmp(arg,"odd")) {
                    if((n->ordinal&1)!=(*arg=='o')) return 0;
                } else {
                    char *stop;
                    long index=strtol(arg,&stop,10);
                    if(*stop || n->ordinal!=index) return 0;
                }
            } else return 0;
        } else return 0;
        p+=len;
    }
    return 1;
}
