#ifndef PACOMMON_FILEURI_H
#define PACOMMON_FILEURI_H

#include <stdbool.h>
#include <ctype.h>
#include <stddef.h>
#include <string.h>

/* file: URIs, as the clipboard and drag and drop carry files (text/uri-list): "/home/me/a b.txt" is "file:///home/me/a%20b.txt". */

/* "file://" and an absolute path, with every byte but letters, digits and those in `keep` written as %XX. False if the path is not absolute or
 * does not fit. What fileuri_encode and thumbnail.c's thumb_uri (which keeps more, as GLib does) are made of; static inline, so that a tool with
 * only one of them needs no other file. */
static inline bool fileuri_write(const char *path, const char *keep, char *out, size_t size) {
    static const char hex[] = "0123456789ABCDEF";
    if (path[0] != '/' || size < 9) return false;
    memcpy(out, "file://", 7);
    size_t n = 7;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        bool plain = isalnum(*p) || strchr(keep, *p) != NULL;
        if (n + (plain ? 1 : 3) >= size) return false;
        if (plain) {
            out[n++] = (char)*p;
        } else {
            out[n++] = '%';
            out[n++] = hex[*p >> 4];
            out[n++] = hex[*p & 15];
        }
    }
    out[n] = '\0';
    return true;
}

/* The URI of an absolute path: every byte but letters, digits, "-._~" and "/" is written as %XX. False if the path is not absolute or does not fit. */
bool fileuri_encode(const char *path, char *out, size_t size);

/* The path of a file URI ("file:///a", or "file://localhost/a"; the scheme in any case). False for another scheme or host, a path that is not
 * absolute, a bad % escape, a NUL or a line break in the result, or one that does not fit. Nothing is read past `len` bytes (a line of a URI list). */
bool fileuri_decode(const char *uri, size_t len, char *out, size_t size);

#endif
