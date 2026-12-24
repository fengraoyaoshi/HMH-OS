/* External SVG icons use the same path renderer as an inline SVG. Treat the
 * file as an image only. No nested navigation, scripts or URL loading. */
#include "stream.h"
#include "wave_doc.h"
#include <stdlib.h>
#include <string.h>

int stream_vector(Stream *input,WaveShared *m)
{
    m->result=W_PAGE;
    if(!stream_document(input)) return 0;
    WDocument d={0};
    int ok=0;
    if(!wave_parse(&d,m->final_url,m->data.html,0)) goto done;
    WNode *n=d.root->first;
    while(n && wave_tag(n,"#text")) n=n->next;
    if(!wave_tag(n,"svg")) goto done;
    double ratio=wave_svg_ratio(n);
    int w=w_min(512,m->maxw);
    int h=w_max(1,(int)(w/ratio+.5));
    if(h>m->maxh || h>512) {
        h=w_min(512,m->maxh);
        w=w_max(1,(int)(h*ratio+.5));
    }
    const WaveFrame *f=wave_svg_paint(&d,n,w,h,0);
    if(!f) goto done;
    m->result=W_IMAGE;
    memcpy(m->data.pixels[0],f->pixels,(size_t)f->w*f->h*4);
    m->w=m->frame[0].w=m->input_w=f->w;
    m->h=m->frame[0].h=m->input_h=f->h;
    m->frame[0].format=WF_BGRA;
    m->decoded=1;m->tracks=WT_VIDEO;m->published=1;
    ok=1;
done:
    wave_release(&d);
    return ok?1:fail(m,"Cannot render this SVG");
}
