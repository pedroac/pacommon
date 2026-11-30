#define _GNU_SOURCE
#include "thumbnail.h"
#include "atomic_file.h"
#include "md5.h"
#include "paths.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PNG_SIG "\x89PNG\r\n\x1a\n"
#define HEAD_MAX 65536       /* the text chunks are before the picture: this much of the file is read to find them */
#define PNG_MAX (16u << 20)  /* a thumbnail is at most this large (a 1024 pixel one is far smaller) */
#define LIST_FILE_MAX (1u << 20)

int thumb_pixels(ThumbSize s) { return s == THUMB_NORMAL ? 128 : s == THUMB_LARGE ? 256 : s == THUMB_XLARGE ? 512 : 1024; }
const char *thumb_size_name(ThumbSize s) { return s == THUMB_NORMAL ? "normal" : s == THUMB_LARGE ? "large" : s == THUMB_XLARGE ? "x-large" : "xx-large"; }

bool thumb_uri(const char *path, char *out, size_t size) {
    static const char hex[] = "0123456789ABCDEF";
    if (path[0] != '/' || size < 9) return false;
    memcpy(out, "file://", 7);
    size_t n = 7;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        bool plain = isalnum(*p) || strchr("-._~!$&'()*+,;=:@/", *p) != NULL;   /* what GLib's g_filename_to_uri leaves as it is */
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

bool thumb_cache_dir(char *out, size_t size) {
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    int n;
    if (xdg && xdg[0] == '/') n = snprintf(out, size, "%s/thumbnails", xdg);
    else if (home && home[0] == '/') n = snprintf(out, size, "%s/.cache/thumbnails", home);
    else return false;
    return n > 0 && (size_t)n < size;
}

bool thumb_path(const char *file, ThumbSize size, char *out, size_t outsize) {
    char uri[3 * PATH_MAX + 16], dir[PATH_MAX], md5[33];
    if (!thumb_uri(file, uri, sizeof(uri)) || !thumb_cache_dir(dir, sizeof(dir))) return false;
    md5_hex(uri, strlen(uri), md5);
    int n = snprintf(out, outsize, "%s/%s/%s.png", dir, thumb_size_name(size), md5);
    return n > 0 && (size_t)n < outsize;
}

/* ---- the text chunks of a PNG ---- */

static uint32_t be32(const unsigned char *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

bool thumb_png_text(const unsigned char *png, size_t len, const char *key, char *out, size_t size) {
    if (len < 8 || memcmp(png, PNG_SIG, 8) != 0) return false;
    size_t klen = strlen(key);
    for (size_t at = 8; at + 12 <= len;) {
        uint32_t n = be32(png + at);
        const unsigned char *type = png + at + 4, *data = png + at + 8;
        if (n > len - at - 12) return false;   /* a chunk that does not fit in what there is */
        if (memcmp(type, "IDAT", 4) == 0 || memcmp(type, "IEND", 4) == 0) return false;   /* the text is before the picture */
        if (memcmp(type, "tEXt", 4) == 0 && n > klen && memcmp(data, key, klen) == 0 && data[klen] == 0) {
            size_t vl = n - klen - 1;
            if (vl >= size) return false;
            memcpy(out, data + klen + 1, vl);
            out[vl] = '\0';
            return true;
        }
        at += 12 + n;
    }
    return false;
}

static unsigned char *read_file(const char *path, size_t max, size_t *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) fd = open(path, O_RDONLY | O_CLOEXEC);   /* a link is fine for a list that the system keeps */
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) { close(fd); return NULL; }
    size_t want = (size_t)st.st_size < max ? (size_t)st.st_size : max;
    unsigned char *buf = malloc(want + 1);   /* a file's size is only known when it is read */
    if (!buf) { close(fd); return NULL; }
    size_t got = 0;
    while (got < want) {
        ssize_t n = read(fd, buf + got, want - got);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += (size_t)n;
    }
    close(fd);
    buf[got] = '\0';
    *len = got;
    return buf;
}

bool thumb_valid(const char *png_path, time_t mtime, off_t size) {
    int fd = open(png_path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    unsigned char head[HEAD_MAX];
    ssize_t n = read(fd, head, sizeof(head));
    close(fd);
    if (n <= 0) return false;
    char value[64];
    if (!thumb_png_text(head, (size_t)n, "Thumb::MTime", value, sizeof(value))) return false;
    char *end;
    double m = strtod(value, &end);   /* some write "1789507402.000000" */
    if (end == value || (long long)m != (long long)mtime) return false;
    if (thumb_png_text(head, (size_t)n, "Thumb::Size", value, sizeof(value))) {
        long long s = strtoll(value, &end, 10);
        if (end == value || s != (long long)size) return false;
    }
    return true;
}

bool thumb_find(const char *file, time_t mtime, off_t size, int want_pixels, char *out, size_t outsize) {
    /* The sizes that are large enough, the smallest first; then those that are not, the largest first. */
    ThumbSize order[THUMB_SIZES];
    int n = 0;
    for (int s = 0; s < THUMB_SIZES; s++)
        if (thumb_pixels((ThumbSize)s) >= want_pixels) order[n++] = (ThumbSize)s;
    for (int s = THUMB_SIZES - 1; s >= 0; s--)
        if (thumb_pixels((ThumbSize)s) < want_pixels) order[n++] = (ThumbSize)s;
    for (int i = 0; i < n; i++) {
        if (!thumb_path(file, order[i], out, outsize)) return false;
        if (thumb_valid(out, mtime, size)) return true;
    }
    return false;
}

static uint32_t crc32_of(const unsigned char *p, size_t n) {
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    }
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 255] ^ (c >> 8);
    return c ^ 0xffffffffu;
}

/* A tEXt chunk: its length, "tEXt", key, NUL, value, and the CRC of what is after the length. Returns its size. */
static size_t put_text(unsigned char *out, const char *key, const char *value) {
    size_t kl = strlen(key), vl = strlen(value), n = kl + 1 + vl;
    out[0] = (unsigned char)(n >> 24); out[1] = (unsigned char)(n >> 16); out[2] = (unsigned char)(n >> 8); out[3] = (unsigned char)n;
    memcpy(out + 4, "tEXt", 4);
    memcpy(out + 8, key, kl);
    out[8 + kl] = 0;
    memcpy(out + 9 + kl, value, vl);
    uint32_t c = crc32_of(out + 4, 4 + n);
    out[8 + n] = (unsigned char)(c >> 24); out[9 + n] = (unsigned char)(c >> 16); out[10 + n] = (unsigned char)(c >> 8); out[11 + n] = (unsigned char)c;
    return 12 + n;
}

/* Is the chunk at `at` a text chunk that says one of the things that this puts in (and so that it replaces)? */
static bool is_ours(const unsigned char *png, size_t at, uint32_t n) {
    static const char *const keys[] = { "Thumb::URI", "Thumb::MTime", "Thumb::Size" };
    if (memcmp(png + at + 4, "tEXt", 4) != 0) return false;
    for (size_t k = 0; k < sizeof(keys) / sizeof(*keys); k++) {
        size_t kl = strlen(keys[k]);
        if (n > kl && memcmp(png + at + 8, keys[k], kl) == 0 && png[at + 8 + kl] == 0) return true;
    }
    return false;
}

unsigned char *thumb_png_with_text(const unsigned char *png, size_t len, const char *uri, long long mtime, long long file_size, size_t *out_len) {
    if (len < 8 + 25 || memcmp(png, PNG_SIG, 8) != 0 || memcmp(png + 12, "IHDR", 4) != 0) return NULL;
    size_t ihdr_end = 8 + 12 + be32(png + 8);   /* the signature and the first chunk */
    if (ihdr_end > len) return NULL;
    char mt[32], sz[32];
    snprintf(mt, sizeof(mt), "%lld", mtime);
    snprintf(sz, sizeof(sz), "%lld", file_size);
    /* Each chunk is 12 bytes (length, type, CRC) and its key, a NUL and its value. */
    size_t extra = 3 * 12 + (sizeof("Thumb::URI") + strlen(uri)) + (sizeof("Thumb::MTime") + strlen(mt)) + (sizeof("Thumb::Size") + strlen(sz));   /* sizeof counts the NUL */
    unsigned char *out = malloc(len + extra);   /* the picture and three small chunks: its size is only known now */
    if (!out) return NULL;
    memcpy(out, png, ihdr_end);
    size_t at = ihdr_end;
    at += put_text(out + at, "Thumb::URI", uri);
    at += put_text(out + at, "Thumb::MTime", mt);
    at += put_text(out + at, "Thumb::Size", sz);
    /* The rest as it was, but for what the program that made the picture said of the same things: those are replaced, not repeated (some write a path
     * where the URI goes). Its other text (the length of a video) stays. */
    for (size_t in = ihdr_end; in < len;) {
        if (len - in < 12) { free(out); return NULL; }
        uint32_t n = be32(png + in);
        if (n > len - in - 12) { free(out); return NULL; }
        if (!is_ours(png, in, n)) {
            memcpy(out + at, png + in, 12 + n);
            at += 12 + n;
        }
        in += 12 + n;
    }
    *out_len = at;
    return out;
}

static void make_dir(const char *path) { mkdir(path, 0700); }   /* made when it is not there: the spec wants it private */

bool thumb_make_dir(ThumbSize size, char *out, size_t outsize) {
    char dir[PATH_MAX];
    if (!thumb_cache_dir(dir, sizeof(dir))) return false;
    char parent[PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", dir);
    char *slash = strrchr(parent, '/');
    if (slash && slash != parent) { *slash = '\0'; make_dir(parent); }   /* ~/.cache */
    make_dir(dir);
    int n = snprintf(out, outsize, "%s/%s", dir, thumb_size_name(size));
    if (n < 0 || (size_t)n >= outsize) return false;
    make_dir(out);
    return true;
}

bool thumb_store(const char *file, ThumbSize size, const char *tmp_png, time_t mtime, off_t file_size) {
    char uri[3 * PATH_MAX + 16], final[PATH_MAX], sub[PATH_MAX + 16];
    if (!thumb_uri(file, uri, sizeof(uri)) || !thumb_path(file, size, final, sizeof(final))) {
        errno = EINVAL;
        return false;
    }
    size_t len;
    unsigned char *png = read_file(tmp_png, PNG_MAX, &len);
    if (!png) return false;
    size_t out_len;
    unsigned char *with = thumb_png_with_text(png, len, uri, (long long)mtime, (long long)file_size, &out_len);
    free(png);
    if (!with) {
        errno = EINVAL;   /* not a PNG */
        return false;
    }
    if (!thumb_make_dir(size, sub, sizeof(sub))) {
        free(with);
        errno = EINVAL;
        return false;
    }
    bool ok = atomic_write(final, with, out_len);
    free(with);
    return ok;
}

/* ---- the failures ---- */

/* A PNG of one transparent pixel: what a failure is written on, since the text chunks are what counts. */
static const unsigned char PNG_ONE[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4,
    0x89, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0,
    0x1f, 0x00, 0x05, 0x00, 0x01, 0xff, 0x89, 0x99, 0x3d, 0x1d, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45,
    0x4e, 0x44, 0xae, 0x42, 0x60, 0x82
};

static bool fail_path(const char *file, const char *app, char *out, size_t size) {
    char uri[3 * PATH_MAX + 16], dir[PATH_MAX], md5[33];
    if (!app || !*app || strchr(app, '/') || !thumb_uri(file, uri, sizeof(uri)) || !thumb_cache_dir(dir, sizeof(dir))) return false;
    md5_hex(uri, strlen(uri), md5);
    int n = snprintf(out, size, "%s/fail/%s/%s.png", dir, app, md5);
    return n > 0 && (size_t)n < size;
}

bool thumb_failed(const char *file, const char *app, time_t mtime, off_t size) {
    char path[PATH_MAX];
    return fail_path(file, app, path, sizeof(path)) && thumb_valid(path, mtime, size);
}

bool thumb_fail_mark(const char *file, const char *app, time_t mtime, off_t size) {
    char path[PATH_MAX], uri[3 * PATH_MAX + 16], dir[PATH_MAX];
    if (!fail_path(file, app, path, sizeof(path)) || !thumb_uri(file, uri, sizeof(uri)) || !thumb_cache_dir(dir, sizeof(dir))) {
        errno = EINVAL;
        return false;
    }
    char sub[PATH_MAX + 16];
    make_dir(dir);
    snprintf(sub, sizeof(sub), "%s/fail", dir);
    make_dir(sub);
    snprintf(sub, sizeof(sub), "%s/fail/%s", dir, app);
    make_dir(sub);
    size_t len;
    unsigned char *png = thumb_png_with_text(PNG_ONE, sizeof(PNG_ONE), uri, (long long)mtime, (long long)size, &len);
    if (!png) return false;
    bool ok = atomic_write(path, png, len);
    free(png);
    return ok;
}

/* ---- kinds of file, and what makes thumbnails of them ---- */

bool thumb_mime(const char *name, char *out, size_t size) {
    PathList dirs;
    paths_data(&dirs);
    size_t nl = strlen(name);
    int best_weight = -1;
    size_t best_len = 0;
    bool found = false;
    for (int d = 0; d < dirs.count; d++) {
        char path[PATH_MAX + 32];
        snprintf(path, sizeof(path), "%s/mime/globs2", dirs.dir[d]);
        size_t len;
        char *text = (char *)read_file(path, LIST_FILE_MAX, &len);   /* the database is about 50 KB: read for each question, which the caller asks once */
        if (!text) continue;
        for (char *line = text; *line;) {
            char *next = strchr(line, '\n');
            if (next) *next = '\0';
            if (line[0] != '#') {   /* weight:type:glob[:flags] */
                char *c1 = strchr(line, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
                if (c2) {
                    *c1 = *c2 = '\0';
                    char *glob = c2 + 1, *c3 = strchr(glob, ':');
                    bool cs = false;
                    if (c3) { *c3 = '\0'; cs = strstr(c3 + 1, "cs") != NULL; }
                    int weight = atoi(line);
                    size_t gl = strlen(glob);
                    bool wild = strpbrk(glob, "*?[") != NULL;
                    bool match = false;
                    size_t mlen = gl;
                    if (glob[0] == '*' && !strpbrk(glob + 1, "*?[")) {   /* "*.png": the end of the name */
                        mlen = gl - 1;
                        match = nl >= mlen && (cs ? strcmp(name + nl - mlen, glob + 1) : strcasecmp(name + nl - mlen, glob + 1)) == 0;
                    } else if (!wild) {   /* "Makefile": the whole name */
                        match = (cs ? strcmp(name, glob) : strcasecmp(name, glob)) == 0;
                        mlen = gl + 1000;   /* a name beats an extension */
                    }
                    if (match && (weight > best_weight || (weight == best_weight && mlen > best_len)) && strlen(c1 + 1) < size) {
                        best_weight = weight;
                        best_len = mlen;
                        snprintf(out, size, "%s", c1 + 1);
                        found = true;
                    }
                }
            }
            if (!next) break;
            line = next + 1;
        }
        free(text);
        if (found) break;   /* the first folder that knows the name: the user's own database overrides the system's */
    }
    return found;
}

static bool program_exists(const char *name) {
    if (strchr(name, '/')) return access(name, X_OK) == 0;
    const char *path = getenv("PATH");
    if (!path) return false;
    char copy[4096];
    snprintf(copy, sizeof(copy), "%s", path);
    for (char *save = NULL, *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char full[PATH_MAX];
        if (dir[0] == '/' && snprintf(full, sizeof(full), "%s/%s", dir, name) < (int)sizeof(full) && access(full, X_OK) == 0) return true;
    }
    return false;
}

/* Does the list "a;b;c;" have the type? */
static bool list_has(const char *list, const char *item) {
    size_t n = strlen(item);
    for (const char *p = list; *p;) {
        const char *end = strchr(p, ';');
        size_t l = end ? (size_t)(end - p) : strlen(p);
        if (l == n && strncmp(p, item, n) == 0) return true;
        if (!end) break;
        p = end + 1;
    }
    return false;
}

bool thumb_thumbnailer(const char *mime, char *exec, size_t size) {
    PathList dirs;
    paths_data(&dirs);
    for (int d = 0; d < dirs.count; d++) {
        char folder[PATH_MAX + 16];
        snprintf(folder, sizeof(folder), "%s/thumbnailers", dirs.dir[d]);
        DIR *dp = opendir(folder);
        if (!dp) continue;
        struct dirent *de;
        while ((de = readdir(dp))) {
            size_t nl = strlen(de->d_name);
            if (nl < 12 || strcmp(de->d_name + nl - 12, ".thumbnailer") != 0) continue;
            char path[PATH_MAX + 300];
            snprintf(path, sizeof(path), "%s/%s", folder, de->d_name);
            size_t len;
            char *text = (char *)read_file(path, 16384, &len);
            if (!text) continue;
            char *exec_line = NULL, *types = NULL, *try_exec = NULL;
            for (char *line = text; *line;) {
                char *next = strchr(line, '\n');
                if (next) *next = '\0';
                if (strncmp(line, "Exec=", 5) == 0) exec_line = line + 5;
                else if (strncmp(line, "MimeType=", 9) == 0) types = line + 9;
                else if (strncmp(line, "TryExec=", 8) == 0) try_exec = line + 8;
                if (!next) break;
                line = next + 1;
            }
            bool ok = exec_line && types && list_has(types, mime) && (!try_exec || program_exists(try_exec)) && strlen(exec_line) < size;
            if (ok) snprintf(exec, size, "%s", exec_line);
            free(text);
            if (ok) {
                closedir(dp);
                return true;
            }
        }
        closedir(dp);
    }
    return false;
}

size_t thumb_argv(const char *exec, const char *in, const char *uri, const char *out, int pixels, char **argv, size_t max, char *store, size_t store_size) {
    size_t argc = 0, at = 0;
    const char *p = exec;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argc + 1 >= max) return 0;
        argv[argc] = store + at;
        bool quoted = *p == '"';
        if (quoted) p++;
        while (*p && (quoted ? *p != '"' : (*p != ' ' && *p != '\t'))) {
            const char *piece = NULL;
            char one[2] = { 0, 0 }, num[16];
            if (quoted && *p == '\\' && p[1]) {   /* a backslash in a quoted argument: the next character as it is */
                one[0] = *++p;
                piece = one;
                p++;
            } else if (*p == '%' && p[1]) {
                char code = p[1];
                p += 2;
                if (code == 'i') piece = in;
                else if (code == 'u') piece = uri;
                else if (code == 'o') piece = out;
                else if (code == 's') { snprintf(num, sizeof(num), "%d", pixels); piece = num; }
                else if (code == '%') piece = "%";
                else piece = "";   /* the other codes are for launching programs: nothing here */
            } else {
                one[0] = *p++;
                piece = one;
            }
            size_t l = strlen(piece);
            if (at + l + 1 >= store_size) return 0;
            memcpy(store + at, piece, l);
            at += l;
        }
        if (quoted && *p == '"') p++;
        if (at + 1 >= store_size) return 0;
        store[at++] = '\0';
        argc++;
    }
    argv[argc] = NULL;
    return argc;
}
