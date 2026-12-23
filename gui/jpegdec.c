/* ============================================================
 *  HMH OS - jpegdec.c : in-memory JPEG -> 24-bit RGB decoder
 *
 *  Wrapper around libjpeg-turbo.  Everything the GUI needs is
 *  here: size probe, one-shot decode and a buffer-reusing decode
 *  for live streams.
 *
 *  No libjpeg output ever reaches the console (the OS has a
 *  framebuffer, not a terminal), and every libjpeg error is
 *  turned into a longjmp so truncated network data cannot abort
 *  the whole GUI.
 * ============================================================ */
#include "jpegdec.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <jpeglib.h>

/* libjpeg error manager that unwinds to our setjmp() instead of
 * calling exit().  output_message is silenced: a corrupt frame is
 * a normal event for a streaming client, not a reason to spam the
 * console. */
typedef struct JpegErr {
    struct jpeg_error_mgr pub;
    jmp_buf jb;
} JpegErr;

static void dec_error_exit(j_common_ptr cinfo)
{
    JpegErr *e = (JpegErr *)cinfo->err;
    longjmp(e->jb, 1);
}

static void dec_output_message(j_common_ptr cinfo)
{
    (void)cinfo;
}

static void dec_init(j_common_ptr cinfo, JpegErr *e)
{
    memset(e, 0, sizeof *e);
    cinfo->err = jpeg_std_error(&e->pub);
    e->pub.error_exit = dec_error_exit;
    e->pub.output_message = dec_output_message;
}

/* Shared header read.  Returns JPEGDEC_OK / JPEGDEC_TOO_BIG /
 * JPEGDEC_ERROR; on OK the caller still owns the open cinfo. */
static int dec_read_header(struct jpeg_decompress_struct *cinfo,
                           const unsigned char *data, size_t len,
                           int *w, int *h)
{
    *w = *h = 0;
    if (!data || len < 4) return JPEGDEC_ERROR;
    jpeg_create_decompress(cinfo);
    jpeg_mem_src(cinfo, data, (unsigned long)len);
    if (jpeg_read_header(cinfo, TRUE) != JPEG_HEADER_OK) return JPEGDEC_ERROR;
    {
        long iw = (long)cinfo->image_width;
        long ih = (long)cinfo->image_height;
        if (iw <= 0 || ih <= 0) return JPEGDEC_ERROR;
        *w = (int)iw;
        *h = (int)ih;
        if (iw > JPEGDEC_MAX_W || ih > JPEGDEC_MAX_H) return JPEGDEC_TOO_BIG;
    }
    return JPEGDEC_OK;
}

int jpeg_peek_size(const unsigned char *data, size_t len, int *w, int *h)
{
    struct jpeg_decompress_struct *cinfo;
    JpegErr jerr;
    int rc;

    if (!w || !h) return JPEGDEC_ERROR;
    *w = *h = 0;
    cinfo = (struct jpeg_decompress_struct *)calloc(1, sizeof *cinfo);
    if (!cinfo) return JPEGDEC_ERROR;
    dec_init((j_common_ptr)cinfo, &jerr);
    if (setjmp(jerr.jb)) {
        jpeg_destroy_decompress(cinfo);
        free(cinfo);
        *w = *h = 0;
        return JPEGDEC_ERROR;
    }
    rc = dec_read_header(cinfo, data, len, w, h);
    jpeg_destroy_decompress(cinfo);
    free(cinfo);
    if (rc != JPEGDEC_OK) *w = *h = 0;
    return rc;
}

/* Convert one non-RGB scanline to packed RGB.  libjpeg normally
 * writes RGB itself when out_color_space is JCS_RGB; the 1- and
 * 4-component cases are defensive fallbacks for exotic files. */
static void dec_row_to_rgb(const unsigned char *src, unsigned char *dst,
                           int width, int comps)
{
    int x;

    if (comps == 1) {
        for (x = 0; x < width; x++) {
            unsigned char v = src[(size_t)x];
            dst[0] = v;
            dst[1] = v;
            dst[2] = v;
            dst += 3;
        }
    } else if (comps == 4) {
        /* CMYK: R = 255 - min(255, C+K), same for G and B. */
        for (x = 0; x < width; x++) {
            const unsigned char *p = src + (size_t)x * 4;
            int k = p[3];
            int c = p[0] + k;
            int m = p[1] + k;
            int y = p[2] + k;
            if (c > 255) c = 255;
            if (m > 255) m = 255;
            if (y > 255) y = 255;
            dst[0] = (unsigned char)(255 - c);
            dst[1] = (unsigned char)(255 - m);
            dst[2] = (unsigned char)(255 - y);
            dst += 3;
        }
    }
}

static int decode_reuse(int bgrx, const unsigned char *data, size_t len,
                          int *w, int *h, unsigned char **rgb, size_t *cap)
{
    struct jpeg_decompress_struct *cinfo;
    JpegErr jerr;
    unsigned char rowbuf[JPEGDEC_MAX_W * 4];
    unsigned char *out = NULL;
    int ow = 0, oh = 0, oc = 0;
    int rc = JPEGDEC_ERROR;

    if (!w || !h || !rgb || !cap) return JPEGDEC_ERROR;
    *w = *h = 0;
    cinfo = (struct jpeg_decompress_struct *)calloc(1, sizeof *cinfo);
    if (!cinfo) return JPEGDEC_ERROR;
    dec_init((j_common_ptr)cinfo, &jerr);
    if (setjmp(jerr.jb)) {
        /* corrupted / truncated data: unwind, keep *rgb for reuse */
        jpeg_destroy_decompress(cinfo);
        free(cinfo);
        *w = *h = 0;
        return JPEGDEC_ERROR;
    }

    rc = dec_read_header(cinfo, data, len, w, h);
    if (rc != JPEGDEC_OK) goto done;

    cinfo->out_color_space = bgrx ? JCS_EXT_BGRX : JCS_RGB;
    if (bgrx) cinfo->do_fancy_upsampling = FALSE;
    jpeg_start_decompress(cinfo);
    ow = (int)cinfo->output_width;
    oh = (int)cinfo->output_height;
    oc = (int)cinfo->output_components;
    if (ow <= 0 || oh <= 0 || ow > JPEGDEC_MAX_W || oh > JPEGDEC_MAX_H ||
        (bgrx ? oc != 4 : (oc != 1 && oc != 3 && oc != 4))) {
        rc = JPEGDEC_ERROR;
        goto done;
    }

    {
        size_t need = (size_t)ow * (size_t)oh * (bgrx ? 4 : 3);
        if (*rgb && *cap >= need) {
            out = *rgb;
        } else {
            unsigned char *nf = (unsigned char *)malloc(need);
            if (!nf) {
                rc = JPEGDEC_ERROR;
                goto done;
            }
            free(*rgb);
            *rgb = nf;
            *cap = need;
            out = nf;
        }
    }

    while (cinfo->output_scanline < cinfo->output_height) {
        size_t row = (size_t)cinfo->output_scanline;
        if (bgrx || oc == 3) {
            JSAMPROW rp = out + row * (size_t)ow * oc;
            if (jpeg_read_scanlines(cinfo, &rp, 1) == 0) {
                rc = JPEGDEC_ERROR;
                goto done;
            }
        } else {
            JSAMPROW rp = rowbuf;
            if (jpeg_read_scanlines(cinfo, &rp, 1) == 0) {
                rc = JPEGDEC_ERROR;
                goto done;
            }
            dec_row_to_rgb(rowbuf, out + row * (size_t)ow * 3, ow, oc);
        }
    }
    if (jpeg_finish_decompress(cinfo) != TRUE) {
        rc = JPEGDEC_ERROR;
        goto done;
    }
    *w = ow;
    *h = oh;
    rc = JPEGDEC_OK;

done:
    jpeg_destroy_decompress(cinfo);
    free(cinfo);
    return rc;
}

int jpeg_decode_rgb_reuse(const unsigned char *data, size_t len, int *w, int *h,
                          unsigned char **buf, size_t *cap)
{
    return decode_reuse(0, data, len, w, h, buf, cap);
}

int jpeg_decode_bgrx_reuse(const unsigned char *data, size_t len, int *w, int *h,
                           unsigned char **buf, size_t *cap)
{
    return decode_reuse(1, data, len, w, h, buf, cap);
}

int jpeg_decode_rgb(const unsigned char *data, size_t len,
                    int *w, int *h, unsigned char **rgb)
{
    unsigned char *buf = NULL;
    size_t cap = 0;
    int rc;

    if (!rgb) return JPEGDEC_ERROR;
    *rgb = NULL;
    rc = jpeg_decode_rgb_reuse(data, len, w, h, &buf, &cap);
    if (rc == JPEGDEC_OK) *rgb = buf;
    else free(buf);
    return rc;
}
