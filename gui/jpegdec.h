/* ============================================================
 *  HMH OS - jpegdec.h : in-memory JPEG decoder (libjpeg-turbo)
 *
 *  A deliberately small wrapper around libjpeg-turbo, which is
 *  linked statically into hmh-gui (/usr/lib/libjpeg.a).
 *
 *  Decoding happens entirely in memory: an http:// body (or one
 *  multipart/x-mixed-replace frame) goes in, a tightly packed
 *  24-bit RGB image comes out.  Baseline and progressive JPEGs are
 *  both handled (libjpeg does the hard part); grey and CMYK sources
 *  are expanded to RGB.  Output is capped at JPEGDEC_MAX_W x
 *  JPEGDEC_MAX_H so a hostile header cannot make the decoder
 *  allocate gigabytes.
 *
 *  Corrupt, truncated or non-JPEG input never crashes the caller:
 *  every libjpeg error longjmps out of the decode loop.
 * ============================================================ */
#ifndef HMH_JPEGDEC_H
#define HMH_JPEGDEC_H

#include <stddef.h>

/* hard caps for a decoded frame (the GUI framebuffer is smaller) */
#define JPEGDEC_MAX_W 2560
#define JPEGDEC_MAX_H 1440

/* return codes */
#define JPEGDEC_OK       0
#define JPEGDEC_ERROR   -1   /* not a JPEG, corrupt or truncated      */
#define JPEGDEC_TOO_BIG -2   /* valid header, but over the caps above */

/* Decode `data` into a newly allocated RGB buffer:
 *   *w, *h   - decoded dimensions on success
 *   *rgb     - malloc'ed w*h*3 bytes, row major, 8 bit per channel;
 *              the caller owns it and must free() it.
 * Returns JPEGDEC_OK on success, JPEGDEC_ERROR / JPEGDEC_TOO_BIG on
 * failure (nothing to free in that case). */
int jpeg_decode_rgb(const unsigned char *data, size_t len,
                    int *w, int *h, unsigned char **rgb);

/* Same, but reuses a caller-owned buffer across frames so a live
 * stream does not malloc 1 MB ten times per second:
 *   *rgb / *cap - previous buffer and its capacity (may be NULL/0).
 *                 On success *rgb points at a buffer of at least
 *                 w*h*3 bytes that the caller keeps and frees later.
 *                 On failure the old buffer is left allocated for
 *                 the next attempt.
 * The caller must free(*rgb) when done. */
int jpeg_decode_rgb_reuse(const unsigned char *data, size_t len,
                          int *w, int *h, unsigned char **rgb, size_t *cap);

/* Web frames use the native x86 XRGB8888 layout (4 bytes/pixel). */
int jpeg_decode_bgrx_reuse(const unsigned char *data, size_t len,
                           int *w, int *h, unsigned char **buf, size_t *cap);

/* Read just the SOF header: cheap size probe used by the stream
 * player to reject oversized frames before decoding them.
 * The decoded width and height are filled in even for JPEGDEC_TOO_BIG. */
int jpeg_peek_size(const unsigned char *data, size_t len, int *w, int *h);

#endif /* HMH_JPEGDEC_H */
