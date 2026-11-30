#ifndef PACOMMON_PACIMAGE_H
#define PACOMMON_PACIMAGE_H

#include <stdbool.h>
#include <stdint.h>

/* A picture file (PNG, JPEG, WebP, JPEG XL or AVIF, told apart by what the file starts with and not by its name) decoded to plain pixels, with
 * no library of a window or a drawing in the header.
 *
 * The pixels are 32-bit words 0xAARRGGBB, alpha premultiplied, in the byte order of the machine (little-endian only: Linux on x86 and ARM),
 * one row after another, `stride` bytes apart (always width * 4). That is, with no conversion and no copy, the same memory is:
 *   Wayland   WL_SHM_FORMAT_ARGB8888            (write it, or copy it row by row, into a wl_shm buffer)
 *   Cairo     CAIRO_FORMAT_ARGB32               cairo_image_surface_create_for_data(img.pixels, CAIRO_FORMAT_ARGB32, img.width, img.height, img.stride)
 *   Pixman    PIXMAN_a8r8g8b8                   pixman_image_create_bits(PIXMAN_a8r8g8b8, img.width, img.height, img.pixels, img.stride)
 * Cairo and Pixman images only look at the memory: free the image after destroying them. A picture without transparency has alpha 0xFF.
 * A JPEG is turned as the camera was held (EXIF), and an AVIF as its irot and imir say. Colors are taken as sRGB: no color profile is applied. */
typedef struct {
    int width, height;   /* pixels, at least 1 */
    int stride;          /* bytes from one row to the next */
    uint32_t *pixels;    /* height * stride bytes, from malloc */
} PacImage;

/* Decodes the first picture of the file at `path` into `out`. False (and `out` untouched) if it is not a picture of those kinds, is damaged,
 * is not a regular file, is over PACIMAGE_FILE_MAX bytes or has more than IMG_PIXELS_MAX pixels. An animation gives its first frame. */
bool pacimage_load(const char *path, PacImage *out);
/* Frees the pixels and clears the struct. Fine on a cleared one. */
void pacimage_free(PacImage *img);

#endif
