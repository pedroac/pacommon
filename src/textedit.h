#ifndef PACOMMON_TEXTEDIT_H
#define PACOMMON_TEXTEDIT_H

#include "field.h"
#include "tunables.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One line of text that is edited anywhere in it, as a person expects of a text box: a caret that the cursor keys move (a word at a time with
 * Ctrl), a selection (Shift with the cursor keys, the mouse, Ctrl+A), Backspace and Delete (a word with Ctrl), and typing or pasting over what is
 * selected. For a name or a path. Not for a password: Field is, which is only edited at its end and wiped. Nothing here knows of a window or of the
 * clipboard (`textedit_key` says that a copy, cut or paste was asked for; the window's kit does it), so it is tested with no display.
 *
 * Data: the text (TEXTEDIT_MAX bytes of valid UTF-8 with no control character), and two byte offsets, always on the start of a character. The caret is
 * `cursor`; the selection is what is between `anchor` and `cursor` (equal: nothing selected). A character is a code point: a letter and the accent that
 * follows it are two (they are moved over one after the other). */
typedef struct {
    char text[TEXTEDIT_MAX];
    size_t len;
    size_t cursor, anchor;
    double scroll;           /* how far the text is scrolled left to keep the caret in view (pixels: kept by the drawing) */
    bool dragging;           /* the left button is down, and the pointer selects */
    long long click_ms;      /* the last click, for double and triple clicks */
    double click_x;
    int clicks;
} TextEdit;

typedef enum {
    TE_IGNORED,   /* not a key for a text box (the caller may use it) */
    TE_MOVED,     /* the caret or the selection changed */
    TE_EDITED,    /* the text changed */
    TE_FULL,      /* it is text and it does not fit (or is not plain text): nothing changed */
    TE_COPY,      /* the selection is to be put in the clipboard (nothing changed) */
    TE_CUT,       /* the same, and then taken out: textedit_delete_selection */
    TE_PASTE      /* the clipboard is to be put in, over the selection: textedit_insert */
} TextEditKey;

void textedit_clear(TextEdit *e);
/* Sets the text, the caret at the end. All of it is selected if select_all (so that typing replaces it). False, with the text empty, if it is not plain
 * UTF-8 or does not fit. */
bool textedit_set(TextEdit *e, const char *utf8, bool select_all);
bool textedit_has_selection(const TextEdit *e);
/* The selection's bytes, from < to (both the caret when nothing is selected). */
void textedit_range(const TextEdit *e, size_t *from, size_t *to);
/* The selected text into out (NUL-ended, cut at size - 1 on a character); its length. */
size_t textedit_selected(const TextEdit *e, char *out, size_t size);

/* Types utf8 over the selection (or at the caret). Plain text only: a control character, a line break or invalid UTF-8 refuses all of it. False, with
 * nothing changed, if it does not fit or is refused. */
bool textedit_insert(TextEdit *e, const char *utf8);
/* Takes out the selection; true if there was one. */
bool textedit_delete_selection(TextEdit *e);
/* Backspace (forward false) or Delete: the selection, else a character (or a word). True if the text changed. */
bool textedit_delete(TextEdit *e, bool forward, bool word);

/* Moves the caret a character (or a word) left or right; with `extend` the selection grows, else it ends (a left key with a selection goes to its
 * start, a right key to its end). */
void textedit_move(TextEdit *e, int direction, bool word, bool extend);
void textedit_home_end(TextEdit *e, bool end, bool extend);
void textedit_select_all(TextEdit *e);
/* The caret to byte offset `at` (moved onto a character start); with `extend` the selection stays anchored. */
void textedit_set_cursor(TextEdit *e, size_t at, bool extend);
/* Selects the word that byte offset `at` is in (or the spaces, or the punctuation, it is among). */
void textedit_select_word(TextEdit *e, size_t at);
/* A press of the left button at byte offset `at`: one click puts the caret there (extend: grows the selection), two select a word, three all of it.
 * `now_ms` and `x` tell how a click follows the last one. */
void textedit_click(TextEdit *e, size_t at, double x, long long now_ms, bool extend);

/* One key press: `keysym` (X11's), `text` what it types (UTF-8, may be NULL), and `mods` the FIELD_CTRL, FIELD_ALT, FIELD_LOGO and FIELD_SHIFT held. */
TextEditKey textedit_key(TextEdit *e, uint32_t keysym, const char *text, unsigned mods);

/* Text that is shown to be selected and copied, not edited (a label: kit_select_*). Sets it to utf8 with control characters made spaces and the
 * end cut at a character, nothing selected and the start in view. Returns whether the text changed: when it did not, the selection stays (so a label
 * that is drawn again with the same text keeps what the person selected). */
bool textedit_set_label(TextEdit *e, const char *utf8);
/* textedit_key for it: only what does not change the text (the cursor keys, Home and End, Ctrl+A to select all, Ctrl+C and Ctrl+Insert, which
 * answer TE_COPY); every other key is TE_IGNORED. */
TextEditKey textedit_key_readonly(TextEdit *e, uint32_t keysym, unsigned mods);

#endif
