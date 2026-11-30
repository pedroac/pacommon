#ifndef PACOMMON_FILEURI_H
#define PACOMMON_FILEURI_H

#include <stdbool.h>
#include <stddef.h>

/* file: URIs, as the clipboard and drag and drop carry files (text/uri-list): "/home/me/a b.txt" is "file:///home/me/a%20b.txt". */

/* The URI of an absolute path: every byte but letters, digits, "-._~" and "/" is written as %XX. False if the path is not absolute or does not fit. */
bool fileuri_encode(const char *path, char *out, size_t size);

/* The path of a file URI ("file:///a", or "file://localhost/a"; the scheme in any case). False for another scheme or host, a path that is not
 * absolute, a bad % escape, a NUL or a line break in the result, or one that does not fit. Nothing is read past `len` bytes (a line of a URI list). */
bool fileuri_decode(const char *uri, size_t len, char *out, size_t size);

#endif
