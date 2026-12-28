#ifndef HMH_TEXT_METRICS_H
#define HMH_TEXT_METRICS_H
#include "gui.h"
enum WText { W_BOLD=1, W_UNDERLINE=2, W_PRE=4, W_ITALIC=8, W_MONO=16, W_STRIKE=32, W_RTL=64 };
int ui_codepoint(const char **p);
int ui_advance(int cp,int px,int flags);
int ui_measure(const char *s,int px,int flags);
void ui_text(Canvas *c,int x,int y,const char *s,size_t length,unsigned fg,int px,int flags);
void ui_label(Canvas *c,int x,int y,int maxw,const char *s,unsigned fg,int px,int flags);
void ui_font_free(void);
#endif
