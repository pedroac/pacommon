#ifndef PACOMMON_MD5_H
#define PACOMMON_MD5_H

#include <stddef.h>

/* MD5 (RFC 1321), for what has to be named as other programs name it: the freedesktop thumbnails are files called after the MD5 of the file's URI. Not
 * for anything that needs a hash to be hard to forge. */

/* The 32 lowercase hex digits of the MD5 of the n bytes of data, and a NUL: out has 33 bytes. */
void md5_hex(const void *data, size_t n, char out[33]);

#endif
