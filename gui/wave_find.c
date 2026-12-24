/* Stream the visible text boxes through a prefix matcher. Keep source byte
 * offsets so a phrase can be highlighted across a line break or nested tag.
 * The only per-query scratch space is proportional to the search string. */
#include "wave_ui.h"
#include <ctype.h>
#include <string.h>

static unsigned char fold(unsigned char c)
{
    if(c>='A' && c<='Z') return (unsigned char)(c-'A'+'a');
    return isspace(c)?' ':c;
}
void wave_find(WFind *s,const WDocument *d)
{
    unsigned char query[sizeof s->query];
    int pi[sizeof query],box[sizeof query],offset[sizeof query];
    int length=0,matched=0,at=0;
    s->total=s->more=0;
    for(const unsigned char *p=(const unsigned char *)s->query;*p && length<(int)sizeof query;p++) {
        unsigned char c=fold(*p);
        if(c!=' ' || (length && query[length-1]!=' ')) query[length++]=c;
    }
    if(length && query[length-1]==' ') length--;
    if(!length) {s->index=0;return;}
    pi[0]=0;
    for(int i=1;i<length;i++) {
        int j=pi[i-1];
        while(j && query[i]!=query[j]) j=pi[j-1];
        pi[i]=j+(query[i]==query[j]);
    }
    const WBox *previous=NULL;
    for(int i=0;i<d->nboxes;i++) {
        const WBox *b=d->boxes+i;
        if(b->type!=BOX_TEXT || !b->length) {
            if(b->type!=BOX_RECT) {matched=0;previous=NULL;}
            continue;
        }
        int gap=previous && (b->word_gap ||
                   (previous->node!=b->node && b->y>=previous->y+previous->h));
        for(int j=-gap;j<(int)b->length;j++) {
            unsigned char c=j<0?' ':fold((unsigned char)b->text[j]);
            box[at]=i;offset[at]=j;
            if(++at==length) at=0;
            while(matched && query[matched]!=c) matched=pi[matched-1];
            if(query[matched]==c) matched++;
            if(matched==length) {
                if(s->total>=W_FIND_MAX) {s->more=1;goto done;}
                s->match[s->total++]=(WMatch){box[at],offset[at],i,j+1};
                matched=0;
            }
        }
        previous=b;
    }
done:
    if(s->index<0 || s->index>=s->total) s->index=0;
}
