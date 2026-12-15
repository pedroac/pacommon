#ifndef PACOMMON_GUI_WIN_H
#define PACOMMON_GUI_WIN_H

#include "field.h"
#include <cairo/cairo.h>
#include <stdbool.h>
#include <stdint.h>

/* The name of the program, set by the program itself: the title and id of its windows, its memory file and its speech. */
extern const char *const app_name;

/* The window: for paccontrol one wlr-layer-shell surface in the TOP layer (above the other windows, but it does not take
 * the keyboard away from them: the focus is only given when it is clicked, so that a person can copy a
 * password from another window and paste it in). Drawn with Cairo into shared memory. */

/* A pen over the window, as the tablet protocol tells it. */
typedef struct {
    double x, y;           /* in the window, logical pixels */
    double pressure;       /* 0 to 1 */
    double tilt_x, tilt_y; /* degrees */
    bool near;             /* over the window (false: it has left) */
    bool down;             /* touching the tablet */
    bool eraser;           /* the other end of the pen */
} WinTablet;

typedef enum { ANCHOR_TOP_RIGHT, ANCHOR_TOP_LEFT, ANCHOR_BOTTOM_RIGHT, ANCHOR_BOTTOM_LEFT, ANCHOR_CENTER } Anchor;

/* Files dragged over the window: DROP_OVER at x, y (answer whether the place under it takes files), DROP_LEAVE when it goes away,
 * DROP_DROP when it is let go: `paths` is then the files, one absolute path on each line ("\n" after each), and `move` whether the person asked to move them (else copy). */
typedef enum { DROP_OVER, DROP_LEAVE, DROP_DROP } DropState;

typedef struct {
    /* keysym is an X11 keysym; text what it types (UTF-8, "" if nothing); held is FIELD_CTRL, FIELD_ALT, ... */
    void (*key)(void *data, uint32_t keysym, const char *text, unsigned held);
    /* The pointer moved (button 0), or a button went down (button 1: the left one; 2: another) or the left one came up (3). x and y in logical pixels. */
    void (*pointer)(void *data, double x, double y, int button);
    /* The wheel: pixels, positive down. */
    void (*scroll)(void *data, double dy);
    /* The size or the scale changed, or the window has just appeared: draw again. It can also be called before the compositor has given the
     * window its size: draw only when win_ready. */
    void (*redraw)(void *data);
    /* Asked once, before the window is made: how much the design size (win_create's width and height) is multiplied
     * by. The three lengths are of the screen the window will most likely be on: logical pixels per millimetre,
     * 0 where the screen does not say how large it is; the same with 96 dpi taken where it does not say; and the
     * shorter side of the screen in logical pixels (0 if unknown). */
    double (*scale)(void *data, double px_per_mm_known, double px_per_mm, double screen_short);
    /* A pen moved, touched or left (NULL: not wanted). */
    void (*tablet)(void *data, const WinTablet *pen);
    /* Files dragged over the window, from this one or another program (NULL: not wanted). Returns, for DROP_OVER, whether x, y takes them. */
    bool (*drop)(void *data, DropState state, double x, double y, const char *paths, bool move);
    /* The pointer left the window (NULL: not wanted). */
    void (*pointer_leave)(void *data);
} WinHandlers;

typedef struct Win Win;

/* The shape of the pointer over the window: the compositor draws it (cursor-shape-v1; unchanged without it). */
typedef enum { WIN_CURSOR_DEFAULT, WIN_CURSOR_POINTER, WIN_CURSOR_TEXT, WIN_CURSOR_GRAB, WIN_CURSOR_GRABBING, WIN_CURSOR_CROSSHAIR } WinCursor;
void win_set_cursor(Win *w, WinCursor cursor);

/* width and height are the design size, which handlers->scale multiplies. A height of 0 is as tall as the screen. */
/* True for a normal window (the compositor draws its frame; it needs no close button or round corners of its own). */
bool win_toplevel(const Win *w);

/* A layer surface above everything, on the output called `output` (as win_output_name says; NULL, or one that is not there: where the
 * compositor chooses). fill: it covers the whole output (width and height
 * are then ignored: the compositor gives them), else it is placed by anchor and margin as win_create's. keyboard: it takes the keyboard. */
typedef struct {
    const char *output;
    bool fill;
    bool keyboard;
} WinOverlay;
Win *win_create_overlay(int width, int height, Anchor anchor, int margin, const WinOverlay *overlay, const WinHandlers *handlers, void *data);
/* false: the pointer goes through the window to what is under it (and it takes no click). */
void win_set_input(Win *w, bool takes_input);
Win *win_create(int width, int height, Anchor anchor, int margin, bool toplevel, const WinHandlers *handlers, void *data);

/* ---- inside another program ---- */

/* A window that is not on the screen but in a place of a host's (a tab of pacweb): the same handlers, the same win_begin and win_end, no Wayland connection.
 * `fd` is the socket the host started the program with (`--embed=FD`, win_embed_arg; embed_proto.h says what is on it). The size is the host's:
 * win_ready is false until it has said it, and while the program is not shown. Handlers.scale is called once, as for any window, with no screen. */
Win *win_create_embedded(int fd, const WinHandlers *handlers, void *data);
/* Looks for `--embed=FD` in the arguments, takes it out of them (argc and argv change) and returns FD, or -1 if there is none or it is not a descriptor. */
int win_embed_arg(int *argc, char **argv);
bool win_embedded(const Win *w);
/* Said to whoever shows the window: its title, and the address of what it shows (for an address bar). Nothing without a host, but the title of a window. */
void win_set_title(Win *w, const char *title);
void win_set_address(Win *w, const char *address);
/* An address the person chose, for the host to show where it wants. False when there is no host: the program does what it does alone. */
bool win_open_address(Win *w, const char *address);
void win_destroy(Win *w);

/* The loop: win_prepare before waiting on win_fd (false: the connection is gone), win_read after
 * (readable: the descriptor said so). */
int win_fd(const Win *w);
bool win_prepare(Win *w);
bool win_read(Win *w, bool readable);
/* How long to wait for the next key repeat, in ms, or -1. win_repeat sends the repeats that are due. */
int win_repeat_timeout(const Win *w);
void win_repeat(Win *w);

/* The text that is in the clipboard (what was copied in another window), as one line with the ends trimmed,
 * written to out. False if there is none, it is not text, it does not fit, or its owner does not answer
 * (which is waited for half a second at most). Wipe out when done: it may be a password. */
bool win_paste(Win *w, char *out, size_t size);
/* Puts text (shorter than WIN_COPY_MAX) in the clipboard, where it stays after the window ends only as long as this window is open (there is no
 * clipboard manager here). It must be done in answer to a key or a click: the compositor refuses it otherwise. False if it cannot be. */
#define WIN_COPY_MAX 1024
bool win_copy(Win *w, const char *text);

/* ---- files: the clipboard and drag and drop ---- */

/* Puts files on the clipboard for any program to paste (text/uri-list, the copy-or-cut list that file managers use, and plain text). `paths` are
 * absolute. Call it from the key or click that asked for it. False if there is no data device, nothing to offer, or too much. */
bool win_copy_files(Win *w, const char *const *paths, size_t n, bool cut);
/* Takes away what win_copy_files put there, if it is still there (after a cut was pasted). */
void win_clear_clipboard(Win *w);
/* What win_copy_files put there, while it is still the clipboard (else NULL): the absolute paths, "\n" after each, and whether they were cut. Cheap (no asking):
 * a window may use it for every frame, to show what is cut. Good until the next call that changes the clipboard. */
const char *win_clipboard_ours(const Win *w, bool *cut);
/* Is there something to paste: files that we copied, or that another program did? */
bool win_clipboard_has_files(const Win *w);
/* The files on the clipboard: absolute paths, "\n" after each, in a block the caller frees; *cut says the owner meant them to be moved. NULL
 * if there are none or the owner did not answer (a second at most). */
char *win_paste_files(Win *w, bool *cut);
/* Starts dragging files out of the window. Call it while the left button is held (as its press is what lets a drag begin), once for each press.
 * `icon`, if not NULL, is a Cairo image surface (ARGB32) shown under the pointer. The compositor takes over the pointer: no release comes to
 * the window. What is let go over this window arrives in handlers.drop as it would from another program. */
bool win_drag_files(Win *w, const char *const *paths, size_t n, cairo_surface_t *icon);
bool win_dragging(const Win *w);

/* The evdev code of the key sent last and the xkb modifiers then, and what a key types with them in the layout in use
 * now (for text that is typed again after the layout changed; false if it types nothing). */
void win_last_key(const Win *w, uint32_t *key, uint32_t *mods);
bool win_key_text(Win *w, uint32_t key, uint32_t mods, char *out, size_t size);
/* The name of the first tablet there is ("" if none), and the screens: how many and the name of each ("DP-1"). */
const char *win_tablet_name(const Win *w);
/* How many buttons the first tablet pad has (the keys on the side of the tablet), 0 if none. */
int win_pad_buttons(const Win *w);
int win_output_count(const Win *w);
const char *win_output_name(const Win *w, int index);
/* What the keymap the compositor sent names the layout in use ("Portuguese"), "" if it is not known yet. */
const char *win_layout_name(const Win *w);

/* The pointer is over the window now. */
bool win_pointer_in(const Win *w);
/* A normal window only: whether it fills the screen (as the compositor last said), and asking for it to (or to stop). */
bool win_fullscreen(const Win *w);
void win_set_fullscreen(Win *w, bool on);

/* The modifiers held now (FIELD_CTRL, FIELD_ALT, FIELD_LOGO and FIELD_SHIFT), for a click. */
unsigned win_held(const Win *w);

bool win_running(const Win *w);
void win_close(Win *w);
bool win_ready(const Win *w);      /* the compositor has given the window its size */
int win_width(const Win *w);       /* logical pixels */
int win_height(const Win *w);

/* A context for drawing the whole window, in logical pixels (the scale is applied), or NULL. */
cairo_t *win_begin(Win *w);
void win_end(Win *w, cairo_t *cr);

#endif
