#ifndef PACOMMON_THUMBNAIL_H
#define PACOMMON_THUMBNAIL_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <time.h>

/* The freedesktop thumbnails (the Thumbnail Managing Standard), so that the pictures of files are the ones every program of the desktop shares: a
 * thumbnail is a PNG in `~/.cache/thumbnails/SIZE/MD5.png`, where MD5 is that of the file's URI, and says in its text chunks which file it is of
 * (Thumb::URI), and when and how large that was (Thumb::MTime, Thumb::Size): it is only good while the file is still as it says. What makes one is a
 * *thumbnailer*, a program that a `*.thumbnailer` file in `/usr/share/thumbnailers` names for some kinds of file (ffmpegthumbnailer for videos): it is run
 * with the file and where to write (principle 3: delegate), and this adds the text chunks. No window, no Wayland, no cairo: the pictures are read by the
 * caller. */

typedef enum { THUMB_NORMAL, THUMB_LARGE, THUMB_XLARGE, THUMB_XXLARGE, THUMB_SIZES } ThumbSize;

/* How many pixels across the pictures of a size are at most (128, 256, 512, 1024), and the name of its folder. */
int thumb_pixels(ThumbSize size);
const char *thumb_size_name(ThumbSize size);

/* The URI of an absolute path as the desktop writes it (GLib's: letters, digits and "-._~!$&'()*+,;=:@/" as they are, the rest as %XX). It is what the
 * MD5 of the file name is made from, so it must be the same bytes. */
bool thumb_uri(const char *path, char *out, size_t size);
/* `$XDG_CACHE_HOME/thumbnails`, or `~/.cache/thumbnails`: only an absolute path. */
bool thumb_cache_dir(char *out, size_t size);
/* Where the thumbnail of a file is, of a size (whether it is there or not). */
bool thumb_path(const char *file, ThumbSize size, char *out, size_t outsize);

/* The value of a text chunk of a PNG that is in memory (`key` as "Thumb::MTime"); false if there is none or it does not fit. Reads nothing past len. */
bool thumb_png_text(const unsigned char *png, size_t len, const char *key, char *out, size_t size);
/* Is the PNG file a thumbnail of a file that was changed at mtime and was `size` bytes (the size is only checked if the thumbnail says it)? One that
 * does not say when is not good. */
bool thumb_valid(const char *png_path, time_t mtime, off_t size);
/* The best thumbnail there is for a file that is still as it was: the smallest size that has at least want_pixels, else the largest that has fewer.
 * False if there is none that is good. */
bool thumb_find(const char *file, time_t mtime, off_t size, int want_pixels, char *out, size_t outsize);

/* Makes the folder of a size in the cache if it is not there (mode 0700, as the standard asks), and gives its path. False if there is no cache folder. */
bool thumb_make_dir(ThumbSize size, char *out, size_t outsize);
/* Puts the PNG at tmp_png in the cache as the thumbnail of `file` of that size, with the text chunks that make it one (the folders made with mode 0700,
 * the file 0600, written whole or not at all). False with errno if it could not be. */
bool thumb_store(const char *file, ThumbSize size, const char *tmp_png, time_t mtime, off_t file_size);
/* The same for a PNG in memory: the bytes with the chunks put in after the header, in a block that the caller frees. */
unsigned char *thumb_png_with_text(const unsigned char *png, size_t len, const char *uri, long long mtime, long long file_size, size_t *out_len);

/* A thumbnailer that failed for a file is remembered, as the standard asks, so that it is not run again for the same file: a small PNG with the same text
 * chunks in `thumbnails/fail/APP/MD5.png` (APP names the program and its version, "pacfiles-1": a program only trusts its own failures, since another
 * one may have a thumbnailer that works). thumb_failed says whether one is there and the file is still as it was; thumb_fail_mark makes it (false with errno
 * if it could not). */
bool thumb_failed(const char *file, const char *app, time_t mtime, off_t size);
bool thumb_fail_mark(const char *file, const char *app, time_t mtime, off_t size);

/* What kind of file a name is, from its extension, by the MIME database (globs2): "video/mp4". Not by looking inside it. False if it is not known. */
bool thumb_mime(const char *name, char *out, size_t size);
/* The command line that makes thumbnails of a kind of file, from the `*.thumbnailer` files of the data folders (one whose program is not installed is
 * skipped): `exec` is its Exec line, with %i, %o, %s and %u not yet replaced. False if there is none. */
bool thumb_thumbnailer(const char *mime, char *exec, size_t size);
/* Makes the arguments of an Exec line, with no shell: %i is the file, %u its URI, %o where to write, %s the size in pixels. argv gets pointers into
 * `store`. Returns how many arguments (0 if it does not fit or is empty). */
size_t thumb_argv(const char *exec, const char *in, const char *uri, const char *out, int pixels, char **argv, size_t max, char *store, size_t store_size);

#endif
