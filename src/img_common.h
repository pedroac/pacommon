#ifndef PACOMMON_IMG_COMMON_H
#define PACOMMON_IMG_COMMON_H

/* What gui_img.c (to a Cairo surface) and pacimage.c (to plain pixels) both do with a picture file: the size that is allowed, reading it,
 * a quiet libjpeg, the camera's orientation, and the first frame of an animated WebP. Only functions of their own file (static inline), so
 * that a tool has nothing more to compile or link. */

#include "tunables.h"
#include <setjmp.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <jpeglib.h>   /* after stdio.h and stdlib.h: it needs FILE and size_t */
#include <webp/decode.h>

static inline bool img_size_ok(uint64_t w, uint64_t h) { return w > 0 && h > 0 && w <= 65535 && h <= 65535 && w * h <= IMG_PIXELS_MAX; }

/* A regular file of 1 to `max` bytes, whole, from malloc; NULL for anything else. */
static inline uint8_t *img_read_file(const char *path, long long max, size_t *n) {
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > max) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t *d = malloc((size_t)st.st_size);
    size_t got = d ? fread(d, 1, (size_t)st.st_size, f) : 0;
    fclose(f);
    if (got != (size_t)st.st_size) { free(d); return NULL; }
    *n = got;
    return d;
}

/* ---- JPEG ---- */

struct img_jfail { struct jpeg_error_mgr mgr; jmp_buf back; };
static inline void img_jquiet(j_common_ptr c) { (void)c; }   /* a damaged file is not a message on the terminal */
static inline void img_jfail(j_common_ptr c) { longjmp(((struct img_jfail *)c->err)->back, 1); }
/* The error manager that comes back to setjmp(f->back) and says nothing. */
static inline struct jpeg_error_mgr *img_jerror(struct img_jfail *f) {
    jpeg_std_error(&f->mgr);
    f->mgr.error_exit = img_jfail;
    f->mgr.output_message = img_jquiet;
    return &f->mgr;
}

/* The orientation (1 to 8) that a camera wrote in the EXIF of a JPEG; 1 (as it is) if there is none or it is damaged. Every read is checked. */
static inline unsigned img_exif_orientation(const uint8_t *d, size_t n) {
    size_t at = 2;   /* after FF D8 */
    while (at + 4 <= n && d[at] == 0xFF) {
        unsigned marker = d[at + 1], len = (unsigned)(d[at + 2] << 8 | d[at + 3]);
        if (marker == 0xDA || marker == 0xD9 || len < 2 || at + 2 + len > n) break;   /* the picture itself starts: no more headers */
        const uint8_t *seg = d + at + 4;
        size_t sn = len - 2;
        if (marker == 0xE1 && sn >= 14 && memcmp(seg, "Exif\0\0", 6) == 0) {
            const uint8_t *tiff = seg + 6;
            size_t tn = sn - 6;
            bool le = tiff[0] == 'I' && tiff[1] == 'I';
            if (!le && !(tiff[0] == 'M' && tiff[1] == 'M')) return 1;
#define IMG_R16(p) (le ? (unsigned)((p)[0] | (p)[1] << 8) : (unsigned)((p)[0] << 8 | (p)[1]))
#define IMG_R32(p) (le ? (uint32_t)(p)[0] | (uint32_t)(p)[1] << 8 | (uint32_t)(p)[2] << 16 | (uint32_t)(p)[3] << 24 \
                       : (uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (uint32_t)(p)[3])
            if (IMG_R16(tiff + 2) != 42) return 1;
            uint32_t ifd = IMG_R32(tiff + 4);
            if (ifd > tn || tn - ifd < 2) return 1;
            unsigned count = IMG_R16(tiff + ifd);
            for (unsigned i = 0; i < count; i++) {
                size_t e = (size_t)ifd + 2 + (size_t)i * 12;
                if (e + 12 > tn) return 1;
                if (IMG_R16(tiff + e) == 0x0112) {
                    unsigned o = IMG_R16(tiff + e + 8);
                    return o >= 1 && o <= 8 ? o : 1;
                }
            }
            return 1;
#undef IMG_R16
#undef IMG_R32
        }
        at += 2 + len;
    }
    return 1;
}

/* The w x h pixels (32 bits each, `ss` bytes from row to row) turned as EXIF's `o` (2 to 8) says: 2 mirrored, 3 upside down, 4 mirrored the
 * other way, 5 to 8 turned a quarter, some of them mirrored too. dst is w x h for 2 to 4 and h x w for 5 to 8, `ds` bytes from row to row. */
static inline void img_turn(uint8_t *dst, size_t ds, const uint8_t *src, size_t ss, int w, int h, unsigned o) {
    int dw = o >= 5 ? h : w, dh = o >= 5 ? w : h;
    for (int y = 0; y < dh; y++) {
        for (int x = 0; x < dw; x++) {
            int sx, sy;
            switch (o) {
            case 2: sx = w - 1 - x; sy = y; break;
            case 3: sx = w - 1 - x; sy = h - 1 - y; break;
            case 4: sx = x; sy = h - 1 - y; break;
            case 5: sx = y; sy = x; break;
            case 6: sx = y; sy = h - 1 - x; break;
            case 7: sx = w - 1 - y; sy = h - 1 - x; break;
            default: sx = w - 1 - y; sy = x; break;   /* 8 */
            }
            memcpy(dst + (size_t)y * ds + (size_t)x * 4, src + (size_t)sy * ss + (size_t)sx * 4, 4);
        }
    }
}

/* ---- WebP ---- */

static inline uint32_t img_le24(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16; }
static inline void img_put24(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); }
static inline void img_put32(uint8_t *p, uint32_t v) { img_put24(p, v); p[3] = (uint8_t)(v >> 24); }

/* The first frame of an animated WebP, on its canvas of cw x ch BGRA premultiplied pixels (`stride` bytes from row to row) that the caller
 * cleared: what the frame does not cover stays transparent. libwebp's simple decoder does not read an animation (and libwebpdemux would be
 * one more library), so the first ANMF chunk is found here and given to the decoder as a still picture of its own. False if there is none or
 * anything in it does not fit. */
static inline bool img_webp_first_frame(const uint8_t *d, size_t n, uint8_t *dst, int stride, int cw, int ch) {
    size_t at = 12;   /* after "RIFF", the size and "WEBP" */
    uint32_t len = 0;
    for (;;) {
        if (at > n || n - at < 8) return false;
        len = img_le24(d + at + 4) | (uint32_t)d[at + 7] << 24;
        if (len > n - at - 8) return false;
        if (memcmp(d + at, "ANMF", 4) == 0) break;
        at += 8 + (size_t)len + (len & 1);   /* chunks start on even offsets */
    }
    if (len < 16) return false;
    const uint8_t *p = d + at + 8, *frame = p + 16;
    size_t fn = len - 16;
    uint32_t x = 2 * img_le24(p), y = 2 * img_le24(p + 3), w = img_le24(p + 6) + 1, h = img_le24(p + 9) + 1;
    if (x > (uint32_t)cw || w > (uint32_t)cw - x || y > (uint32_t)ch || h > (uint32_t)ch - y) return false;

    /* A frame with an ALPH chunk needs the extended header (VP8X) in front of it to be a picture. */
    bool alpha = fn >= 4 && memcmp(frame, "ALPH", 4) == 0;
    size_t head = 12 + (alpha ? 18 : 0);
    uint8_t *still = malloc(head + fn);
    if (!still) return false;
    memcpy(still, "RIFF", 4);
    img_put32(still + 4, (uint32_t)(head + fn - 8));
    memcpy(still + 8, "WEBP", 4);
    if (alpha) {
        memcpy(still + 12, "VP8X", 4);
        img_put32(still + 16, 10);
        img_put32(still + 20, 0x10);   /* has alpha */
        img_put24(still + 24, w - 1);
        img_put24(still + 27, h - 1);
    }
    memcpy(still + head, frame, fn);

    WebPDecoderConfig cfg;
    bool ok = false;
    /* The bitstream must be of the size the frame says: that size is what was checked against the canvas. */
    if (WebPInitDecoderConfig(&cfg) && WebPGetFeatures(still, head + fn, &cfg.input) == VP8_STATUS_OK &&
        (uint32_t)cfg.input.width == w && (uint32_t)cfg.input.height == h) {
        cfg.output.colorspace = MODE_bgrA;
        cfg.output.is_external_memory = 1;
        cfg.output.u.RGBA.rgba = dst + (size_t)y * (size_t)stride + (size_t)x * 4;
        cfg.output.u.RGBA.stride = stride;
        cfg.output.u.RGBA.size = (size_t)stride * (size_t)(h - 1) + (size_t)w * 4;
        ok = WebPDecode(still, head + fn, &cfg) == VP8_STATUS_OK;
        WebPFreeDecBuffer(&cfg.output);
    }
    free(still);
    return ok;
}

#endif
