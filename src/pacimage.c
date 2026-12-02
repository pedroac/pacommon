#define _GNU_SOURCE
#include "pacimage.h"
#include "img_common.h"
#include <avif/avif.h>
#include <jxl/decode.h>
#include <png.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the decoders write B, G, R, A bytes: that is ARGB32 words on a little-endian machine only");

/* An image with room for its pixels (not cleared: the decoder fills every one), or false if the size is not allowed or there is no memory. */
static bool alloc_image(PacImage *img, uint64_t w, uint64_t h) {
    if (!img_size_ok(w, h)) return false;
    img->width = (int)w;
    img->height = (int)h;
    img->stride = (int)w * 4;
    img->pixels = malloc((size_t)img->stride * (size_t)h);
    return img->pixels != NULL;
}

/* Bytes B, G, R and a straight alpha, or any alpha with what is not premultiplied yet, to premultiplied: what ARGB32 is. */
static void premultiply(uint8_t *px, size_t count) {
    for (size_t i = 0; i < count; i++, px += 4) {
        unsigned a = px[3];
        if (a == 255) continue;
        px[0] = (uint8_t)((px[0] * a + 127) / 255);
        px[1] = (uint8_t)((px[1] * a + 127) / 255);
        px[2] = (uint8_t)((px[2] * a + 127) / 255);
    }
}

/* ---- PNG ---- */

static bool decode_png(const uint8_t *data, size_t size, PacImage *out) {
    png_image p;
    memset(&p, 0, sizeof p);
    p.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&p, data, size)) { png_image_free(&p); return false; }
    p.format = PNG_FORMAT_BGRA;   /* 8 bits whatever the file has, straight alpha, bytes B, G, R, A */
    PacImage img = {0};
    if (!alloc_image(&img, p.width, p.height) || !png_image_finish_read(&p, NULL, img.pixels, img.stride, NULL)) {
        png_image_free(&p);
        free(img.pixels);
        return false;
    }
    png_image_free(&p);
    premultiply((uint8_t *)img.pixels, (size_t)img.width * (size_t)img.height);
    *out = img;
    return true;
}

/* ---- JPEG ---- */

static bool decode_jpeg(const uint8_t *data, size_t size, PacImage *out) {
    struct jpeg_decompress_struct cinfo;
    struct img_jfail fail;
    PacImage *volatile img = &(PacImage){0};   /* volatile: read after the longjmp */
    cinfo.err = img_jerror(&fail);
    if (setjmp(fail.back)) {
        jpeg_destroy_decompress(&cinfo);
        free(img->pixels);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, data, size);
    jpeg_read_header(&cinfo, TRUE);
    if (!img_size_ok(cinfo.image_width, cinfo.image_height)) longjmp(fail.back, 1);   /* before the decoder asks for memory */
    cinfo.out_color_space = JCS_EXT_BGRX;   /* ARGB32's byte order, with the unused byte 0xFF: opaque */
    jpeg_start_decompress(&cinfo);
    if (cinfo.output_components != 4 || !alloc_image(img, cinfo.output_width, cinfo.output_height)) longjmp(fail.back, 1);
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = (uint8_t *)img->pixels + (size_t)cinfo.output_scanline * (size_t)img->stride;
        jpeg_read_scanlines(&cinfo, &row, 1);
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    *out = *img;
    return true;
}

/* The image turned by EXIF's numbers (img_turn). Nothing to do for 1 or what is not 1 to 8; no memory leaves the image as it was. */
static void orient(PacImage *img, unsigned o) {
    if (o <= 1 || o > 8) return;
    int w = img->width, h = img->height;
    PacImage r = {0};
    if (!alloc_image(&r, (uint64_t)(o >= 5 ? h : w), (uint64_t)(o >= 5 ? w : h))) { free(r.pixels); return; }
    img_turn((uint8_t *)r.pixels, (size_t)r.stride, (const uint8_t *)img->pixels, (size_t)img->stride, w, h, o);
    free(img->pixels);
    *img = r;
}

/* ---- WebP ---- */

static bool decode_webp(const uint8_t *data, size_t size, PacImage *out) {
    WebPDecoderConfig cfg;
    if (!WebPInitDecoderConfig(&cfg) || WebPGetFeatures(data, size, &cfg.input) != VP8_STATUS_OK) return false;
    PacImage img = {0};
    if (!alloc_image(&img, (uint64_t)cfg.input.width, (uint64_t)cfg.input.height)) { free(img.pixels); return false; }
    if (cfg.input.has_animation) {   /* its first frame */
        memset(img.pixels, 0, (size_t)img.stride * (size_t)img.height);
        if (!img_webp_first_frame(data, size, (uint8_t *)img.pixels, img.stride, img.width, img.height)) { free(img.pixels); return false; }
        *out = img;
        return true;
    }
    cfg.output.colorspace = MODE_bgrA;   /* B, G, R, premultiplied A */
    cfg.output.is_external_memory = 1;
    cfg.output.u.RGBA.rgba = (uint8_t *)img.pixels;
    cfg.output.u.RGBA.stride = img.stride;
    cfg.output.u.RGBA.size = (size_t)img.stride * (size_t)img.height;
    VP8StatusCode rc = WebPDecode(data, size, &cfg);
    WebPFreeDecBuffer(&cfg.output);
    if (rc != VP8_STATUS_OK) { free(img.pixels); return false; }
    *out = img;
    return true;
}

/* ---- JPEG XL ---- */

static bool decode_jxl(const uint8_t *data, size_t size, PacImage *out) {
    JxlDecoder *dec = JxlDecoderCreate(NULL);
    if (!dec) return false;
    PacImage img = {0};
    unsigned orientation = 1;
    bool ok = false;
    JxlPixelFormat fmt = { .num_channels = 4, .data_type = JXL_TYPE_UINT8, .endianness = JXL_NATIVE_ENDIAN, .align = 0 };
    if (JxlDecoderSubscribeEvents(dec, JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS ||
        JxlDecoderSetKeepOrientation(dec, JXL_TRUE) != JXL_DEC_SUCCESS ||   /* turned here, by the same code as a JPEG */
        JxlDecoderSetInput(dec, data, size) != JXL_DEC_SUCCESS)
        goto done;
    JxlDecoderCloseInput(dec);
    for (;;) {
        JxlDecoderStatus st = JxlDecoderProcessInput(dec);
        if (st == JXL_DEC_BASIC_INFO) {
            JxlBasicInfo info;
            if (JxlDecoderGetBasicInfo(dec, &info) != JXL_DEC_SUCCESS || !alloc_image(&img, info.xsize, info.ysize)) goto done;
            orientation = (unsigned)info.orientation;
        } else if (st == JXL_DEC_NEED_IMAGE_OUT_BUFFER) {
            size_t need = 0;
            if (!img.pixels || JxlDecoderImageOutBufferSize(dec, &fmt, &need) != JXL_DEC_SUCCESS || need != (size_t)img.stride * (size_t)img.height ||
                JxlDecoderSetImageOutBuffer(dec, &fmt, img.pixels, need) != JXL_DEC_SUCCESS)
                goto done;
        } else if (st == JXL_DEC_FULL_IMAGE) {   /* the first frame is the picture: no need to go on */
            break;
        } else {
            goto done;   /* an error, or the file ended too soon */
        }
    }
    /* R, G, B, straight A bytes to B, G, R, premultiplied A */
    uint8_t *px = (uint8_t *)img.pixels;
    for (size_t i = 0, n = (size_t)img.width * (size_t)img.height; i < n; i++, px += 4) {
        uint8_t t = px[0];
        px[0] = px[2];
        px[2] = t;
    }
    premultiply((uint8_t *)img.pixels, (size_t)img.width * (size_t)img.height);
    orient(&img, orientation);
    *out = img;
    ok = true;
done:
    JxlDecoderDestroy(dec);
    if (!ok) free(img.pixels);
    return ok;
}

/* ---- AVIF ---- */

static bool decode_avif(const uint8_t *data, size_t size, PacImage *out) {
    avifDecoder *dec = avifDecoderCreate();
    if (!dec) return false;
    PacImage img = {0};
    bool ok = false;
    dec->imageSizeLimit = IMG_PIXELS_MAX;
    dec->imageDimensionLimit = 65535;
    dec->maxThreads = 4;
    if (avifDecoderSetIOMemory(dec, data, size) != AVIF_RESULT_OK || avifDecoderParse(dec) != AVIF_RESULT_OK ||
        avifDecoderNextImage(dec) != AVIF_RESULT_OK || !alloc_image(&img, dec->image->width, dec->image->height))
        goto done;
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, dec->image);
    rgb.format = AVIF_RGB_FORMAT_BGRA;
    rgb.depth = 8;
    rgb.alphaPremultiplied = AVIF_TRUE;
    rgb.maxThreads = dec->maxThreads;
    rgb.pixels = (uint8_t *)img.pixels;   /* converted right into the image */
    rgb.rowBytes = (uint32_t)img.stride;
    if (avifImageYUVToRGB(dec->image, &rgb) != AVIF_RESULT_OK) goto done;
    /* Turned by what the file says, the rotation (anticlockwise) first and then the mirror: EXIF's 1, 8, 3 and 6 are 0, 90, 180 and 270 degrees
     * anticlockwise, and 4 and 2 are a flip of top and bottom, and of left and right. */
    if (dec->image->transformFlags & AVIF_TRANSFORM_IROT) {
        static const unsigned rotation[4] = { 1, 8, 3, 6 };
        orient(&img, rotation[dec->image->irot.angle & 3]);
    }
    if (dec->image->transformFlags & AVIF_TRANSFORM_IMIR) orient(&img, dec->image->imir.axis ? 2 : 4);
    *out = img;
    ok = true;
done:
    avifDecoderDestroy(dec);
    if (!ok) free(img.pixels);
    return ok;
}

/* ---- any ---- */

bool pacimage_load(const char *path, PacImage *out) {
    size_t n = 0;
    uint8_t *d = img_read_file(path, PACIMAGE_FILE_MAX, &n);
    if (!d) return false;
    bool ok = false;
    if (n >= 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0) ok = decode_png(d, n, out);
    else if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        ok = decode_jpeg(d, n, out);
        if (ok) orient(out, img_exif_orientation(d, n));
    } else if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0) ok = decode_webp(d, n, out);
    else if (JxlSignatureCheck(d, n) >= JXL_SIG_CODESTREAM) ok = decode_jxl(d, n, out);
    else if (avifPeekCompatibleFileType(&(avifROData){ .data = d, .size = n })) ok = decode_avif(d, n, out);
    free(d);
    return ok;
}

void pacimage_free(PacImage *img) {
    free(img->pixels);
    memset(img, 0, sizeof *img);
}
