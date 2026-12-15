#ifndef PACOMMON_EMBED_PROTO_H
#define PACOMMON_EMBED_PROTO_H

#include <stdint.h>

/* What a program and the window that shows it say to each other when the program runs inside another one (a pac tool that is a
 * tab of pacweb, say) instead of in a window of its own. The host makes a socketpair (AF_UNIX, SOCK_SEQPACKET), starts the program
 * with `--embed=FD`, and keeps the other end. Every message is one EmbedMsg: fixed size, native byte order (both ends are on one
 * machine), no text to parse. Anything out of range is ignored, never trusted (principle 41). The host's copy of this file is
 * pacweb's src/embed_proto.h: change both together.
 *
 * The program draws into shared memory (a memfd) and sends the file descriptor with EM_FRAME (SCM_RIGHTS); the host shows it
 * as it is, with no copy, and closes it when it is done with it. The host sends the size, the input and whether the program is shown. */

#define EMBED_TEXT_MAX 512
#define EMBED_SIZE_MAX 16384

typedef enum {
    /* host to program */
    EM_SIZE = 1,    /* a, b: the size in logical pixels; c: the scale (1 to 4). The first one makes the window ready. */
    EM_KEY,         /* a: X11 keysym; b: held (FIELD_CTRL ...); text: what it types, UTF-8, "" for none. Releases are not sent. */
    EM_POINTER,     /* x, y: logical pixels; a: 0 moved, 1 left down, 2 another down, 3 left up */
    EM_SCROLL,      /* y: pixels, positive down */
    EM_FOCUS,       /* a: the keyboard is the program's */
    EM_VISIBLE,     /* a: shown. A program that is not shown draws nothing (win_ready is false), and draws again when it is. */
    EM_LEAVE,       /* the pointer left */
    EM_CLIPBOARD,   /* text: what is in the clipboard now (sent before the keys that may paste it) */
    EM_FULLSCREEN,  /* a: the window is (or is not) full screen */
    EM_CLOSE,
    /* program to host */
    EM_FRAME = 64,  /* a, b: size in pixels; c: stride in bytes; d: scale; the fd: ARGB8888 */
    EM_CURSOR,      /* text: the CSS name of the pointer ("pointer", "text") */
    EM_TITLE,       /* text */
    EM_ADDRESS,     /* text: the address of what is shown, for the address bar */
    EM_OPEN,        /* text: an address the person chose: the host shows it (in this tab, or the one that suits it) */
    EM_COPY,        /* text: put in the clipboard */
    EM_WANT_FULLSCREEN, /* a: on or off */
} EmbedType;

typedef struct {
    uint32_t type;
    int32_t a, b, c, d;
    double x, y;
    char text[EMBED_TEXT_MAX];   /* NUL-ended: the receiver forces it */
} EmbedMsg;

#endif
