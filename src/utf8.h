#ifndef UTF8_H
#define UTF8_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* Decodes one strictly valid UTF-8 sequence (no overlongs, surrogates or code points
 * above U+10FFFF). Returns its length in bytes and stores the code point, or returns 0
 * if s does not start with a valid sequence. s must be NUL-terminated. */
int utf8_decode(const char *s, uint32_t *cp);

/* Whether the n bytes of s are valid UTF-8 (as utf8_decode takes it) and have no control character (below U+0020, or
 * DEL): text that is safe to put in a one line field. Used for what comes from outside, such as an input method. */
bool utf8_plain(const char *s, size_t n);

/* Writes cp as UTF-8 to out (room for 4 bytes; no NUL) and returns its length, or 0 (nothing written) for a surrogate or a value
 * above U+10FFFF. */
int utf8_encode(uint32_t cp, char *out);

/* Where to cut s so as not to cut a character in two: n, moved back to the start of the character it is in. s[n] must be readable (n at most
 * strlen(s)); a cut at n bytes of a valid string gives a whole string. */
size_t utf8_boundary(const char *s, size_t n);

/* Replaces every byte of the NUL-ended s that is not part of a strictly valid sequence (as utf8_decode takes it) with '?', in place. Text from
 * outside that is to be drawn as it is (Cairo rejects broken UTF-8). */
void utf8_scrub(char *s);

#endif
