#include "textedit.h"
#include "utf8.h"
#include <ctype.h>
#include <string.h>

/* X11 keysyms, as numbers (as field.c does: no xkbcommon here). */
enum {
    KS_BackSpace = 0xff08, KS_Home = 0xff50, KS_Left = 0xff51, KS_Right = 0xff53, KS_End = 0xff57, KS_Insert = 0xff63, KS_Delete = 0xffff,
    KS_KP_Home = 0xff95, KS_KP_Left = 0xff96, KS_KP_Right = 0xff98, KS_KP_End = 0xff9c, KS_KP_Delete = 0xff9f,
};

void textedit_clear(TextEdit *e) {
    memset(e, 0, sizeof(*e));
}

static size_t prev_char(const TextEdit *e, size_t at) {
    if (at == 0) return 0;
    at--;
    while (at > 0 && ((unsigned char)e->text[at] & 0xC0) == 0x80) at--;
    return at;
}

static size_t next_char(const TextEdit *e, size_t at) {
    if (at >= e->len) return e->len;
    at++;
    while (at < e->len && ((unsigned char)e->text[at] & 0xC0) == 0x80) at++;
    return at;
}

/* A letter, digit or underscore (or anything beyond ASCII: a letter of another script) is part of a word; spaces and punctuation, "/" and "." among
 * them, separate them, so that a path is moved over a folder at a time. */
static bool word_char_at(const TextEdit *e, size_t at) {
    uint32_t cp;
    if (utf8_decode(e->text + at, &cp) == 0) return true;
    return cp >= 0x80 || isalnum((int)cp) || cp == '_';
}

static size_t word_left(const TextEdit *e, size_t at) {
    while (at > 0 && !word_char_at(e, prev_char(e, at))) at = prev_char(e, at);
    while (at > 0 && word_char_at(e, prev_char(e, at))) at = prev_char(e, at);
    return at;
}

static size_t word_right(const TextEdit *e, size_t at) {
    while (at < e->len && !word_char_at(e, at)) at = next_char(e, at);
    while (at < e->len && word_char_at(e, at)) at = next_char(e, at);
    return at;
}

bool textedit_set(TextEdit *e, const char *utf8, bool select_all) {
    textedit_clear(e);
    size_t n = strlen(utf8);
    if (n >= sizeof(e->text) || !utf8_plain(utf8, n)) return false;
    memcpy(e->text, utf8, n + 1);
    e->len = n;
    e->cursor = n;
    e->anchor = select_all ? 0 : n;
    return true;
}

bool textedit_has_selection(const TextEdit *e) { return e->cursor != e->anchor; }

void textedit_range(const TextEdit *e, size_t *from, size_t *to) {
    *from = e->cursor < e->anchor ? e->cursor : e->anchor;
    *to = e->cursor < e->anchor ? e->anchor : e->cursor;
}

size_t textedit_selected(const TextEdit *e, char *out, size_t size) {
    size_t from, to;
    textedit_range(e, &from, &to);
    if (size == 0) return 0;
    size_t n = to - from;
    if (n > size - 1) {
        n = size - 1;
        while (n > 0 && ((unsigned char)e->text[from + n] & 0xC0) == 0x80) n--;   /* not in the middle of a character */
    }
    memcpy(out, e->text + from, n);
    out[n] = '\0';
    return n;
}

bool textedit_delete_selection(TextEdit *e) {
    size_t from, to;
    textedit_range(e, &from, &to);
    if (from == to) return false;
    memmove(e->text + from, e->text + to, e->len - to + 1);
    e->len -= to - from;
    e->cursor = e->anchor = from;
    return true;
}

bool textedit_insert(TextEdit *e, const char *utf8) {
    size_t n = strlen(utf8);
    if (n == 0) return true;
    if (!utf8_plain(utf8, n)) return false;
    size_t from, to;
    textedit_range(e, &from, &to);
    if (e->len - (to - from) + n >= sizeof(e->text)) return false;
    memmove(e->text + from + n, e->text + to, e->len - to + 1);
    memcpy(e->text + from, utf8, n);
    e->len = e->len - (to - from) + n;
    e->cursor = e->anchor = from + n;
    return true;
}

bool textedit_delete(TextEdit *e, bool forward, bool word) {
    if (textedit_delete_selection(e)) return true;
    size_t at = e->cursor, other = forward ? (word ? word_right(e, at) : next_char(e, at)) : (word ? word_left(e, at) : prev_char(e, at));
    if (other == at) return false;
    e->anchor = other;   /* select what goes, and take it out */
    return textedit_delete_selection(e);
}

void textedit_move(TextEdit *e, int direction, bool word, bool extend) {
    if (!extend && textedit_has_selection(e)) {   /* a key that moves ends the selection, at the edge that it moves toward */
        size_t from, to;
        textedit_range(e, &from, &to);
        e->cursor = e->anchor = direction < 0 ? from : to;
        return;
    }
    size_t at = e->cursor;
    at = direction < 0 ? (word ? word_left(e, at) : prev_char(e, at)) : (word ? word_right(e, at) : next_char(e, at));
    e->cursor = at;
    if (!extend) e->anchor = at;
}

void textedit_home_end(TextEdit *e, bool end, bool extend) {
    e->cursor = end ? e->len : 0;
    if (!extend) e->anchor = e->cursor;
}

void textedit_select_all(TextEdit *e) {
    e->anchor = 0;
    e->cursor = e->len;
}

void textedit_set_cursor(TextEdit *e, size_t at, bool extend) {
    if (at > e->len) at = e->len;
    while (at > 0 && at < e->len && ((unsigned char)e->text[at] & 0xC0) == 0x80) at--;
    e->cursor = at;
    if (!extend) e->anchor = at;
}

void textedit_select_word(TextEdit *e, size_t at) {
    if (at > e->len) at = e->len;
    if (e->len == 0) return;
    /* The run of the same kind (word characters, or the others) that holds the character at `at`, or before it at the end. */
    size_t here = at < e->len ? at : prev_char(e, at);
    while (here > 0 && ((unsigned char)e->text[here] & 0xC0) == 0x80) here--;
    bool kind = word_char_at(e, here);
    size_t from = here, to = next_char(e, here);
    while (from > 0 && word_char_at(e, prev_char(e, from)) == kind) from = prev_char(e, from);
    while (to < e->len && word_char_at(e, to) == kind) to = next_char(e, to);
    e->anchor = from;
    e->cursor = to;
}

void textedit_click(TextEdit *e, size_t at, double x, long long now_ms, bool extend) {
    bool again = e->clicks > 0 && now_ms - e->click_ms <= TEXTEDIT_CLICK_MS && x - e->click_x < 5 && e->click_x - x < 5;
    e->clicks = again ? e->clicks + 1 : 1;
    e->click_ms = now_ms;
    e->click_x = x;
    if (e->clicks == 2) textedit_select_word(e, at);
    else if (e->clicks >= 3) textedit_select_all(e);
    else textedit_set_cursor(e, at, extend);
}

static unsigned lower(uint32_t sym) { return sym >= 'A' && sym <= 'Z' ? sym + 32 : sym; }

TextEditKey textedit_key(TextEdit *e, uint32_t sym, const char *text, unsigned mods) {
    bool ctrl = mods & FIELD_CTRL, alt = mods & FIELD_ALT, logo = mods & FIELD_LOGO, shift = mods & FIELD_SHIFT;
    switch (sym) {
    case KS_Left: case KS_KP_Left: textedit_move(e, -1, ctrl, shift); return TE_MOVED;
    case KS_Right: case KS_KP_Right: textedit_move(e, 1, ctrl, shift); return TE_MOVED;
    case KS_Home: case KS_KP_Home: textedit_home_end(e, false, shift); return TE_MOVED;
    case KS_End: case KS_KP_End: textedit_home_end(e, true, shift); return TE_MOVED;
    case KS_BackSpace: return textedit_delete(e, false, ctrl) ? TE_EDITED : TE_IGNORED;
    case KS_Delete: case KS_KP_Delete:
        if (shift && !ctrl) return TE_CUT;   /* the old way to cut */
        return textedit_delete(e, true, ctrl) ? TE_EDITED : TE_IGNORED;
    case KS_Insert:
        if (ctrl) return TE_COPY;            /* and the old way to copy and paste */
        if (shift) return TE_PASTE;
        return TE_IGNORED;
    default: break;
    }
    if (ctrl && !alt && !logo) {
        switch (lower(sym)) {
        case 'a': textedit_select_all(e); return TE_MOVED;
        case 'c': return TE_COPY;
        case 'x': return TE_CUT;
        case 'v': return TE_PASTE;
        case 'u': { bool had = e->len > 0; textedit_select_all(e); textedit_delete_selection(e); return had ? TE_EDITED : TE_IGNORED; }   /* as Field does */
        default: return TE_IGNORED;
        }
    }
    if (ctrl || alt || logo || !text || !text[0] || (unsigned char)text[0] < 0x20 || text[0] == 0x7f) return TE_IGNORED;
    if (!utf8_plain(text, strlen(text))) return TE_IGNORED;   /* not text (or has a control character): it is not that there is no room */
    return textedit_insert(e, text) ? TE_EDITED : TE_FULL;
}

bool textedit_set_label(TextEdit *e, const char *utf8) {
    char buf[TEXTEDIT_MAX];
    size_t n = strlen(utf8);
    if (n >= sizeof(buf)) n = utf8_boundary(utf8, sizeof(buf) - 1);
    for (size_t i = 0; i < n; i++) buf[i] = (unsigned char)utf8[i] < 0x20 || utf8[i] == 0x7f ? ' ' : utf8[i];
    buf[n] = '\0';
    if (!utf8_plain(buf, n)) buf[n = 0] = '\0';
    if (n == e->len && !memcmp(buf, e->text, n)) return false;
    textedit_set(e, buf, false);
    e->cursor = e->anchor = 0;
    return true;
}

TextEditKey textedit_key_readonly(TextEdit *e, uint32_t sym, unsigned mods) {
    bool ctrl = mods & FIELD_CTRL, alt = mods & FIELD_ALT, logo = mods & FIELD_LOGO;
    switch (sym) {
    case KS_Left: case KS_KP_Left: case KS_Right: case KS_KP_Right: case KS_Home: case KS_KP_Home: case KS_End: case KS_KP_End: break;
    case KS_Insert: if (!ctrl) return TE_IGNORED; break;
    default:
        if (!ctrl || alt || logo || (lower(sym) != 'a' && lower(sym) != 'c')) return TE_IGNORED;
    }
    return textedit_key(e, sym, NULL, mods);
}
