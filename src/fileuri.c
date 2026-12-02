#include "fileuri.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

bool fileuri_encode(const char *path, char *out, size_t size) {
    return fileuri_write(path, "-._~/", out, size);
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool fileuri_decode(const char *uri, size_t len, char *out, size_t size) {
    while (len > 0 && (uri[len - 1] == '\r' || uri[len - 1] == '\n' || uri[len - 1] == ' ')) len--;   /* the end of the line */
    if (len < 8 || strncasecmp(uri, "file://", 7) != 0) return false;
    const char *p = uri + 7, *end = uri + len;
    if (strncasecmp(p, "localhost/", 10) == 0) p += 9;
    if (p >= end || *p != '/') return false;   /* another host, or no path */
    size_t n = 0;
    for (; p < end; p++) {
        int c = (unsigned char)*p;
        if (c == '%') {
            if (p + 2 >= end) return false;   /* "%" and two digits */
            int hi = hex_value(p[1]), lo = hex_value(p[2]);
            if (hi < 0 || lo < 0) return false;
            c = hi * 16 + lo;
            p += 2;
        }
        if (c == 0 || c == '\n' || c == '\r' || n + 1 >= size) return false;
        out[n++] = (char)c;
    }
    out[n] = '\0';
    return n > 0;
}
