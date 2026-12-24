#ifndef HMH_SCANOUT_H
#define HMH_SCANOUT_H
#include "gui.h"
#include <stddef.h>
#include <stdint.h>

typedef struct {
    void *pixels;
    int count;                       /* -1 means the whole surface is stale */
    GuiDamage dirty[4];
} ScanBuffer;
typedef struct { ScanBuffer back[2]; } ScanHistory;
typedef struct {
    uint8_t *pixels;
    size_t pitch;
    int x,y,w,h,bpp;
    const int *xmap;                  /* floor(x * srcWidth / width) */
} ScanSurface;

/* Clear ScanHistory when changing modes, pitches, offsets or mappings.
 * A zero rectangle count denotes a fresh desktop frame, not a skipped one. */
size_t scan_present(ScanHistory *history,ScanSurface dst,const uint32_t *src,
                    int sw,int sh,const GuiDamage *changes,int count);
#endif
