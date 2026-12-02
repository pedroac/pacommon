#define _GNU_SOURCE
#include "gui_img.h"
#include "img_common.h"
#include <string.h>
#include <strings.h>

bool img_picture_name(const char *name) {
    if (!name || name[0] == '.') return false;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) return false;
    return !strcasecmp(dot, ".png") || !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg") || !strcasecmp(dot, ".webp");
}

/* ---- JPEG ---- */

static cairo_surface_t *decode_jpeg(const uint8_t *data, size_t size, int want) {
    struct jpeg_decompress_struct cinfo;
    struct img_jfail fail;
    cairo_surface_t *volatile surf = NULL;
    cinfo.err = img_jerror(&fail);
    if (setjmp(fail.back)) {
        jpeg_destroy_decompress(&cinfo);
        if (surf) cairo_surface_destroy(surf);
        return NULL;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, size);
    jpeg_read_header(&cinfo, TRUE);
    if (!img_size_ok(cinfo.image_width, cinfo.image_height)) longjmp(fail.back, 1);
    cinfo.out_color_space = JCS_EXT_BGRX;   /* what cairo's ARGB32 is in memory, with the unused byte 0xFF: opaque */
    if (want > 0) {   /* the smallest picture that is still big enough: 1/2, 1/4 or 1/8 of it, made by the decoder itself */
        unsigned short_side = cinfo.image_width < cinfo.image_height ? cinfo.image_width : cinfo.image_height;
        unsigned d = 1;
        while (d < 8 && short_side / (d * 2) >= (unsigned)want) d *= 2;
        cinfo.scale_num = 1;
        cinfo.scale_denom = d;
    }
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_components != 4) longjmp(fail.back, 1);
    surf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, (int)cinfo.output_width, (int)cinfo.output_height);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) longjmp(fail.back, 1);
    unsigned char *px = cairo_image_surface_get_data(surf);
    int stride = cairo_image_surface_get_stride(surf);
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = px + (size_t)cinfo.output_scanline * (size_t)stride;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    cairo_surface_mark_dirty(surf);
    return surf;
}

/* The surface turned as the camera was held (img_turn): a new one, and the old one is gone. The same one if there is nothing to do or no
 * memory. */
static cairo_surface_t *orient(cairo_surface_t *s, unsigned o) {
    if (o <= 1 || o > 8) return s;
    int w = cairo_image_surface_get_width(s), h = cairo_image_surface_get_height(s);
    cairo_surface_t *r = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, o >= 5 ? h : w, o >= 5 ? w : h);
    if (cairo_surface_status(r) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(r); return s; }
    cairo_surface_flush(s);
    img_turn(cairo_image_surface_get_data(r), (size_t)cairo_image_surface_get_stride(r), cairo_image_surface_get_data(s),
             (size_t)cairo_image_surface_get_stride(s), w, h, o);
    cairo_surface_mark_dirty(r);
    cairo_surface_destroy(s);
    return r;
}

/* ---- WebP ---- */

static cairo_surface_t *decode_webp(const uint8_t *data, size_t size, int want) {
    WebPDecoderConfig cfg;
    if (!WebPInitDecoderConfig(&cfg) || WebPGetFeatures(data, size, &cfg.input) != VP8_STATUS_OK) return NULL;
    int w = cfg.input.width, h = cfg.input.height;
    if (!img_size_ok((uint64_t)w, (uint64_t)h)) return NULL;
    if (cfg.input.has_animation) {   /* its first frame, whole */
        cairo_surface_t *first = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);   /* cleared by cairo */
        if (cairo_surface_status(first) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(first); return NULL; }
        cairo_surface_flush(first);
        if (!img_webp_first_frame(data, size, cairo_image_surface_get_data(first), cairo_image_surface_get_stride(first), w, h)) {
            cairo_surface_destroy(first);
            return NULL;
        }
        cairo_surface_mark_dirty(first);
        return first;
    }
    int short_side = w < h ? w : h;
    if (want > 0 && short_side > want * 2) {   /* scaled while it is decoded: never less than `want` on the short side */
        cfg.options.use_scaling = 1;
        cfg.options.scaled_width = (int)((int64_t)w * want / short_side);
        cfg.options.scaled_height = (int)((int64_t)h * want / short_side);
        if (cfg.options.scaled_width < 1) cfg.options.scaled_width = 1;
        if (cfg.options.scaled_height < 1) cfg.options.scaled_height = 1;
        w = cfg.options.scaled_width;
        h = cfg.options.scaled_height;
    }
    cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) { cairo_surface_destroy(surf); return NULL; }
    int stride = cairo_image_surface_get_stride(surf);
    cfg.output.colorspace = MODE_bgrA;   /* B, G, R, premultiplied A: cairo's ARGB32 on a little-endian machine */
    cfg.output.is_external_memory = 1;
    cfg.output.u.RGBA.rgba = cairo_image_surface_get_data(surf);
    cfg.output.u.RGBA.stride = stride;
    cfg.output.u.RGBA.size = (size_t)stride * (size_t)h;
    cairo_surface_flush(surf);
    VP8StatusCode rc = WebPDecode(data, size, &cfg);
    WebPFreeDecBuffer(&cfg.output);
    if (rc != VP8_STATUS_OK) { cairo_surface_destroy(surf); return NULL; }
    cairo_surface_mark_dirty(surf);
    return surf;
}

/* ---- any ---- */

typedef struct { const uint8_t *p; size_t len, pos; } MemPng;

static cairo_status_t mem_png_read(void *closure, unsigned char *data, unsigned int n) {
    MemPng *m = closure;
    if (m->len - m->pos < n) return CAIRO_STATUS_READ_ERROR;
    memcpy(data, m->p + m->pos, n);
    m->pos += n;
    return CAIRO_STATUS_SUCCESS;
}

/* A PNG from memory, but only if the size its header (IHDR, bytes 16 to 23) gives is allowed: cairo allocates for the whole picture
 * before it returns, so a small file that says 30000 x 30000 must be refused first. */
static cairo_surface_t *decode_png(const uint8_t *d, size_t n) {
    if (n < 24) return NULL;
    uint64_t w = (uint64_t)d[16] << 24 | d[17] << 16 | d[18] << 8 | d[19];
    uint64_t h = (uint64_t)d[20] << 24 | d[21] << 16 | d[22] << 8 | d[23];
    if (!img_size_ok(w, h)) return NULL;
    MemPng m = { d, n, 0 };
    return cairo_image_surface_create_from_png_stream(mem_png_read, &m);
}

static cairo_surface_t *finish_png(cairo_surface_t *s) {
    if (!s) return NULL;
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS || cairo_image_surface_get_width(s) < 1 || cairo_image_surface_get_height(s) < 1 ||
        !img_size_ok((uint64_t)cairo_image_surface_get_width(s), (uint64_t)cairo_image_surface_get_height(s))) {
        cairo_surface_destroy(s);
        return NULL;
    }
    return s;
}

cairo_surface_t *img_load(const char *path, int want) {
    size_t n = 0;
    uint8_t *d = img_read_file(path, IMG_FILE_MAX, &n);
    if (!d) return NULL;
    cairo_surface_t *s = NULL;
    if (n >= 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0) s = finish_png(decode_png(d, n));
    else if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        s = decode_jpeg(d, n, want);
        if (s) s = orient(s, img_exif_orientation(d, n));
    } else if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0) s = decode_webp(d, n, want);
    free(d);
    return s;
}
