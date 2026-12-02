#define _GNU_SOURCE
#include "gui_kit.h"
#include "gui_img.h"
#include "fontfind.h"
#include "textdraw.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static long long kit_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static PacColor mix(PacColor a, PacColor b, double t) {
    return (PacColor){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

/* A tool that makes a Kit more than once (a dialog that comes and goes) keeps the fonts for as long as the process (kit_fonts_persist): Cairo keeps its own
 * caches of the faces (keyed by the FT_Face pointer) past the window, and freeing FreeType between dialogs left them pointing at freed faces, so that the next
 * dialog crashed in FT_Get_Char_Index. kit_shutdown ends them, once, at exit. */
static bool fonts_persist, fonts_kept;
static cairo_font_face_t *kept_regular, *kept_bold, *kept_symbols;

void kit_fonts_persist(void) { fonts_persist = true; }

void kit_shutdown(void) {
    if (!fonts_kept) return;
    cairo_font_face_t *faces[3] = { kept_regular, kept_bold, kept_symbols };
    pac_font_finish(faces, 3);
    kept_regular = kept_bold = kept_symbols = NULL;
    fonts_kept = false;
}

static double kit_panel_w(const Kit *k) { return k->panel_w > 0 ? k->panel_w : win_width(k->win); }
static double kit_panel_h(const Kit *k) { return k->panel_h > 0 ? k->panel_h : win_height(k->win); }

bool kit_init(Kit *k, const UiOptions *o) {
    if (!pac_font_init()) return false;
    k->opt = *o;
    k->text_scale = o->text_scale > 0 ? o->text_scale : 1;
    k->ts = k->text_scale * UI_ZOOM;
    k->high = o->high_contrast;
    k->dirty = true;
    pac_font_set_language(o->language ? o->language : "");
    static const char *const symbol_fonts[] = { "SymbolsNerdFont-Regular.ttf", "SymbolsNerdFontMono-Regular.ttf", NULL };
    if (fonts_kept) {
        k->regular = kept_regular;
        k->bold = kept_bold;
        k->symbols = kept_symbols;
    } else {
        k->regular = pac_font_load(o->font, PAC_FONTS_REGULAR, 0);
        k->bold = pac_font_load(NULL, PAC_FONTS_BOLD, 0);
        if (!k->regular) return false;
        k->symbols = pac_font_load(NULL, symbol_fonts, 0);   /* optional */
        if (fonts_persist) {
            kept_regular = k->regular;
            kept_bold = k->bold;
            kept_symbols = k->symbols;
            fonts_kept = true;
        }
    }
    if (o->speech) k->speaking = speech_open(app_name, o->language);
    const PacPalette *p = k->high ? &PAC_PALETTE_HIGH : &PAC_PALETTE_NORMAL;
    k->c.text = k->high ? p->text : (PacColor){ 1, 1, 1 };
    /* Secondary text is lifted from the shared palette: readability comes first. */
    k->c.dim = k->high ? p->dim : (PacColor){ 0.78, 0.79, 0.83 };
    k->c.bg = k->high ? p->background : (PacColor){ 0.045, 0.045, 0.06 };
    k->c.rule = k->high ? p->rule : (PacColor){ 0.52, 0.53, 0.58 };
    k->c.card = mix(p->background, p->text, k->high ? 0 : 0.10);
    k->c.hover = mix(p->background, p->text, k->high ? 0.18 : 0.16);
    k->c.warn = p->warn;
    k->c.error = p->error;
    k->c.accent = k->high ? (PacColor){ 0.45, 0.75, 1.0 } : (PacColor){ 0.55, 0.74, 1.0 };
    k->c.ok = k->high ? (PacColor){ 0.40, 1.0, 0.50 } : (PacColor){ 0.55, 0.88, 0.62 };
    return true;
}

void kit_destroy(Kit *k) {
    speech_close();
    if (fonts_kept) return;   /* they go with kit_shutdown */
    cairo_font_face_t *faces[3] = { k->regular, k->bold, k->symbols };
    pac_font_finish(faces, 3);
}

/* The smallest text is UI_TEXT_MM millimetres (times text_scale) where the screen says how large it is, held
 * between text_size_min and text_size_max; everything else follows in proportion. The window never grows past
 * the screen, whatever the sizes say. */
double kit_scale_for(Kit *k, double design_h, double known, double guess, double screen_short) {
    double scale = k->text_scale * UI_ZOOM;
    if (known > 0 || k->opt.has_text_size_min || k->opt.has_text_size_max) {
        double smallest = known > 0 ? UI_TEXT_MM * known * k->text_scale : SMALLEST_TEXT_PX * scale;
        double px = pac_length_clamp(smallest, k->opt.has_text_size_min ? &k->opt.text_size_min : NULL,
                                     k->opt.has_text_size_max ? &k->opt.text_size_max : NULL, guess,
                                     screen_short > 0 ? screen_short : design_h * scale);
        scale = px / SMALLEST_TEXT_PX;
    }
    if (screen_short > 0 && design_h * scale > screen_short) scale = screen_short / design_h;
    k->ts = scale;
    return scale;
}

/* ---- speech ---- */

/* Speaks what the screen shows, never what is typed. */
void kit_speak(const Kit *k, SpeechPriority priority, const char *text) {
    if (k->speaking) speech_say_as(priority, text);
}

void kit_message_shown(Kit *k, char *msg, int *level, bool ok) {
    k->msg = msg;
    k->msg_level = level;
    k->ok_due = ok ? kit_now_ms() + OK_MESSAGE_MS : 0;
}

int kit_speech_timeout(const Kit *k) {
    int wait = k->speaking ? speech_next_ms() : -1;
    if (k->ok_due) {
        long long left = k->ok_due - kit_now_ms();
        int ms = left < 0 ? 0 : left > 100000 ? 100000 : (int)left;
        if (wait < 0 || ms < wait) wait = ms;
    }
    return wait;
}

void kit_speech_tick(Kit *k) {
    if (k->speaking) speech_tick();
    if (k->ok_due && kit_now_ms() >= k->ok_due) {   /* a good message is not kept: it was read */
        k->ok_due = 0;
        if (k->msg) k->msg[0] = '\0';
        if (k->msg_level) *k->msg_level = 0;
        k->dirty = true;
    }
}

/* ---- hits and focus ---- */

int kit_focus_position(const Kit *k) {
    for (int i = 0; i < k->nhits; i++)
        if (k->hits[i].focusable && k->hits[i].kind == k->focus_kind && k->hits[i].index == k->focus_index) return i;
    return -1;
}

void kit_scroll_clamp(KitScroll *s) {
    double max = s->content_h > s->view_h ? s->content_h - s->view_h : 0;
    if (s->scroll > max) s->scroll = max;
    if (s->scroll < 0) s->scroll = 0;
}

static void scroll_bar(Kit *k, KitScroll *v, cairo_t *cr, double right, double top) {
    v->sb_on = v->content_h > v->view_h && v->view_h > 0;
    if (!v->sb_on) {
        v->sb_drag = false;
        return;
    }
    double s = k->ts;
    v->sb_th = v->view_h * v->view_h / v->content_h;
    v->sb_ty = top + v->view_h * v->scroll / v->content_h;
    v->sb_top = top;
    v->sb_x = right - 18 * s;   /* the part that takes the pointer is wider than what is drawn */
    kit_color(cr, k->c.rule, 1);
    kit_round_rect(cr, right - 6 * s, v->sb_ty, 3 * s, v->sb_th, 1.5 * s);
    cairo_fill(cr);
}

void kit_scroll_end(Kit *k, KitScroll *v, cairo_t *cr, double right, double top, double content_h) {
    v->content_h = content_h;
    double max = content_h > v->view_h ? content_h - v->view_h : 0;
    if (v->scroll > max || v->scroll < 0) {
        v->scroll = v->scroll > max ? max : 0;
        k->dirty = true;
    }
    scroll_bar(k, v, cr, right, top);
}

bool kit_scroll_pointer(Kit *k, KitScroll *v, double x, double y, int button) {
    if (!v->sb_on) return false;
    double room = v->view_h - v->sb_th;
    if (button == 3) {
        bool was = v->sb_drag;
        v->sb_drag = false;
        return was;
    }
    if (button == 0 && v->sb_drag) {
        if (room > 0) v->scroll = (y - v->sb_grab - v->sb_top) / room * (v->content_h - v->view_h);
        kit_scroll_clamp(v);
        k->dirty = true;
        return true;
    }
    if (button == 1 && x >= v->sb_x && y >= v->sb_top && y <= v->sb_top + v->view_h) {
        v->sb_drag = true;
        if (y >= v->sb_ty && y <= v->sb_ty + v->sb_th) v->sb_grab = y - v->sb_ty;
        else v->sb_grab = v->sb_th / 2;   /* clicked on the track: the thumb comes to the pointer */
        if (room > 0) v->scroll = (y - v->sb_grab - v->sb_top) / room * (v->content_h - v->view_h);
        kit_scroll_clamp(v);
        k->dirty = true;
        return true;
    }
    return false;
}

void kit_clamp_scroll(Kit *k) { kit_scroll_clamp(&k->sc); }

void kit_draw_scrollbar(Kit *k, cairo_t *cr, double W, double top) { scroll_bar(k, &k->sc, cr, W, top); }

void kit_end_scroll(Kit *k, cairo_t *cr, double W, double top, double content_h) { kit_scroll_end(k, &k->sc, cr, W, top, content_h); }

bool kit_scrollbar_pointer(Kit *k, double x, double y, int button) { return kit_scroll_pointer(k, &k->sc, x, y, button); }

void kit_move_focus(Kit *k, int step) {
    int n = k->nhits, cur = kit_focus_position(k);
    if (n == 0) return;
    int i = cur < 0 ? (step > 0 ? -1 : n) : cur;
    for (int tries = 0; tries < n; tries++) {
        i += step;
        if (i < 0 || i >= n) break;
        if (k->hits[i].focusable) {
            k->focus_kind = k->hits[i].kind;
            k->focus_index = k->hits[i].index;
            return;
        }
    }
}

int kit_hit_at(const Kit *k, double x, double y) {
    for (int i = k->nhits - 1; i >= 0; i--) {
        const Hit *h = &k->hits[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h) return i;
    }
    return -1;
}

/* ---- drawing ---- */

void kit_color(cairo_t *cr, PacColor c, double alpha) { cairo_set_source_rgba(cr, c.r, c.g, c.b, alpha); }

void kit_round_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

void kit_set_font(Kit *k, cairo_t *cr, bool bold, double px) {
    cairo_set_font_face(cr, bold && k->bold ? k->bold : k->regular);
    cairo_set_font_size(cr, px * k->ts);
}

bool kit_has_symbols(const Kit *k) { return k->symbols != NULL; }

void kit_symbol(Kit *k, cairo_t *cr, double cx, double cy, double px, const char *glyph, PacColor c) {
    if (!k->symbols) return;
    cairo_set_font_face(cr, k->symbols);
    cairo_set_font_size(cr, px * k->ts);
    cairo_text_extents_t e;
    cairo_text_extents(cr, glyph, &e);
    kit_color(cr, c, 1);
    cairo_move_to(cr, cx - (e.x_bearing + e.width / 2), cy - (e.y_bearing + e.height / 2));
    cairo_show_text(cr, glyph);
    cairo_new_path(cr);
}

/* Draws text with its middle at cy, fitted to max_w; returns its width. */
double kit_label(Kit *k, cairo_t *cr, double x, double cy, double max_w, const char *s, bool bold, double px,
                    PacColor c) {
    char fit[256];
    kit_set_font(k, cr, bold, px);
    pac_font_fit(cr, s, max_w, false, fit, sizeof(fit));
    kit_color(cr, c, 1);
    cairo_move_to(cr, x, cy + px * k->ts * 0.36);
    double w = pac_font_text(cr, fit, true);
    cairo_new_path(cr);   /* no current point is left for the next shape to be joined to */
    return w;
}

double kit_label_width(Kit *k, cairo_t *cr, const char *s, bool bold, double px) {
    kit_set_font(k, cr, bold, px);
    return pac_font_width(cr, s);
}

void kit_add_hit(Kit *k, double x, double y, double w, double h, int kind, int index, bool focusable,
                    double clip0, double clip1) {
    if (k->nhits >= MAX_HITS) return;
    if (y < clip0) { h -= clip0 - y; y = clip0; }
    if (y + h > clip1) h = clip1 - y;
    if (h <= 0) return;
    k->hits[k->nhits++] = (Hit){ x, y, w, h, kind, index, focusable };
}

bool kit_is_focus(const Kit *k, int kind, int index) {
    return k->kbd && k->focus_kind == kind && k->focus_index == index;
}

/* ---- tooltips ---- */

static long long tip_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void kit_tip_begin(Kit *k) { k->tip[0] = '\0'; }

void kit_tip_for(Kit *k, int kind, int index, const char *text) {
    if (kind != 0 && k->hover_kind == kind && k->hover_index == index) snprintf(k->tip, sizeof(k->tip), "%s", text);
}

void kit_tip_motion(Kit *k, double x, double y, int kind, int index) {
    k->tip_x = x;
    k->tip_y = y;
    if (kind == k->hover_kind && index == k->hover_index) return;   /* the same place: it keeps its time (and stays, if it is shown) */
    if (k->tip_shown) k->dirty = true;
    k->tip_shown = false;
    k->tip_due = kind != 0 ? tip_now() + KIT_TIP_MS : 0;
}

void kit_tip_hide(Kit *k) {
    if (k->tip_shown) k->dirty = true;
    k->tip_shown = false;
    k->tip_due = 0;
}

int kit_tip_timeout(const Kit *k) {
    if (!k->tip_due) return -1;
    long long left = k->tip_due - tip_now();
    return left < 0 ? 0 : left > 100000 ? 100000 : (int)left;
}

void kit_tip_tick(Kit *k) {
    if (!k->tip_due || tip_now() < k->tip_due) return;
    k->tip_due = 0;
    k->tip_shown = true;
    k->dirty = true;
}

void kit_tip_draw(Kit *k, cairo_t *cr, double W, double H) {
    if (!k->tip_shown || !k->tip[0]) return;
    double s = k->ts, pad = 9 * s, h = 28 * s;
    double w = kit_label_width(k, cr, k->tip, false, 13) + 2 * pad + 4 * s;   /* a little slack: a text that fits exactly is cut by rounding */
    if (w > W - 8 * s) w = W - 8 * s;
    double x = k->tip_x + 10 * s, y = k->tip_y + 22 * s;
    if (x + w > W - 4 * s) x = W - 4 * s - w;
    if (x < 4 * s) x = 4 * s;
    if (y + h > H - 4 * s) y = k->tip_y - 8 * s - h;   /* no room below: above it */
    kit_color(cr, k->c.card, 1);
    kit_round_rect(cr, x, y, w, h, 7 * s);
    cairo_fill(cr);
    kit_color(cr, k->c.rule, 1);
    cairo_set_line_width(cr, s);
    kit_round_rect(cr, x + s / 2, y + s / 2, w - s, h - s, 7 * s);
    cairo_stroke(cr);
    kit_label(k, cr, x + pad, y + h / 2, w - 2 * pad, k->tip, false, 13, k->c.text);
}

bool kit_is_hover(const Kit *k, int kind, int index) {
    return k->hover_kind == kind && k->hover_index == index;
}

void kit_focus_ring(Kit *k, cairo_t *cr, double x, double y, double w, double h, double r) {
    kit_color(cr, k->c.accent, 1);
    cairo_set_line_width(cr, 2 * k->ts);
    kit_round_rect(cr, x + k->ts, y + k->ts, w - 2 * k->ts, h - 2 * k->ts, r);
    cairo_stroke(cr);
}

/* A button: the primary one is filled with the accent color. */
void kit_button(Kit *k, cairo_t *cr, double x, double y, double w, double h, const char *text, bool primary,
                   bool enabled, int kind, int index, bool focusable, double clip0, double clip1) {
    bool hover = enabled && kit_is_hover(k, kind, index);
    if (primary) kit_color(cr, k->c.accent, enabled ? (hover ? 0.85 : 1) : 0.35);
    else kit_color(cr, hover ? k->c.hover : k->c.card, 1);
    kit_round_rect(cr, x, y, w, h, 8 * k->ts);
    cairo_fill(cr);
    if (!primary) {
        kit_color(cr, k->c.rule, 1);
        cairo_set_line_width(cr, k->ts);
        kit_round_rect(cr, x + 0.5, y + 0.5, w - 1, h - 1, 8 * k->ts);
        cairo_stroke(cr);
    }
    double tw = kit_label_width(k, cr, text, true, 15);
    if (tw > w - 12 * k->ts) tw = w - 12 * k->ts;
    kit_label(k, cr, x + (w - tw) / 2, y + h / 2, w - 12 * k->ts, text, true, 15,
          primary ? k->c.bg : (enabled ? k->c.text : k->c.dim));
    if (enabled) kit_add_hit(k, x, y, w, h, kind, index, focusable, clip0, clip1);
    if (enabled && kit_is_focus(k, kind, index)) kit_focus_ring(k, cr, x - 2 * k->ts, y - 2 * k->ts, w + 4 * k->ts, h + 4 * k->ts, 9 * k->ts);
}

void kit_toggle_switch(Kit *k, cairo_t *cr, double x, double cy, bool on) {
    double w = 40 * k->ts, h = 22 * k->ts;
    kit_color(cr, on ? k->c.accent : k->c.rule, 1);
    kit_round_rect(cr, x, cy - h / 2, w, h, h / 2);
    cairo_fill(cr);
    kit_color(cr, on ? k->c.bg : k->c.text, 1);
    cairo_arc(cr, on ? x + w - h / 2 : x + h / 2, cy, h / 2 - 3 * k->ts, 0, 2 * M_PI);
    cairo_fill(cr);
}


double kit_pad_for(const Kit *k) {
    double s = k->ts, W = kit_panel_w(k), pad = 20 * s;
    if (W - 2 * pad > UI_MAX_W * s) pad = (W - UI_MAX_W * s) / 2;
    return pad;
}

double kit_pad(Kit *k) {
    k->content_pad = kit_pad_for(k);
    return k->content_pad;
}

double kit_pad_wide(Kit *k, int *columns) {
    double s = k->ts, W = kit_panel_w(k), pad = 20 * s, cap = UI_MAX_W * s;
    *columns = 1;
    if (W >= UI_TWO_COLUMNS_MIN * s) {
        *columns = 2;
        cap = UI_MAX_W_WIDE * s;
    }
    if (W - 2 * pad > cap) pad = (W - cap) / 2;
    k->content_pad = pad;
    return pad;
}

void kit_rule(Kit *k, cairo_t *cr, double x, double y, double w) {
    kit_color(cr, k->c.rule, 0.6);
    cairo_rectangle(cr, x, y, w, k->ts >= 1.6 ? 2 : 1);
    cairo_fill(cr);
}

/* The window's body and border, its title and the button that closes it. Returns where the content starts. */
double kit_frame(Kit *k, cairo_t *cr, const char *title, int close_kind) {
    double s = k->ts, W = kit_panel_w(k), H = kit_panel_h(k), pad = k->content_pad > 0 ? k->content_pad : 20 * s;
    bool normal = win_toplevel(k->win);   /* a normal window: square, opaque, and closed by the compositor's own means */
    if (k->panel_w == 0) {   /* a panel in a window of its own: what is around it is the caller's */
        cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
        cairo_set_source_rgba(cr, 0, 0, 0, 0);
        cairo_paint(cr);
        cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    }
    if (normal) {
        kit_color(cr, k->c.bg, 1);
        cairo_rectangle(cr, 0, 0, W, H);
        cairo_fill(cr);
    } else {
        kit_color(cr, k->c.bg, 0.98);
        kit_round_rect(cr, 0, 0, W, H, 14 * s);
        cairo_fill(cr);
        kit_color(cr, k->c.rule, 1);
        cairo_set_line_width(cr, s);
        kit_round_rect(cr, 0.5, 0.5, W - 1, H - 1, 14 * s);
        cairo_stroke(cr);
    }

    double y = 20 * s, r = 18 * s;
    kit_label(k, cr, pad, y + r, W - 2 * pad - (normal ? 0 : 2 * r + 8 * s), title, true, 20, k->c.text);
    if (normal) return y + 2 * r + 10 * s;
    double cx = W - pad - r, cy = y + r;
    if (kit_is_hover(k, close_kind, 0)) {
        kit_color(cr, k->c.hover, 1);
        cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
        cairo_fill(cr);
    }
    kit_color(cr, k->c.text, 1);
    cairo_set_line_width(cr, 2.2 * s);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, cx - 6 * s, cy - 6 * s); cairo_line_to(cr, cx + 6 * s, cy + 6 * s);
    cairo_move_to(cr, cx + 6 * s, cy - 6 * s); cairo_line_to(cr, cx - 6 * s, cy + 6 * s);
    cairo_stroke(cr);
    kit_add_hit(k, cx - r, cy - r, 2 * r, 2 * r, close_kind, 0, false, 0, H);
    return y + 2 * r + 10 * s;
}

/* ---- pictures ---- */

/* A picture, made at most side across (square, from the middle) so that drawing it is cheap; NULL if it is not one that can be read. */
cairo_surface_t *kit_load_square(const char *path, int side) {
    cairo_surface_t *src = img_load(path, side);   /* PNG, JPEG or WebP */
    if (!src) return NULL;
    int w = cairo_image_surface_get_width(src), h = cairo_image_surface_get_height(src);
    if (w < 1 || h < 1) { cairo_surface_destroy(src); return NULL; }
    cairo_surface_t *dst = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, side, side);
    cairo_t *cr = cairo_create(dst);
    double m = w < h ? w : h, sc = side / m;
    cairo_scale(cr, sc, sc);
    cairo_set_source_surface(cr, src, -(w - m) / 2, -(h - m) / 2);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_destroy(src);
    return dst;
}

/* A picture in a circle: the surface, or a person's shape where there is none. */
void kit_round_picture(Kit *k, cairo_t *cr, cairo_surface_t *img, double cx, double cy, double r) {
    cairo_save(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * M_PI);
    cairo_clip(cr);
    if (img) {
        double w = cairo_image_surface_get_width(img);
        cairo_translate(cr, cx - r, cy - r);
        cairo_scale(cr, 2 * r / w, 2 * r / w);
        cairo_set_source_surface(cr, img, 0, 0);
        cairo_paint(cr);
    } else {
        kit_color(cr, k->c.hover, 1);
        cairo_paint(cr);
        kit_color(cr, k->c.dim, 1);
        cairo_arc(cr, cx, cy - r * 0.22, r * 0.3, 0, 2 * M_PI);
        cairo_fill(cr);
        cairo_arc(cr, cx, cy + r * 0.85, r * 0.55, 0, 2 * M_PI);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

void kit_sparkline(Kit *k, cairo_t *cr, double x, double y, double w, double h, const double *v, int n, int capacity,
                   double min_span, double min_rel, bool zero_based, PacColor c) {
    if (n < 2 || capacity < 2) return;
    double lo = v[0], hi = v[0];
    for (int i = 1; i < n; i++) {
        if (v[i] < lo) lo = v[i];
        if (v[i] > hi) hi = v[i];
    }
    double need = fmax(min_span, min_rel * fabs(hi)), span = hi - lo;
    if (zero_based) {
        lo = 0;
        span = fmax(hi, need);
    } else if (span < need) {
        lo = (hi + lo) / 2 - need / 2;
        span = need;
    }
    double s = k->ts, px = 0, py = 0;
    cairo_save(cr);
    cairo_set_line_width(cr, 2 * s);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    kit_color(cr, c, 1);
    for (int i = 0; i < n; i++) {
        px = x + w - w * (n - 1 - i) / (capacity - 1);
        py = y + h - h * (v[i] - lo) / span;
        if (i == 0) cairo_move_to(cr, px, py);
        else cairo_line_to(cr, px, py);
    }
    cairo_stroke(cr);
    cairo_arc(cr, px, py, 3 * s, 0, 2 * M_PI);
    cairo_fill(cr);
    cairo_restore(cr);
}

void kit_gauge(Kit *k, cairo_t *cr, double x, double y, double w, double h, double fraction, double tick, PacColor fill) {
    kit_color(cr, k->c.rule, 1);
    kit_round_rect(cr, x, y, w, h, h / 2);
    cairo_fill(cr);
    if (fraction > 0) {
        kit_color(cr, fill, 1);
        kit_round_rect(cr, x, y, fmax(h, w * fmin(1, fraction)), h, h / 2);
        cairo_fill(cr);
    }
    if (tick > 0 && tick < 1) {
        kit_color(cr, k->c.text, 1);
        cairo_rectangle(cr, x + w * tick - 1 * k->ts, y - 2 * k->ts, 2 * k->ts, h + 4 * k->ts);
        cairo_fill(cr);
    }
}

/* ---- editing a line of text ---- */

TextEditKey kit_edit_key(Kit *k, TextEdit *e, uint32_t keysym, const char *text, unsigned held) {
    unsigned mods = held | (win_held(k->win) & FIELD_SHIFT);   /* the key callback's `held` has no Shift */
    TextEditKey r = textedit_key(e, keysym, text, mods);
    char buf[TEXTEDIT_MAX];
    switch (r) {
    case TE_COPY:
    case TE_CUT:
        if (!textedit_has_selection(e)) return r == TE_CUT ? TE_IGNORED : TE_MOVED;
        textedit_selected(e, buf, WIN_COPY_MAX < sizeof(buf) ? WIN_COPY_MAX : sizeof(buf));
        win_copy(k->win, buf);
        if (r == TE_CUT) textedit_delete_selection(e);
        return r == TE_CUT ? TE_EDITED : TE_MOVED;
    case TE_PASTE:
        if (!win_paste(k->win, buf, sizeof(buf))) return TE_IGNORED;   /* nothing there, or not text */
        r = textedit_insert(e, buf) ? TE_EDITED : TE_FULL;
        explicit_bzero(buf, sizeof(buf));
        return r;
    default:
        return r;
    }
}

/* ---- text to select and copy ---- */

void kit_select_set(TextEdit *e, const char *utf8) {
    textedit_set_label(e, utf8);
}

TextEditKey kit_select_key(Kit *k, TextEdit *e, uint32_t keysym, unsigned held) {
    unsigned mods = held | (win_held(k->win) & FIELD_SHIFT);
    TextEditKey r = textedit_key_readonly(e, keysym, mods);
    if (r != TE_COPY) return r;
    if (!textedit_has_selection(e)) return TE_MOVED;
    char buf[TEXTEDIT_MAX];
    textedit_selected(e, buf, WIN_COPY_MAX < sizeof(buf) ? WIN_COPY_MAX : sizeof(buf));
    win_copy(k->win, buf);
    return TE_MOVED;
}

void kit_select_draw(Kit *k, cairo_t *cr, TextEdit *e, double x, double cy, double w, double px, PacColor color) {
    kit_edit_draw(k, cr, e, x, cy, w, px, color, false);
}

bool kit_select_pointer(Kit *k, TextEdit *e, double x, double w, double px, double pointer_x, int button) {
    return kit_edit_pointer(k, e, x, w, px, pointer_x, button);
}

void kit_begin(Kit *k) {
    k->nhits = 0;
    k->nsel = 0;
}

static bool sel_any(const Kit *k) {
    for (int i = 0; i < KIT_SELS; i++)
        if (textedit_has_selection(&k->sel[i].e)) return true;
    return false;
}

static void sel_forget(Kit *k, int except) {
    for (int i = 0; i < KIT_SELS; i++)
        if (i != except) k->sel[i].e.anchor = k->sel[i].e.cursor = 0;
}

double kit_text(Kit *k, cairo_t *cr, double x, double cy, double max_w, const char *s, double px, PacColor c) {
    if (k->nsel >= KIT_SELS) return kit_label(k, cr, x, cy, max_w, s, false, px, c);
    KitSel *t = &k->sel[k->nsel++];
    textedit_set_label(&t->e, s);
    double h = px * k->ts * 1.45, w;
    if (textedit_has_selection(&t->e) || t->e.dragging) {
        kit_select_draw(k, cr, &t->e, x, cy, max_w, px, c);
        w = kit_label_width(k, cr, t->e.text, false, px);
    } else {
        w = kit_label(k, cr, x, cy, max_w, s, false, px, c);
    }
    t->x = x;
    t->y = cy - h / 2;
    t->w = w < max_w ? w : max_w;
    t->h = h;
    t->px = px;
    return w;
}

bool kit_text_key(Kit *k, uint32_t keysym, unsigned held) {
    if (!sel_any(k)) return false;
    bool ctrl = held & FIELD_CTRL;
    if (ctrl && (keysym == 'c' || keysym == 'C' || keysym == 0xff63)) {   /* 0xff63: Insert */
        for (int i = 0; i < KIT_SELS; i++) {
            if (!textedit_has_selection(&k->sel[i].e)) continue;
            char buf[TEXTEDIT_MAX];
            textedit_selected(&k->sel[i].e, buf, WIN_COPY_MAX < sizeof(buf) ? WIN_COPY_MAX : sizeof(buf));
            win_copy(k->win, buf);
            return true;
        }
    }
    if (keysym >= 0xffe1 && keysym <= 0xffee) return false;   /* a modifier on its own: Ctrl is pressed before C */
    sel_forget(k, -1);
    k->dirty = true;
    return false;
}

bool kit_text_pointer(Kit *k, double x, double y, int button) {
    for (int i = 0; i < k->nsel; i++) {
        KitSel *t = &k->sel[i];
        bool inside = x >= t->x && x <= t->x + t->w && y >= t->y && y <= t->y + t->h;
        if (button == 0 && inside && !t->e.dragging) win_set_cursor(k->win, WIN_CURSOR_TEXT);
        if (button == 1 && !inside) continue;
        if (button == 1) sel_forget(k, i);
        if (kit_select_pointer(k, &t->e, t->x, t->w < 1 ? 1 : t->w, t->px, x, button)) {
            k->dirty = true;
            return true;
        }
    }
    if (button == 1 && sel_any(k)) { sel_forget(k, -1); k->dirty = true; }
    return false;
}

/* Where each character begins is where a caret can go: the nearest of them to a pixel is where a click lands. */
static size_t edit_index_at(cairo_t *cr, const TextEdit *e, double rel) {
    size_t best = 0, at = 0;
    double best_d = 1e30;
    for (;;) {
        int dir;
        double d = pac_font_caret(cr, e->text, at, &dir) - rel;
        if (d < 0) d = -d;
        if (d < best_d) { best_d = d; best = at; }
        if (at >= e->len) break;
        at++;
        while (at < e->len && ((unsigned char)e->text[at] & 0xC0) == 0x80) at++;
    }
    return best;
}

void kit_edit_draw(Kit *k, cairo_t *cr, TextEdit *e, double x, double cy, double w, double px, PacColor color, bool caret) {
    double s = k->ts, h = px * s * 1.45;
    kit_set_font(k, cr, false, px);
    int dir;
    double cx = pac_font_caret(cr, e->text, e->cursor, &dir), total = pac_font_width(cr, e->text), room = 3 * s;
    /* Scrolled just enough to see the caret, and no further than the end of the text. */
    if (cx - e->scroll > w - room) e->scroll = cx - w + room;
    if (cx - e->scroll < 0) e->scroll = cx;
    if (total - e->scroll < w - room) e->scroll = total - w + room;
    if (e->scroll < 0 || total + room <= w) e->scroll = 0;
    double x0 = x - e->scroll;
    cairo_save(cr);
    cairo_rectangle(cr, x - room, cy - h, w + 2 * room, 2 * h);
    cairo_clip(cr);
    if (textedit_has_selection(e)) {
        size_t from, to;
        textedit_range(e, &from, &to);
        double a = pac_font_caret(cr, e->text, from, &dir), b = pac_font_caret(cr, e->text, to, &dir);
        if (b < a) { double t = a; a = b; b = t; }
        kit_color(cr, k->c.accent, 0.4);
        cairo_rectangle(cr, x0 + a, cy - h / 2, b - a, h);
        cairo_fill(cr);
    }
    kit_color(cr, color, 1);
    cairo_move_to(cr, x0, cy + px * s * 0.36);
    pac_font_text(cr, e->text, true);
    cairo_new_path(cr);
    if (caret) {
        kit_color(cr, k->c.accent, 1);
        cairo_rectangle(cr, x0 + cx - s, cy - h / 2, 2 * s, h);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

bool kit_edit_pointer(Kit *k, TextEdit *e, double x, double w, double px, double pointer_x, int button) {
    (void)w;
    if (button == 3) {
        bool was = e->dragging;
        e->dragging = false;
        return was;
    }
    if (button == 0 && !e->dragging) return false;
    if (button != 0 && button != 1) return false;
    cairo_surface_t *probe = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);   /* only to measure with: the pointer has no drawing of its own */
    cairo_t *cr = cairo_create(probe);
    kit_set_font(k, cr, false, px);
    size_t at = edit_index_at(cr, e, pointer_x - (x - e->scroll));
    cairo_destroy(cr);
    cairo_surface_destroy(probe);
    if (button == 1) {
        textedit_click(e, at, pointer_x, kit_now_ms(), (k->win && (win_held(k->win) & FIELD_SHIFT)));
        e->dragging = true;
    } else {
        textedit_set_cursor(e, at, true);   /* the pointer is held: the selection grows from where it began */
    }
    k->dirty = true;
    return true;
}
