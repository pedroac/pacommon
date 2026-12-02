/* Tests for what looks at pictures with Cairo: gui_img.c, the turning it shares with pacimage.c (img_common.h), and icon_theme.c's PNG icons.
 * Run from the tests' parent folder (make test). No display is needed. */
#include "gui_img.h"
#include "icon_theme.h"
#include "img_common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int checks, failures;
#define CHECK(cond) do { checks++; if (!(cond)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

static uint32_t px(cairo_surface_t *s, int x, int y) {
    uint32_t v;
    memcpy(&v, cairo_image_surface_get_data(s) + (size_t)y * (size_t)cairo_image_surface_get_stride(s) + (size_t)x * 4, 4);
    return v;
}
static bool near(uint32_t v, uint32_t want, int tol) {
    for (int shift = 0; shift < 32; shift += 8)
        if (abs((int)((v >> shift) & 255) - (int)((want >> shift) & 255)) > tol) return false;
    return true;
}

/* Every orientation on a 3 x 2 picture "abc / def", as EXIF defines them. */
static void test_turn(void) {
    static const char *const want[9] = { NULL, NULL, "cbafed", "fedcba", "defabc", "adbecf", "daebfc", "fcebda", "cfbead" };
    uint32_t src[6];
    for (int i = 0; i < 6; i++) src[i] = (uint32_t)('a' + i);
    for (unsigned o = 2; o <= 8; o++) {
        uint32_t dst[6] = {0};
        int dw = o >= 5 ? 2 : 3;
        img_turn((uint8_t *)dst, (size_t)dw * 4, (const uint8_t *)src, 12, 3, 2, o);
        char got[7] = "";
        for (int i = 0; i < 6; i++) got[i] = (char)dst[i];
        CHECK(strcmp(got, want[o]) == 0);
    }
}

static void test_load(void) {
    static const char *const base[] = { "tests/images/base.png", "tests/images/base.jpg", "tests/images/base.webp", "tests/images/anim.webp" };
    for (size_t i = 0; i < sizeof base / sizeof *base; i++) {   /* 16 x 8, red on the left and blue on the right; the animation's first frame too */
        cairo_surface_t *s = img_load(base[i], 0);
        CHECK(s != NULL);
        if (!s) continue;
        CHECK(cairo_image_surface_get_width(s) == 16 && cairo_image_surface_get_height(s) == 8);
        CHECK(near(px(s, 3, 4), 0xFFFF0000, 12) && near(px(s, 12, 4), 0xFF0000FF, 12));
        cairo_surface_destroy(s);
    }
    cairo_surface_t *s = img_load("tests/images/rot6.jpg", 0);   /* EXIF 6: the red half is on top */
    CHECK(s && cairo_image_surface_get_width(s) == 8 && cairo_image_surface_get_height(s) == 16);
    if (s) CHECK(near(px(s, 4, 3), 0xFFFF0000, 12) && near(px(s, 4, 12), 0xFF0000FF, 12));
    if (s) cairo_surface_destroy(s);
    s = img_load("tests/images/anim-part.webp", 0);   /* a first frame of 8 x 4 at 4, 2: half transparent green, nothing around it */
    CHECK(s && cairo_image_surface_get_width(s) == 16 && cairo_image_surface_get_height(s) == 8);
    if (s) CHECK(px(s, 0, 0) == 0 && px(s, 15, 7) == 0 && near(px(s, 7, 3), 0x80008000, 8));
    if (s) cairo_surface_destroy(s);

    /* A PNG that only says it is huge: refused from its header. */
    static const uint8_t huge[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                    0, 0, 0x75, 0x30, 0, 0, 0x75, 0x30, 8, 6, 0, 0, 0 };
    FILE *f = fopen("build/huge.png", "wb");
    CHECK(f != NULL);
    if (f) { fwrite(huge, 1, sizeof huge, f); fclose(f); }
    CHECK(img_load("build/huge.png", 0) == NULL);
    CHECK(img_load("tests/images", 0) == NULL && img_load("/dev/null", 0) == NULL);
    remove("build/huge.png");
}

/* An icon in the pixmaps folder of a data folder that is not /usr/share. */
static void test_pixmaps(void) {
    char cwd[512], data[600], file[700];
    CHECK(getcwd(cwd, sizeof cwd) != NULL);
    snprintf(data, sizeof data, "%s/build/picture-data", cwd);
    mkdir(data, 0700);
    snprintf(file, sizeof file, "%s/pixmaps", data);
    mkdir(file, 0700);
    snprintf(file, sizeof file, "%s/pixmaps/pacommon-test-icon.png", data);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 8, 8);
    CHECK(cairo_surface_write_to_png(s, file) == CAIRO_STATUS_SUCCESS);
    cairo_surface_destroy(s);
    setenv("XDG_DATA_DIRS", data, 1);
    setenv("XDG_DATA_HOME", data, 1);
    setenv("XDG_CONFIG_HOME", data, 1);
    icons_init(true, "picture-test");
    cairo_surface_t *icon = NULL;
    bool symbolic = true;
    CHECK(icon_get("pacommon-test-icon", 32, &icon, &symbolic) == ICON_READY && icon && !symbolic);
    if (icon) CHECK(cairo_image_surface_get_width(icon) == 32);
    CHECK(icon_get("pacommon-no-such-icon", 32, &icon, &symbolic) == ICON_MISSING);
    icons_free();
    remove(file);
}

int main(void) {
    test_turn();
    test_load();
    test_pixmaps();
    printf("%d checks, %d failures\n", checks, failures);
    return failures != 0;
}
