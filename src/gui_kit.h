#ifndef PACOMMON_GUI_KIT_H
#define PACOMMON_GUI_KIT_H

#include "length.h"
#include "palette.h"
#include "speech.h"
#include "field.h"
#include "textedit.h"
#include "tunables.h"
#include "gui_win.h"
#include <cairo/cairo.h>
#include <stdbool.h>
#include <string.h>
#include <xkbcommon/xkbcommon.h>

/* What the windows of paccontrol have in common: the colors, the text, the buttons, the places that can be
 * clicked or reached with the keyboard, and speech. A window keeps its own state and its own meaning for the
 * kinds of place (an int, 0 for none). */

typedef struct {
    bool high_contrast;
    bool speech;            /* speak what the screen shows */
    double text_scale;
    bool has_text_size_min, has_text_size_max;
    PacLength text_size_min, text_size_max;   /* hold the smallest text between them */
    const char *font;       /* a file or NULL */
    const char *language;
} UiOptions;

typedef struct {
    PacColor text, dim, bg, card, hover, rule, accent, ok, warn, error;
} Colors;

typedef struct {
    double x, y, w, h;
    int kind;
    int index;
    bool focusable;
} Hit;

#define MAX_HITS 96

/* A text that can be selected and copied (kit_text): the text, where it was drawn, and what is selected. */
#define KIT_SELS 32
typedef struct {
    TextEdit e;
    double x, y, w, h, px;
} KitSel;

/* A view that scrolls: how far, how tall it is and how tall what it shows is, and its scroll bar (where it was drawn, and if it is being dragged).
 * The kit has one for the window; a window with a part that scrolls by itself has another, and uses the kit_scroll_ functions on it. */
typedef struct {
    double scroll, content_h, view_h;
    bool sb_on, sb_drag;    /* a scroll bar is drawn, and is being dragged */
    double sb_x, sb_top, sb_ty, sb_th, sb_grab;   /* as drawn last; sb_x: where the part that takes the pointer starts; sb_grab: where on the thumb it was taken */
} KitScroll;

typedef struct {
    Win *win;
    cairo_font_face_t *regular, *bold;
    cairo_font_face_t *symbols;   /* a Nerd Font of symbols, NULL if none is installed (kit_has_symbols) */
    double ts;              /* everything drawn is this many times its design size */
    double text_scale;
    UiOptions opt;
    bool high;
    Colors c;

    int focus_kind;
    int focus_index;
    bool kbd;               /* the focus ring is shown: the last input was a key */
    int hover_kind;         /* what the pointer is over (kept by kind, since the hits are made again at every draw) */
    int hover_index;
    KitScroll sc;           /* the window's */
    Hit hits[MAX_HITS];
    int nhits;
    KitSel sel[KIT_SELS];   /* the texts drawn by kit_text this frame (nsel of them), and what is selected in them */
    int nsel;
    bool dirty;
    char *msg;              /* the message the window shows, and its level (0 is none): a good one goes after a few seconds */
    int *msg_level;
    long long ok_due;       /* when it goes, 0 when there is none to go */
    bool speaking;          /* speech is on and connected */
    /* The tooltip: what is under the pointer for a moment is named (an icon with no label). tip is what the hovered place said this frame (empty if it said
     * nothing), tip_due when to show it (0: not waiting), tip_shown whether it is, and where the pointer was last. */
    char tip[160];
    long long tip_due;
    bool tip_shown;
    double tip_x, tip_y;
    int panel_w, panel_h;   /* a panel in the middle of a window that is more than it (an overlay over the screen): its size, in logical pixels, with the origin moved to its corner by the caller; 0: the frame is the whole window */
    double content_pad;     /* where the content of the window starts at the left, as kit_pad last said (the frame's title lines up with it) */
} Kit;

bool kit_init(Kit *k, const UiOptions *o);
/* Where the content of the window starts at the left (and ends at the same distance from the right): the window's width is not all used, a column of at
 * most UI_MAX_W in the middle is, so that a label is never far from its value. */
double kit_pad(Kit *k);
/* The same, without telling the frame (for measuring). */
double kit_pad_for(const Kit *k);
/* The same for a window that lays its cards out in two columns when it is wide enough (UI_TWO_COLUMNS_MIN): *columns is 1 or 2, and the content is then up
 * to UI_MAX_W_WIDE wide. */
double kit_pad_wide(Kit *k, int *columns);
void kit_destroy(Kit *k);
/* For a tool that makes a Kit more than once in a run: call kit_fonts_persist before the first kit_init, and the fonts are kept between kits and freed by
 * kit_shutdown, once, at exit. (Cairo's caches of a face outlive the window: freeing it between dialogs crashes the next one.) */
void kit_fonts_persist(void);
void kit_shutdown(void);

/* The smallest text is UI_TEXT_MM millimetres (times text_scale) where the screen says how large it is, held
 * between text_size_min and text_size_max; everything else follows in proportion. The window, design_h tall,
 * never grows past the screen. Sets k->ts and returns it (see WinHandlers.scale). */
double kit_scale_for(Kit *k, double design_h, double px_per_mm_known, double px_per_mm, double screen_short);

/* Tooltips. At the start of each frame call kit_tip_begin; a place drawn with no label calls kit_tip_for(k, kind, index, "Back") (it counts only if the pointer is
 * over it); at the end of the frame kit_tip_draw puts it by the pointer once the pointer has stayed there KIT_TIP_MS. On every pointer move call kit_tip_motion
 * with the place under it (kind, index as kit_add_hit's; kind 0 for none), and kit_tip_hide on a press or when the pointer leaves. Waiting is an event: add
 * kit_tip_timeout to the poll and call kit_tip_tick when it is due. */
void kit_tip_begin(Kit *k);
void kit_tip_for(Kit *k, int kind, int index, const char *text);
void kit_tip_motion(Kit *k, double x, double y, int kind, int index);
void kit_tip_hide(Kit *k);
int kit_tip_timeout(const Kit *k);
void kit_tip_tick(Kit *k);
void kit_tip_draw(Kit *k, cairo_t *cr, double W, double H);

void kit_speak(const Kit *k, SpeechPriority priority, const char *text);
/* Tell the kit which message is shown now (ok: a good one, that is taken away after OK_MESSAGE_MS). */
void kit_message_shown(Kit *k, char *msg, int *level, bool ok);
int kit_speech_timeout(const Kit *k);
void kit_speech_tick(Kit *k);

void kit_color(cairo_t *cr, PacColor c, double alpha);
void kit_round_rect(cairo_t *cr, double x, double y, double w, double h, double r);
void kit_set_font(Kit *k, cairo_t *cr, bool bold, double px);
/* Whether a font of symbols (Symbols Nerd Font) is installed: without it kit_symbol draws nothing, and a window uses a word. */
bool kit_has_symbols(const Kit *k);
/* One symbol (a code point of a Nerd Font, as UTF-8) centered on (cx, cy), px high. */
void kit_symbol(Kit *k, cairo_t *cr, double cx, double cy, double px, const char *glyph, PacColor c);
/* Text with its middle at cy, fitted to max_w; returns its width. */
double kit_label(Kit *k, cairo_t *cr, double x, double cy, double max_w, const char *s, bool bold, double px, PacColor c);
double kit_label_width(Kit *k, cairo_t *cr, const char *s, bool bold, double px);
/* A place that can be clicked (and reached with the keyboard if focusable), cut to the visible part clip0..clip1. */
void kit_add_hit(Kit *k, double x, double y, double w, double h, int kind, int index, bool focusable, double clip0, double clip1);
bool kit_is_focus(const Kit *k, int kind, int index);
bool kit_is_hover(const Kit *k, int kind, int index);
int kit_focus_position(const Kit *k);
void kit_move_focus(Kit *k, int step);
/* The same for any view that scrolls (`right` is the right edge that its bar is drawn against: the window's width for the window's own). */
void kit_scroll_clamp(KitScroll *s);
void kit_scroll_end(Kit *k, KitScroll *s, cairo_t *cr, double right, double top, double content_h);
bool kit_scroll_pointer(Kit *k, KitScroll *s, double x, double y, int button);

/* Keeps the scroll within the last known content, before it is used to draw (else a frame is drawn out of range and then fixed). */
void kit_clamp_scroll(Kit *k);
/* The thin scroll bar at the right edge of a view of height k->view_h starting at top (nothing if all fits); remembers where it is. */
void kit_draw_scrollbar(Kit *k, cairo_t *cr, double W, double top);
/* The end of drawing a scrolling view that starts at top: takes content_h (the height of all of it), brings the scroll back into
 * range (drawn again if it had to move) and draws the scroll bar. */
void kit_end_scroll(Kit *k, cairo_t *cr, double W, double top, double content_h);
/* Lets the pointer drag it (or click on its track); true if the event was for the scroll bar and is used up (the caller redraws on k->dirty). */
bool kit_scrollbar_pointer(Kit *k, double x, double y, int button);
int kit_hit_at(const Kit *k, double x, double y);
void kit_focus_ring(Kit *k, cairo_t *cr, double x, double y, double w, double h, double r);
void kit_button(Kit *k, cairo_t *cr, double x, double y, double w, double h, const char *text, bool primary,
                bool enabled, int kind, int index, bool focusable, double clip0, double clip1);
/* The window's body and border, its title and the button that closes it (a hit of kind close_kind). Returns where
 * the content starts. */
/* A thin line across the content (a separator between rows that are far apart): x and width as the content, at y. */
void kit_rule(Kit *k, cairo_t *cr, double x, double y, double w);
double kit_frame(Kit *k, cairo_t *cr, const char *title, int close_kind);
/* A PNG made at most side across (square, from the middle) so that drawing it is cheap; NULL if it is not one that can be read. */
cairo_surface_t *kit_load_square(const char *path, int side);
/* A picture in a circle: the surface (as made by kit_load_square), or a person's shape where there is none. */
void kit_round_picture(Kit *k, cairo_t *cr, cairo_surface_t *img, double cx, double cy, double r);
void kit_toggle_switch(Kit *k, cairo_t *cr, double x, double cy, bool on);
/* A gauge: its track, the fill up to fraction (0 to 1), and a tick where something begins (tick 0: none). */
void kit_gauge(Kit *k, cairo_t *cr, double x, double y, double w, double h, double fraction, double tick, PacColor fill);
/* A line of how a number has been: the n readings v (the oldest first) of a window of `capacity` of them, the newest at the right edge of the
 * rectangle, with a dot at its end. Its range is never less than min_span or min_rel of the highest (so that a quiet number does not look wild);
 * zero_based starts it at 0 (a speed or a share), else the range is centered on the readings. */
void kit_sparkline(Kit *k, cairo_t *cr, double x, double y, double w, double h, const double *v, int n, int capacity,
                   double min_span, double min_rel, bool zero_based, PacColor c);

/* ---- editing a line of text (a name, a path): TextEdit with the window's clipboard, drawing and mouse ---- */

/* A key for a text box. Copy, cut and paste use the clipboard (Ctrl+C, Ctrl+X, Ctrl+V, Ctrl+Insert, Shift+Delete, Shift+Insert); Shift is read from the
 * window. `held` is the key callback's. Returns TE_IGNORED for what is not a key of a text box (Enter, Escape, Tab, the arrows up and down: the
 * caller's), else what changed. */
TextEditKey kit_edit_key(Kit *k, TextEdit *e, uint32_t keysym, const char *text, unsigned held);
/* Draws the text in the box from x, as wide as w, its middle at cy, at the text size px (design pixels, as kit_label's): scrolled so that the caret is
 * seen, the selection behind it, and the caret. */
void kit_edit_draw(Kit *k, cairo_t *cr, TextEdit *e, double x, double cy, double w, double px, PacColor color, bool caret);
/* The pointer, for a box drawn at x, w and px as above: button 1 (pressed) puts the caret at the pointer (Shift grows the selection, two clicks select a
 * word, three all), 0 (moved) with the button held selects, 3 (released) ends it. The caller sends the press only for a place inside the box; moves and
 * the release always. True if it was for the text. */
bool kit_edit_pointer(Kit *k, TextEdit *e, double x, double w, double px, double pointer_x, int button);

/* Ctrl+V (or Shift+Insert) for a `Field` (a line edited at its end: a password, a search): true if `sym` with `held` is that key. */
static inline bool kit_is_paste_key(uint32_t sym, unsigned held) {
    return ((held & FIELD_CTRL) && (sym == XKB_KEY_v || sym == XKB_KEY_V)) || ((held & FIELD_SHIFT) && sym == XKB_KEY_Insert);
}
typedef enum { KIT_PASTE_OK, KIT_PASTE_NONE /* nothing to paste: not text */, KIT_PASTE_TOO_LONG /* the field is as it was (replace: empty) */ } KitPaste;
/* Pastes the clipboard's text into the field, replacing what is there (`replace`) or after it, at most `max_chars` characters (0: what the field holds).
 * Wipes its copy of the text: a field may be a password. */
static inline KitPaste kit_paste_field(Kit *k, Field *f, size_t max_chars, bool replace) {
    char pasted[FIELD_MAX];
    KitPaste r = KIT_PASTE_NONE;
    if (win_paste(k->win, pasted, sizeof(pasted))) {
        Field keep = *f;
        if (replace) field_clear(f);
        if (field_append(f, pasted) && (!max_chars || field_chars(f) <= max_chars)) {
            r = KIT_PASTE_OK;
        } else {
            r = KIT_PASTE_TOO_LONG;
            field_clear(f);
            if (!replace) *f = keep;
        }
        explicit_bzero(&keep, sizeof(keep));
    }
    explicit_bzero(pasted, sizeof(pasted));
    return r;
}

/* ---- text for the person to copy: a message, a detail, a value (not a button, which is for pressing) ---- */

/* Starts a frame: forgets the hits and the texts of the last one. A window calls it where it used to set nhits to 0. */
void kit_begin(Kit *k);
/* kit_label that the person can select with the pointer and copy (the selection is kept while the text is the same; a long text is cut with "…" until
 * it is selected). Returns the width of the text drawn. At most KIT_SELS of them are selectable in a frame. */
double kit_text(Kit *k, cairo_t *cr, double x, double cy, double max_w, const char *s, double px, PacColor c);
/* A key press, first: Ctrl+C or Ctrl+Insert copies what is selected (true: it was for that). Any other key forgets the selection and is not taken. */
bool kit_text_key(Kit *k, uint32_t keysym, unsigned held);
/* A pointer event (button as the window's pointer handler has it), first: a press on a text starts a selection (a drag grows it, two clicks select a
 * word, three all), a press anywhere else forgets it. True if it was for a text, so that the window does nothing else with it. */
bool kit_text_pointer(Kit *k, double x, double y, int button);

/* ---- text to select and copy, not to edit (a value, a path, an error): a TextEdit that is only read ---- */

/* Sets the text of the label (see textedit_set_label): call it as often as the label is drawn; the selection stays while the text is the same. */
void kit_select_set(TextEdit *e, const char *utf8);
/* A key for the label that has the focus: the cursor keys, Ctrl+A (select all) and Ctrl+C or Ctrl+Insert (copy, to the clipboard). TE_IGNORED for any
 * other key. */
TextEditKey kit_select_key(Kit *k, TextEdit *e, uint32_t keysym, unsigned held);
/* Draws the label at x (its middle at cy, w wide, at the text size px) with the selection behind it, and no caret. */
void kit_select_draw(Kit *k, cairo_t *cr, TextEdit *e, double x, double cy, double w, double px, PacColor color);
/* The pointer, as kit_edit_pointer's, for the label drawn at x, w and px: a press selects from the pointer, a drag grows it, two clicks select a
 * word, three all. The caller sends the press only for a place inside the label. */
bool kit_select_pointer(Kit *k, TextEdit *e, double x, double w, double px, double pointer_x, int button);

#endif
