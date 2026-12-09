/* Sentences that take as many lines as they need, where kit_label would cut them with "…". For the windows made with gui_kit.c
 * (and textdraw.c, which it already links): static inline, so that no tool has a new file to compile. */
#ifndef PAC_GUI_PARA_H
#define PAC_GUI_PARA_H

#include "gui_kit.h"
#include "textdraw.h"
#include <string.h>

#define KIT_PARA_LINES 8       /* the last one is cut with "…" if there is still more */
#define KIT_PARA_BYTES 256     /* of one line: what kit_label draws */

static inline double kit_para_lay_out(Kit *k, cairo_t *cr, double x, double cy, double max_w, const char *s, bool bold, double px, PacColor c,
                                      bool draw) {
    double lh = px * k->ts * 1.4;
    int n = 0;
    while (*s && n < KIT_PARA_LINES) {
        kit_set_font(k, cr, bold, px);
        size_t len = strlen(s), cut = n + 1 < KIT_PARA_LINES ? pac_font_cut(cr, s, max_w) : len;
        if (cut == 0 || cut > len) cut = len;
        size_t take = cut;
        if (take >= KIT_PARA_BYTES) {
            take = KIT_PARA_BYTES - 1;
            while (take > 1 && ((unsigned char)s[take] & 0xC0) == 0x80) take--;   /* not inside a letter */
            if (n + 1 < KIT_PARA_LINES) cut = take;   /* what is left goes on the next line */
        }
        if (draw) {
            char line[KIT_PARA_BYTES];
            memcpy(line, s, take);
            while (take > 0 && (line[take - 1] == ' ' || line[take - 1] == '\n')) take--;
            line[take] = '\0';
            kit_label(k, cr, x, cy + n * lh, max_w, line, bold, px, c);
        }
        n++;
        s += cut;
        while (*s == ' ' || *s == '\n') s++;
    }
    return n > 1 ? (n - 1) * lh : 0;
}

/* Draws s, wrapped to max_w, the middle of its first line at cy (as kit_label's). Returns the height of the lines after the first
 * (0 when it fits in one), which the caller adds to what comes below. */
static inline double kit_para(Kit *k, cairo_t *cr, double x, double cy, double max_w, const char *s, bool bold, double px, PacColor c) {
    return kit_para_lay_out(k, cr, x, cy, max_w, s, bold, px, c, true);
}

/* What kit_para would return, nothing drawn: for a card that is painted before its text. */
static inline double kit_para_extra(Kit *k, cairo_t *cr, double max_w, const char *s, bool bold, double px) {
    return kit_para_lay_out(k, cr, 0, 0, max_w, s, bold, px, (PacColor){ 0 }, false);
}

#endif
