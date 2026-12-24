/* Arabic contextual forms for simple runs. Shape once per text node.
 * The line formatter mirrors word positions for dir=rtl blocks. This is
 * intentionally limited to basic Arabic, not a complete UAX #9 engine. */
#include "wave_join.inc"
static int letter(int cp)
{
    return cp>=0x620 && cp<0x700 && joining[cp-0x600][0]!=0;
}
static char *utf8(char *dst,unsigned cp)
{
    if(cp<128) *dst++=(char)cp;
    else if(cp<2048) {
        *dst++=(char)(0xc0|(cp>>6));*dst++=(char)(0x80|(cp&63));
    } else if(cp<65536) {
        *dst++=(char)(0xe0|(cp>>12));*dst++=(char)(0x80|((cp>>6)&63));
        *dst++=(char)(0x80|(cp&63));
    } else {
        *dst++=(char)(0xf0|(cp>>18));*dst++=(char)(0x80|((cp>>12)&63));
        *dst++=(char)(0x80|((cp>>6)&63));*dst++=(char)(0x80|(cp&63));
    }
    return dst;
}
static const char *arabic_run(WDocument *d,WNode *node)
{
    if(node->visual) return node->visual;
    const char *s=node->text;
    size_t bytes=strlen(s);
    if(bytes>32768 || (!memchr(s,0xd8,bytes) && !memchr(s,0xd9,bytes) &&
                        !memchr(s,0xda,bytes) && !memchr(s,0xdb,bytes)))
        return node->visual=s;
    /* Three bytes per input byte also covers replacement characters for
     * malformed input and presentation forms from two-byte Arabic. */
    char *out=wave_alloc(d,bytes*3+1);
    if(!out) return s;
    char *dst=out;
    while(*s) {
        if(is_space((unsigned char)*s)) {*dst++=*s++;continue;}
        unsigned word[256];
        int count=0,arabic=0;
        while(*s && !is_space((unsigned char)*s) && count<256) {
            int cp=wave_codepoint(&s);
            if(cp>=0x64b && cp<=0x65f) continue;
            if(letter(cp)) arabic=1;
            word[count++]=(unsigned)cp;
        }
        if(!arabic) {
            for(int i=0;i<count;i++) dst=utf8(dst,word[i]);
            continue;
        }
        for(int i=count-1;i>=0;i--) {
            int cp=(int)word[i];
            if(letter(cp)) {
                const unsigned short *forms=joining[cp-0x600];
                int prev=0,next=0;
                if(i>0 && letter(word[i-1]) && forms[1] && joining[word[i-1]-0x600][2]) prev=1;
                if(i+1<count && letter(word[i+1]) && forms[2] && joining[word[i+1]-0x600][1]) next=1;
                int contextual=forms[prev+2*next];
                cp=contextual?contextual:forms[0];
            } else if(cp=='(') cp=')';
            else if(cp==')') cp='(';
            dst=utf8(dst,(unsigned)cp);
        }
    }
    *dst=0;
    return node->visual=out;
}
