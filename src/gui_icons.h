#ifndef PACOMMON_GUI_ICONS_H
#define PACOMMON_GUI_ICONS_H

#include "palette.h"
#include <cairo/cairo.h>
#include <math.h>
#include <stdbool.h>

/* The path of a rectangle with round corners of radius r. Here as static inline so that gui_kit.c (kit_round_rect) draws the same one without
 * compiling or linking gui_icons.c. */
static inline void icon_round_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

/* The pictures of the windows of paccontrol: size is the width of the box, r half of it, around (cx, cy). */
void icon_speaker(cairo_t *cr, double cx, double cy, double size, bool off, PacColor c);
/* The speaker with its waves by how loud: level 0 is muted (crossed), 1 low (no wave), 2 medium (one wave), 3 high (two). */
void icon_volume(cairo_t *cr, double cx, double cy, double size, int level, PacColor c);
void icon_mic(cairo_t *cr, double cx, double cy, double size, bool off, PacColor c);
void icon_bluetooth(cairo_t *cr, double cx, double cy, double r, double width, PacColor c);
void icon_keyboard(cairo_t *cr, double cx, double cy, double r, PacColor c);
void icon_mouse(cairo_t *cr, double cx, double cy, double h, PacColor c);
void icon_pen(cairo_t *cr, double cx, double cy, double size, PacColor c);
void icon_printer(cairo_t *cr, double cx, double cy, double size, PacColor c);
void icon_display(cairo_t *cr, double cx, double cy, double size, PacColor c);
void icon_person(cairo_t *cr, double cx, double cy, double size, PacColor c);
void icon_wifi(cairo_t *cr, double cx, double cy, double r, PacColor c);

#endif
