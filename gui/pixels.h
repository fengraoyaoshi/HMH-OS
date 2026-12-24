/* Public row API. Inputs are 0x00RRGGBB. Widths need not be vector-aligned.
 * Each destination must span count elements. The two rows in mix may
 * equal dst exactly, but must not partially overlap it. */
#ifndef HMH_PIXELS_H
#define HMH_PIXELS_H
#include <stdint.h>
#include <stddef.h>
void pix_tint(uint32_t *dst, size_t count, uint32_t rgb, unsigned alpha);
void pix_mix(uint32_t *dst, const uint32_t *back, const uint32_t *front,
             size_t count, unsigned alpha);
void pix_rgb565(uint16_t *dst, const uint32_t *src, size_t count);
/* First output is an even x. Each source has count/2 + 1 pixels.
 * When bottom is non-NULL the two expanded rows are averaged vertically. */
void pix_expand(uint32_t *dst, const uint32_t *top, const uint32_t *bottom,
                size_t count);

/* Horizontal bilinear taps. Each pair idx and idx+1 names two valid
 * source pixels, with a fixed point weight in [0,256]. Alpha is retained. */
typedef struct { uint32_t idx,t; } PixTap;
void pix_resample(uint32_t *,const uint32_t *,const PixTap *,size_t);
void ref_resample(uint32_t *,const uint32_t *,const PixTap *,size_t);

/* Vertical interpolation of two BGRA rows, t in [0,256]. The photo
 * path also composites the interpolated opacity onto the RGB destination. */
void pix_present(uint32_t *,const uint32_t *,const uint32_t *,size_t,unsigned t,int photo);
void ref_present(uint32_t *,const uint32_t *,const uint32_t *,size_t,unsigned t,int photo);

void pix_bgr24(uint8_t *,const uint32_t *,size_t);
void ref_bgr24(uint8_t *,const uint32_t *,size_t);
void pix_glyph(uint32_t *,const uint8_t *,size_t,uint32_t);
void ref_glyph(uint32_t *,const uint8_t *,size_t,uint32_t);

/* Limited-range planar Y'CbCr 4:2:0. Plane pointers are at the start
 * of each source row, x can be odd. Nonzero hd selects the BT.709 matrix. */
void pix_double(uint32_t *,const uint32_t *,size_t);
void pix_yuv420(uint32_t *,const uint8_t *,const uint8_t *,const uint8_t *,
                size_t x,size_t count,int hd);
void ref_yuv420(uint32_t *,const uint8_t *,const uint8_t *,const uint8_t *,
                size_t x,size_t count,int hd);

/* Q20 phase and signed per-pixel step. Positions outside [0,1] clamp
 * to the first or last color. This API draws XRGB rows. */
#define PIX_ONE (1<<20)
void pix_ramp(uint32_t *,size_t,uint32_t,uint32_t,int,int);
void ref_ramp(uint32_t *,size_t,uint32_t,uint32_t,int,int);

/* Exposed to the differential test and the benchmark. */
void ref_tint(uint32_t *, size_t, uint32_t, unsigned);
void ref_mix(uint32_t *, const uint32_t *, const uint32_t *, size_t, unsigned);
void ref_rgb565(uint16_t *, const uint32_t *, size_t);
void ref_expand(uint32_t *, const uint32_t *, const uint32_t *, size_t);
#endif
