#ifndef WAVE_ORIENT_H
#define WAVE_ORIENT_H
#include <stdint.h>
#include <stddef.h>
enum { TURN_XY=1, MIRROR_X=2, MIRROR_Y=4 };
/* Interpret the orthogonal part of an ISO BMFF display matrix. */
int wave_orientation(const int32_t matrix[9]);
/* Distinct buffers. Width and height are measured at the source. */
void wave_orient_plane(uint8_t *dst,ptrdiff_t ds,const uint8_t *src,ptrdiff_t ss,
                       int w,int h,int bytes,int mode);
#endif
