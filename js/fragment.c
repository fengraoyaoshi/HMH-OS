/* Reuse Wave's HTML tokenizer in the restricted helper for fragments.
 * Only a small, inert set of elements crosses to the parent. No embedded
 * scripts, event attributes, base tags, external stylesheets or iframes. */
#include "wave_doc.h"
#include <quickjs.h>
#include <string.h>

static int append_rows(JSContext *ctx,JSValue rows,WNode *n,int parent,unsigned *count)
{
    int text=wave_tag(n,"#text");
    if(*count>=48) return 0;
    if(!text && !wave_token("a abbr article aside b blockquote br button center code div em figure "
                            "figcaption footer h1 h2 h3 h4 h5 h6 header hr i li main mark nav ol p pre "
                            "section small span strong sub sup ul u img video audio canvas label input table "
                            "tr td th",n->name)) return 1;
    JSValue row=JS_NewArray(ctx);
    if(JS_IsException(row)) return 0;
    static const char *const keys[]={"id","class","src","style","value","href","lang","dir","poster"};
    JS_SetPropertyUint32(ctx,row,0,JS_NewInt32(ctx,parent));
    JS_SetPropertyUint32(ctx,row,1,JS_NewString(ctx,n->name));
    int leaf=n->first && n->first==n->last && wave_tag(n->first,"#text");
    const char *value=text?n->text:leaf?n->first->text:NULL;
    JS_SetPropertyUint32(ctx,row,2,JS_NewString(ctx,value?value:""));
    for(unsigned i=0;i<sizeof keys/sizeof *keys;i++) {
        const char *s=wave_attr(n,keys[i]);
        JS_SetPropertyUint32(ctx,row,i+3,JS_NewString(ctx,s));
    }
    JS_SetPropertyUint32(ctx,row,12,JS_NewBool(ctx,wave_has(n,"hidden")));
    JS_SetPropertyUint32(ctx,row,13,JS_NewString(ctx,wave_attr(n,"width")));
    JS_SetPropertyUint32(ctx,row,14,JS_NewString(ctx,wave_attr(n,"height")));
    unsigned id=(*count)++;
    if(JS_SetPropertyUint32(ctx,rows,id,row)<0) return 0;
    if(!leaf) for(WNode *c=n->first;c;c=c->next)
        if(!append_rows(ctx,rows,c,(int)id,count)) return 0;
    return 1;
}
JSValue js_fragment(JSContext *ctx,JSValueConst self,int argc,JSValueConst *args)
{
    (void)self;
    if(argc!=1) return JS_NULL;
    size_t len;
    const char *html=JS_ToCStringLen(ctx,&len,args[0]);
    if(!html) return JS_EXCEPTION;
    WDocument d={0};
    int ok=len<=16384 && !memchr(html,0,len) &&
           wave_parse(&d,"https://fragment.invalid/",html,0) && !d.truncated;
    JS_FreeCString(ctx,html);
    JSValue rows=JS_NewArray(ctx);
    unsigned count=0;
    if(ok && !JS_IsException(rows)) {
        for(WNode *n=d.root->first;n && ok;n=n->next) ok=append_rows(ctx,rows,n,-1,&count);
    }
    wave_release(&d);
    if(ok || JS_IsException(rows)) return rows;
    JS_FreeValue(ctx,rows);
    return JS_NULL;
}
