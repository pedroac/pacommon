/* Tests for pacimage: every format, the alpha, the turning, and files that are not pictures. Run from the tests' parent folder (make test). */
#include "pacimage.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t px(const PacImage *i, int x, int y) { return *(const uint32_t *)((const uint8_t *)i->pixels + (size_t)y * (size_t)i->stride + (size_t)x * 4); }
static int near_ch(uint32_t v, int shift, int want, int tol) { int got = (int)((v >> shift) & 255); return abs(got - want) <= tol; }
/* The pixel is (a, r, g, b) give or take `tol` (lossy files). */
static bool is(uint32_t v, int a, int r, int g, int b, int tol) {
    return near_ch(v, 24, a, tol) && near_ch(v, 16, r, tol) && near_ch(v, 8, g, tol) && near_ch(v, 0, b, tol);
}

/* base.*: 16x8, red on the left half and blue on the right, opaque. half.*: the same at 50% alpha. */
static void check_base(const char *file, int tol) {
    PacImage img = {0};
    char path[128];
    snprintf(path, sizeof path, "tests/images/%s", file);
    CHECK(pacimage_load(path, &img), "%s did not load", file);
    if (!img.pixels) return;
    CHECK(img.width == 16 && img.height == 8 && img.stride == 64, "%s is %dx%d, stride %d", file, img.width, img.height, img.stride);
    CHECK(is(px(&img, 3, 4), 255, 255, 0, 0, tol), "%s left is %08x", file, px(&img, 3, 4));
    CHECK(is(px(&img, 12, 4), 255, 0, 0, 255, tol), "%s right is %08x", file, px(&img, 12, 4));
    pacimage_free(&img);
    CHECK(img.pixels == NULL && img.width == 0, "%s not cleared", file);
}

static void check_half(const char *file) {
    PacImage img = {0};
    char path[128];
    snprintf(path, sizeof path, "tests/images/%s", file);
    CHECK(pacimage_load(path, &img), "%s did not load", file);
    if (!img.pixels) return;
    uint32_t l = px(&img, 3, 4), r = px(&img, 12, 4);
    /* premultiplied: 50% alpha, so the red of red is about 128 and no other color is there */
    CHECK(near_ch(l, 24, 128, 2) && near_ch(l, 16, 128, 3) && near_ch(l, 8, 0, 1) && near_ch(l, 0, 0, 1), "%s left %08x", file, l);
    CHECK(near_ch(r, 24, 128, 2) && near_ch(r, 16, 0, 1) && near_ch(r, 8, 0, 1) && near_ch(r, 0, 128, 3), "%s right %08x", file, r);
    pacimage_free(&img);
}

static void check_turned(const char *file, bool red_on_top) {
    PacImage img = {0};
    char path[128];
    snprintf(path, sizeof path, "tests/images/%s", file);
    CHECK(pacimage_load(path, &img), "%s did not load", file);
    if (!img.pixels) return;
    CHECK(img.width == 8 && img.height == 16, "%s is %dx%d, not turned", file, img.width, img.height);
    uint32_t top = px(&img, 4, 3), bottom = px(&img, 4, 12);
    CHECK(is(top, 255, red_on_top ? 255 : 0, 0, red_on_top ? 0 : 255, 8), "%s top %08x", file, top);
    CHECK(is(bottom, 255, red_on_top ? 0 : 255, 0, red_on_top ? 255 : 0, 8), "%s bottom %08x", file, bottom);
    pacimage_free(&img);
}

static void check_refused(const char *path) {
    PacImage img = { .width = 7 };
    CHECK(!pacimage_load(path, &img), "%s loaded", path);
    CHECK(img.width == 7 && img.pixels == NULL, "%s touched the image", path);
}

/* The first `n` bytes of a file, written to a file of its own. */
static void cut(const char *from, size_t n, const char *to) {
    FILE *f = fopen(from, "rb");
    uint8_t buf[4096];
    size_t got = f ? fread(buf, 1, sizeof buf, f) : 0;
    if (f) fclose(f);
    if (n > got) n = got;
    f = fopen(to, "wb");
    if (f) { fwrite(buf, 1, n, f); fclose(f); }
}

/* An animated WebP gives its first frame, on its canvas; one that lies about where or how big that frame is, is refused. */
static void check_animated(void) {
    check_base("anim.webp", 1);
    PacImage img = {0};
    CHECK(pacimage_load("tests/images/anim-part.webp", &img), "anim-part.webp did not load");
    if (img.pixels) {
        CHECK(img.width == 16 && img.height == 8, "anim-part.webp is %dx%d", img.width, img.height);
        CHECK(px(&img, 0, 0) == 0 && px(&img, 15, 7) == 0, "outside the frame is %08x, %08x", px(&img, 0, 0), px(&img, 15, 7));
        CHECK(is(px(&img, 7, 3), 128, 0, 128, 0, 8), "in the frame is %08x", px(&img, 7, 3));
        pacimage_free(&img);
    }
    uint8_t good[512];
    FILE *f = fopen("tests/images/anim-part.webp", "rb");
    size_t n = f ? fread(good, 1, sizeof good, f) : 0;
    if (f) fclose(f);
    size_t anmf = 0;
    for (size_t i = 12; i + 24 <= n && !anmf; i++)
        if (memcmp(good + i, "ANMF", 4) == 0) anmf = i;
    CHECK(anmf != 0, "no ANMF in anim-part.webp");
    if (!anmf) return;
    /* offsets from "ANMF": 4 the chunk's size, 8 x / 2, 11 y / 2, 14 width - 1, 17 height - 1 */
    static const struct { size_t at; uint8_t byte; } lies[] = {
        { 4, 0xFF }, { 7, 0x7F }, { 4, 3 }, { 8, 0xFF }, { 10, 0xFF }, { 11, 0xFF }, { 14, 0xFF }, { 14, 2 }, { 17, 0xFF },
    };
    for (size_t i = 0; i < sizeof lies / sizeof *lies; i++) {
        uint8_t bad[512];
        memcpy(bad, good, n);
        bad[anmf + lies[i].at] = lies[i].byte;
        f = fopen("build/lie.webp", "wb");
        if (f) { fwrite(bad, 1, n, f); fclose(f); }
        check_refused("build/lie.webp");
    }
    for (size_t keep = 0; keep < n; keep += 3) {   /* cut anywhere: refused or loaded, never a crash */
        f = fopen("build/lie.webp", "wb");
        if (f) { fwrite(good, 1, keep, f); fclose(f); }
        PacImage part = {0};
        if (pacimage_load("build/lie.webp", &part)) pacimage_free(&part);
    }
    remove("build/lie.webp");
}

int main(void) {
    check_animated();
    check_base("base.png", 0);
    check_base("base.webp", 1);
    check_base("base.jpg", 12);
    check_base("base.jxl", 1);
    check_base("base.avif", 3);
    check_half("half.png");
    check_half("half.webp");
    check_half("half.jxl");
    check_half("half.avif");
    check_turned("rot6.jpg", true);        /* EXIF 6: turned a quarter clockwise, the red half is on top */
    check_turned("rotmir.avif", true);     /* irot 1 (a quarter anticlockwise: red at the bottom), imir 0 (top and bottom swapped: red on top) */

    /* Not pictures, and pictures that are damaged: refused, whatever the format says it is. */
    check_refused("tests/images");                   /* a folder */
    check_refused("tests/images/missing.png");
    check_refused("tests/pacimage_test.c");          /* text */
    check_refused("/dev/null");                      /* not a regular file / empty */
    const char *names[] = { "base.png", "base.jpg", "base.webp", "base.jxl", "base.avif" };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        char from[128], to[128];
        snprintf(from, sizeof from, "tests/images/%s", names[i]);
        snprintf(to, sizeof to, "build/cut-%s", names[i]);
        cut(from, 20, to);
        check_refused(to);   /* only the start of it */
        cut(from, 4096, to);
        FILE *f = fopen(to, "r+b");   /* a flipped byte in the middle: may load or not, but must not crash */
        if (f) { fseek(f, 30, SEEK_SET); fputc(0xA5, f); fclose(f); }
        PacImage img = {0};
        if (pacimage_load(to, &img)) pacimage_free(&img);
        remove(to);
    }
    pacimage_free(&(PacImage){0});   /* fine on a cleared one */

    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
