/* A compact custom-property cascade. The variable names are case-sensitive.
 * Copy a small inherited set per style and bound expansion, including cycles.
 * Unknown names and invalid expressions consult the optional var() fallback. */
static void variable(WStyle *st,WTokens *v)
{
    int i=0;
    while(i<st->nvars && strcmp(st->vars[i]->name,v->name)) i++;
    if(i==(int)(sizeof st->vars/sizeof *st->vars)) return;
    st->vars[i]=v;
    if(i==st->nvars) st->nvars++;
}
typedef struct { char text[512];int length,fuel; } WExpansion;
static int expand_css(const WStyle *st,WExpansion *out,const char *s,const char *end,
                      int depth,unsigned seen)
{
    if(depth>8 || out->fuel--<=0) return 0;
    while(s<end) {
        if(end-s>=4 && !memcmp(s,"var(",4)) {
            s+=4;
            while(s<end && isspace((unsigned char)*s)) s++;
            const char *key=s;
            while(s<end && *s!=',' && *s!=')' && !isspace((unsigned char)*s)) s++;
            size_t n=(size_t)(s-key);
            if(n<3 || n>63 || key[0]!='-' || key[1]!='-') return 0;
            while(s<end && isspace((unsigned char)*s)) s++;
            if(s==end || (*s!=',' && *s!=')')) return 0;
            const char *fallback=NULL;
            if(*s==',') {
                fallback=++s;
                int nesting=1;
                while(s<end) {
                    if(*s=='(') nesting++;
                    if(*s==')' && !--nesting) break;
                    s++;
                }
                if(s==end) return 0;
            }
            int ok=0,save=out->length;
            for(int i=0;i<st->nvars;i++) {
                const WTokens *v=st->vars[i];
                if(strlen(v->name)!=n || memcmp(v->name,key,n)) continue;
                if(seen&(1u<<i)) break;
                ok=expand_css(st,out,v->value,v->value+strlen(v->value),depth+1,seen|(1u<<i));
                break;
            }
            if(!ok) {
                out->length=save;
                if(!fallback || !expand_css(st,out,fallback,s,depth+1,seen)) return 0;
            }
            s++;
        } else {
            if(out->length>=(int)sizeof out->text-1) return 0;
            out->text[out->length++]=*s++;
        }
    }
    out->text[out->length]=0;
    return 1;
}
static Decl *substitute(WDocument *doc,const WStyle *st,const WTokens *t)
{
    WExpansion out={.fuel=48};
    out.length=(int)strlen(t->name);
    memcpy(out.text,t->name,(size_t)out.length);
    out.text[out.length++]=':';
    if(!expand_css(st,&out,t->value,t->value+strlen(t->value),0,0) ||
       strstr(out.text,"var(")) return NULL;
    return parse_declarations(doc,out.text);
}
