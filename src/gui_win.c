#define _GNU_SOURCE
#include "gui_win.h"
#include "embed_proto.h"
#include "tunables.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include "cursor-shape-v1-client-protocol.h"
#include "tablet-unstable-v2-client-protocol.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include "fileuri.h"
#include "length.h"
#include "utf8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-compose.h>

#define REPEAT_NONE (-1LL)

#define MAX_OUTPUTS 8

typedef struct {
    struct wl_output *output;
    int physical_mm, mode_px, mode_h, scale;
    char name[40];
} Output;

struct Win {
    Output outputs[MAX_OUTPUTS];
    int output_count;
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct zwlr_layer_shell_v1 *layer_shell;
    uint32_t layer_shell_version;
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer;
    struct xdg_wm_base *wm_base;   /* a normal window (toplevel) instead of the layer surface */
    struct xdg_surface *xsurface;
    struct xdg_toplevel *toplevel;
    struct wl_keyboard *keyboard;
    struct wl_pointer *pointer;
    struct zwp_tablet_manager_v2 *tablet_manager;
    struct zwp_tablet_seat_v2 *tablet_seat;
    char tablet_name[96];
    int pad_buttons;           /* of the first pad, 0 if none */
    struct wp_cursor_shape_manager_v1 *cursor_manager;
    struct wp_cursor_shape_device_v1 *cursor_device;
    uint32_t pointer_serial;           /* of the last enter: what a cursor shape is set with */
    bool pointer_in;
    WinCursor cursor;
    struct wl_data_device_manager *data_manager;
    struct wl_data_device *data_device;
    struct wl_data_offer *selection;   /* the clipboard */
    const char *selection_mime;        /* the kind of text it can give, NULL if none */
    uint32_t input_serial;             /* of the last key or button press: what a copy to the clipboard is made with */
    uint32_t button_serial;            /* of the last press of the left button: what a drag is started with */
    struct wl_data_source *copy_source;   /* what this window put in the clipboard as text, while it is still there */
    char copy_text[WIN_COPY_MAX];
    struct Payload *clip;              /* the files that we offered as the clipboard, while it is ours */
    struct Payload *drag;              /* the files that we are dragging */
    struct wl_data_offer *dnd;         /* what is being dragged over the window */
    uint32_t dnd_serial, dnd_action;
    double dnd_x, dnd_y;
    bool dnd_accepted;

    struct xkb_context *xkb;
    struct xkb_keymap *keymap;
    struct xkb_state *xkb_state;
    struct xkb_compose_state *compose;   /* dead keys and Compose: ´ then a gives á */

    WinHandlers handlers;
    void *data;
    Anchor anchor;
    int margin;
    int width, height;     /* logical */
    int scale;
    bool configured, running, fullscreen;
    double px, py;         /* the pointer */
    uint32_t last_key, last_mods;   /* the key that was sent last, and the modifiers then */

    /* Inside another program (win_create_embedded): the socket to it, and what it last said. No Wayland connection then. */
    bool embedded, visible, embed_fullscreen;
    int embed_fd;
    unsigned embed_held;
    char embed_clip[EMBED_TEXT_MAX];

    int repeat_rate, repeat_delay;
    uint32_t repeat_key;
    long long repeat_due;  /* ms, REPEAT_NONE for none */
    long long repeat_every;
};

static bool embed_send(Win *w, const EmbedMsg *m, int fd);
static void embed_say(Win *w, EmbedType type, const char *text);

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

/* ---- surface ---- */

static void surface_enter(void *d, struct wl_surface *s, struct wl_output *o) { (void)d; (void)s; (void)o; }
static void surface_leave(void *d, struct wl_surface *s, struct wl_output *o) { (void)d; (void)s; (void)o; }
static void surface_buffer_transform(void *d, struct wl_surface *s, uint32_t t) { (void)d; (void)s; (void)t; }

static void surface_buffer_scale(void *data, struct wl_surface *s, int32_t factor) {
    Win *w = data;
    (void)s;
    if (factor < 1) factor = 1;
    if (factor > MAX_SCALE) factor = MAX_SCALE;
    if (factor == w->scale) return;
    w->scale = factor;
    if (w->configured) w->handlers.redraw(w->data);
}

static const struct wl_surface_listener surface_listener = {
    .enter = surface_enter,
    .leave = surface_leave,
    .preferred_buffer_scale = surface_buffer_scale,
    .preferred_buffer_transform = surface_buffer_transform,
};

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *l, uint32_t serial, uint32_t width,
                            uint32_t height) {
    Win *w = data;
    if (width && width <= WIN_SIZE_MAX) w->width = (int)width;
    if (height && height <= WIN_SIZE_MAX) w->height = (int)height;
    zwlr_layer_surface_v1_ack_configure(l, serial);
    w->configured = true;
    w->handlers.redraw(w->data);
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *l) {
    Win *w = data;
    (void)l;
    w->running = false;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_configure,
    .closed = layer_closed,
};

/* ---- a normal window ---- */

static void wm_ping(void *d, struct xdg_wm_base *b, uint32_t serial) { (void)d; xdg_wm_base_pong(b, serial); }
static const struct xdg_wm_base_listener wm_listener = { .ping = wm_ping };

static void xsurface_configure(void *data, struct xdg_surface *x, uint32_t serial) {
    Win *w = data;
    xdg_surface_ack_configure(x, serial);
    w->configured = true;
    w->handlers.redraw(w->data);
}
static const struct xdg_surface_listener xsurface_listener = { .configure = xsurface_configure };

static void toplevel_configure(void *data, struct xdg_toplevel *t, int32_t width, int32_t height, struct wl_array *states) {
    Win *w = data;
    (void)t;
    w->fullscreen = false;
    const uint32_t *st;
    wl_array_for_each(st, states) if (*st == XDG_TOPLEVEL_STATE_FULLSCREEN) w->fullscreen = true;
    if (width > 0 && width <= WIN_SIZE_MAX) w->width = width;     /* 0: the window's own size */
    if (height > 0 && height <= WIN_SIZE_MAX) w->height = height;
}
static void toplevel_close(void *data, struct xdg_toplevel *t) { Win *w = data; (void)t; w->running = false; }
static void toplevel_bounds(void *d, struct xdg_toplevel *t, int32_t w, int32_t h) { (void)d; (void)t; (void)w; (void)h; }
static void toplevel_caps(void *d, struct xdg_toplevel *t, struct wl_array *c) { (void)d; (void)t; (void)c; }
static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = toplevel_configure,
    .close = toplevel_close,
    .configure_bounds = toplevel_bounds,
    .wm_capabilities = toplevel_caps,
};

/* ---- keyboard ---- */

static void keyboard_keymap(void *data, struct wl_keyboard *k, uint32_t format, int fd, uint32_t size) {
    Win *w = data;
    (void)k;
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 || size == 0 || size > (1u << 22)) {
        close(fd);
        return;
    }
    char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return;
    struct xkb_keymap *keymap = xkb_keymap_new_from_buffer(w->xkb, map, size - 1, XKB_KEYMAP_FORMAT_TEXT_V1,
                                                          XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    if (!keymap) return;
    struct xkb_state *state = xkb_state_new(keymap);
    if (!state) {
        xkb_keymap_unref(keymap);
        return;
    }
    if (w->xkb_state) xkb_state_unref(w->xkb_state);
    if (w->keymap) xkb_keymap_unref(w->keymap);
    w->keymap = keymap;
    w->xkb_state = state;
    if (w->handlers.redraw) w->handlers.redraw(w->data);   /* the layout in use may have changed */
}

static void keyboard_enter(void *d, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s, struct wl_array *keys) {
    (void)k; (void)s; (void)keys;
    ((Win *)d)->input_serial = serial;
}

static void keyboard_leave(void *data, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s) {
    Win *w = data;
    (void)k; (void)serial; (void)s;
    w->repeat_due = REPEAT_NONE;
}

static unsigned held_mods(const Win *w) {
    unsigned held = 0;
    if (xkb_state_mod_name_is_active(w->xkb_state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0) held |= FIELD_CTRL;
    if (xkb_state_mod_name_is_active(w->xkb_state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0) held |= FIELD_ALT;
    if (xkb_state_mod_name_is_active(w->xkb_state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0) held |= FIELD_LOGO;
    return held;
}

/* The modifiers held now, with Shift too (FIELD_SHIFT): for a pointer click that means something else with Ctrl or Shift. */
unsigned win_held(const Win *w) {
    if (w->embedded) return w->embed_held;
    if (!w->xkb_state) return 0;
    unsigned held = held_mods(w);
    if (xkb_state_mod_name_is_active(w->xkb_state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0) held |= FIELD_SHIFT;
    return held;
}

static void send_key(Win *w, uint32_t key) {
    char text[16] = "";
    xkb_keycode_t code = key + 8;   /* evdev to XKB */
    w->last_key = key;
    w->last_mods = xkb_state_serialize_mods(w->xkb_state, XKB_STATE_MODS_EFFECTIVE);
    xkb_keysym_t sym = xkb_state_key_get_one_sym(w->xkb_state, code);
    int n = xkb_state_key_get_utf8(w->xkb_state, code, text, sizeof(text));
    if (n < 0 || (size_t)n >= sizeof(text)) text[0] = '\0';
    if (w->compose && xkb_compose_state_feed(w->compose, sym) == XKB_COMPOSE_FEED_ACCEPTED) {
        switch (xkb_compose_state_get_status(w->compose)) {
        case XKB_COMPOSE_COMPOSING:
            return;   /* waiting for the letter after the accent */
        case XKB_COMPOSE_COMPOSED:
            n = xkb_compose_state_get_utf8(w->compose, text, sizeof(text));
            if (n < 0 || (size_t)n >= sizeof(text)) text[0] = '\0';
            sym = xkb_compose_state_get_one_sym(w->compose);
            xkb_compose_state_reset(w->compose);
            break;
        case XKB_COMPOSE_CANCELLED:
            xkb_compose_state_reset(w->compose);
            return;
        default:
            break;
        }
    }
    unsigned held = held_mods(w);
    /* Ctrl+C, Ctrl+V and the others are the letter's place on the keyboard, not the letter of the layout in use: with a Russian or Greek
     * layout the key that is C on a Latin one must still copy. */
    if ((held & FIELD_CTRL) && sym >= 0x80 && w->keymap) {
        const xkb_keysym_t *base;
        if (xkb_keymap_key_get_syms_by_level(w->keymap, code, 0, 0, &base) > 0 && base[0] > 0x20 && base[0] < 0x7f) sym = base[0];
    }
    w->handlers.key(w->data, sym, text, held);
}

static void keyboard_key(void *data, struct wl_keyboard *k, uint32_t serial, uint32_t time, uint32_t key,
                         uint32_t state) {
    Win *w = data;
    (void)k; (void)time;
    w->input_serial = serial;
    if (!w->xkb_state) return;
    if (state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        if (key == w->repeat_key) w->repeat_due = REPEAT_NONE;
        return;
    }
    send_key(w, key);
    if (w->repeat_rate > 0 && xkb_keymap_key_repeats(w->keymap, key + 8)) {
        w->repeat_key = key;
        w->repeat_due = now_ms() + w->repeat_delay;
        w->repeat_every = 1000 / w->repeat_rate;
    } else {
        w->repeat_due = REPEAT_NONE;
    }
}

static void keyboard_modifiers(void *data, struct wl_keyboard *k, uint32_t serial, uint32_t depressed,
                               uint32_t latched, uint32_t locked, uint32_t group) {
    Win *w = data;
    (void)k; (void)serial;
    if (w->xkb_state) xkb_state_update_mask(w->xkb_state, depressed, latched, locked, 0, 0, group);
}

static void keyboard_repeat_info(void *data, struct wl_keyboard *k, int32_t rate, int32_t delay) {
    Win *w = data;
    (void)k;
    w->repeat_rate = rate;
    w->repeat_delay = delay;
}

static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = keyboard_keymap,
    .enter = keyboard_enter,
    .leave = keyboard_leave,
    .key = keyboard_key,
    .modifiers = keyboard_modifiers,
    .repeat_info = keyboard_repeat_info,
};

void win_last_key(const Win *w, uint32_t *key, uint32_t *mods) {
    *key = w->last_key;
    *mods = w->last_mods;
}

bool win_key_text(Win *w, uint32_t key, uint32_t mods, char *out, size_t size) {
    out[0] = '\0';
    if (!w->keymap) return false;
    struct xkb_state *state = xkb_state_new(w->keymap);
    if (!state) return false;
    xkb_state_update_mask(state, mods, 0, 0, 0, 0, 0);
    int n = xkb_state_key_get_utf8(state, key + 8, out, size);
    xkb_state_unref(state);
    if (n <= 0 || (size_t)n >= size) { out[0] = '\0'; return false; }
    return true;
}

const char *win_layout_name(const Win *w) {
    static char name[96];
    name[0] = '\0';
    if (!w->keymap || !w->xkb_state) return name;
    xkb_layout_index_t index = xkb_state_serialize_layout(w->xkb_state, XKB_STATE_LAYOUT_EFFECTIVE);
    const char *n = index < xkb_keymap_num_layouts(w->keymap) ? xkb_keymap_layout_get_name(w->keymap, index) : NULL;
    if (n) snprintf(name, sizeof(name), "%s", n);
    return name;
}

int win_repeat_timeout(const Win *w) {
    if (w->repeat_due == REPEAT_NONE) return -1;
    long long left = w->repeat_due - now_ms();
    return left > 0 ? (int)left : 0;
}

void win_repeat(Win *w) {
    if (w->repeat_due == REPEAT_NONE || now_ms() < w->repeat_due || !w->xkb_state) return;
    send_key(w, w->repeat_key);
    w->repeat_due += w->repeat_every;
}

/* ---- pointer ---- */

/* The compositor draws the cursor: only its name is said. Without the protocol the cursor stays as it is. */
static void apply_cursor(Win *w) {
    if (!w->cursor_device || !w->pointer_in) return;
    static const enum wp_cursor_shape_device_v1_shape shapes[] = {
        [WIN_CURSOR_DEFAULT] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT,
        [WIN_CURSOR_POINTER] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
        [WIN_CURSOR_TEXT] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT,
        [WIN_CURSOR_GRAB] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRAB,
        [WIN_CURSOR_GRABBING] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_GRABBING,
        [WIN_CURSOR_CROSSHAIR] = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR,
    };
    wp_cursor_shape_device_v1_set_shape(w->cursor_device, w->pointer_serial, shapes[w->cursor]);
}

void win_set_cursor(Win *w, WinCursor cursor) {
    if (cursor == w->cursor) return;
    w->cursor = cursor;
    if (w->embedded) {
        static const char *const names[] = { [WIN_CURSOR_DEFAULT] = "default", [WIN_CURSOR_POINTER] = "pointer", [WIN_CURSOR_TEXT] = "text",
                                             [WIN_CURSOR_GRAB] = "grab", [WIN_CURSOR_GRABBING] = "grabbing", [WIN_CURSOR_CROSSHAIR] = "crosshair" };
        embed_say(w, EM_CURSOR, (unsigned)cursor < sizeof names / sizeof names[0] ? names[cursor] : "default");
        return;
    }
    apply_cursor(w);
}

static void pointer_enter(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x,
                          wl_fixed_t y) {
    Win *w = data;
    (void)p; (void)s;
    w->input_serial = serial;
    w->px = wl_fixed_to_double(x);
    w->py = wl_fixed_to_double(y);
    w->pointer_serial = serial;
    w->pointer_in = true;
    apply_cursor(w);
    w->handlers.pointer(w->data, w->px, w->py, 0);
}

static void pointer_leave(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *s) {
    Win *w = data;
    (void)p; (void)serial; (void)s;
    w->pointer_in = false;
    if (w->handlers.pointer_leave) w->handlers.pointer_leave(w->data);
}

static void pointer_motion(void *data, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y) {
    Win *w = data;
    (void)p; (void)time;
    w->px = wl_fixed_to_double(x);
    w->py = wl_fixed_to_double(y);
    w->handlers.pointer(w->data, w->px, w->py, 0);
}

static void pointer_button(void *data, struct wl_pointer *p, uint32_t serial, uint32_t time, uint32_t button,
                           uint32_t state) {
    Win *w = data;
    (void)p; (void)time;
    w->input_serial = serial;
    if (state == WL_POINTER_BUTTON_STATE_PRESSED && button == BTN_LEFT) w->button_serial = serial;
    if (state != WL_POINTER_BUTTON_STATE_PRESSED) {
        if (button == BTN_LEFT) w->handlers.pointer(w->data, w->px, w->py, 3);
        return;
    }
    w->handlers.pointer(w->data, w->px, w->py, button == BTN_LEFT ? 1 : 2);
}

static void pointer_axis(void *data, struct wl_pointer *p, uint32_t time, uint32_t axis, wl_fixed_t value) {
    Win *w = data;
    (void)p; (void)time;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL) w->handlers.scroll(w->data, wl_fixed_to_double(value));
}

static void pointer_frame(void *d, struct wl_pointer *p) { (void)d; (void)p; }
static void pointer_axis_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void pointer_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; (void)a; }
static void pointer_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; (void)v; }
static void pointer_axis_value120(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; (void)v; }
static void pointer_axis_direction(void *d, struct wl_pointer *p, uint32_t a, uint32_t v) { (void)d; (void)p; (void)a; (void)v; }

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
    .frame = pointer_frame,
    .axis_source = pointer_axis_source,
    .axis_stop = pointer_axis_stop,
    .axis_discrete = pointer_axis_discrete,
    .axis_value120 = pointer_axis_value120,
    .axis_relative_direction = pointer_axis_direction,
};

/* ---- the clipboard, and drag and drop ---- */

/* The kinds of text, the best first. A new offer is described by its `offer` events, before it is the selection. */
static const char *const text_mimes[] = { "text/plain;charset=utf-8", "text/plain", "UTF8_STRING", NULL };
#define MIME_URIS "text/uri-list"
#define MIME_GNOME "x-special/gnome-copied-files"   /* "copy" or "cut", then the URIs: how files are copied and cut between file managers */

typedef struct {
    Win *win;
    int best;       /* index in text_mimes of the best kind seen, or -1 */
    bool uris, gnome;
} OfferInfo;

/* What is offered: the files, in each way a program may ask for them. */
typedef struct Payload {
    Win *win;
    struct wl_data_source *source;
    char *uris, *gnome, *text;
    size_t n_uris, n_gnome, n_text;
    bool cut;
    struct wl_surface *icon;       /* what is shown under the pointer while dragging */
    struct wl_buffer *icon_buffer;
} Payload;

static void offer_mime(void *data, struct wl_data_offer *offer, const char *mime) {
    (void)offer;
    OfferInfo *info = data;
    for (int i = 0; text_mimes[i]; i++)
        if (strcmp(mime, text_mimes[i]) == 0 && (info->best < 0 || i < info->best)) info->best = i;
    if (strcmp(mime, MIME_URIS) == 0) info->uris = true;
    if (strcmp(mime, MIME_GNOME) == 0) info->gnome = true;
}

static void offer_source_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }

static void offer_action(void *data, struct wl_data_offer *o, uint32_t action) {
    OfferInfo *info = data;
    if (info->win->dnd == o) info->win->dnd_action = action;
}

static const struct wl_data_offer_listener offer_listener = {
    .offer = offer_mime, .source_actions = offer_source_actions, .action = offer_action,
};

static void offer_free(struct wl_data_offer *offer) {
    if (!offer) return;
    free(wl_data_offer_get_user_data(offer));
    wl_data_offer_destroy(offer);
}

static bool offer_has_files(const struct wl_data_offer *offer) {
    const OfferInfo *info = offer ? wl_data_offer_get_user_data((struct wl_data_offer *)offer) : NULL;
    return info && (info->uris || info->gnome);
}

static void device_data_offer(void *data, struct wl_data_device *dev, struct wl_data_offer *offer) {
    (void)dev;
    OfferInfo *info = calloc(1, sizeof(*info));
    if (!info) return;
    info->win = data;
    info->best = -1;
    wl_data_offer_add_listener(offer, &offer_listener, info);
}

static bool has_files(const Win *w) { return w->clip != NULL || offer_has_files(w->selection); }

static void device_selection(void *data, struct wl_data_device *dev, struct wl_data_offer *offer) {
    Win *w = data;
    (void)dev;
    bool before = has_files(w);
    offer_free(w->selection);
    w->selection = offer;
    w->selection_mime = NULL;
    if (offer) {
        OfferInfo *info = wl_data_offer_get_user_data(offer);
        if (info && info->best >= 0) w->selection_mime = text_mimes[info->best];
    }
    if (before != has_files(w) && w->handlers.redraw) w->handlers.redraw(w->data);   /* a window that has a Paste button shows it */
}

/* What is dragged over the window is answered for: whether the place under the pointer takes files, and move or copy. */
static void dnd_reply(Win *w) {
    OfferInfo *info = w->dnd ? wl_data_offer_get_user_data(w->dnd) : NULL;
    bool files = info && (info->uris || info->gnome);
    bool ok = files && w->handlers.drop && w->handlers.drop(w->data, DROP_OVER, w->dnd_x, w->dnd_y, NULL, false);
    bool v3 = wl_data_offer_get_version(w->dnd) >= 3;
    if (ok) {
        wl_data_offer_accept(w->dnd, w->dnd_serial, info->uris ? MIME_URIS : MIME_GNOME);
        if (v3)   /* what is dragged from this window moves by default, and from another one copies (the keys held change it) */
            wl_data_offer_set_actions(w->dnd, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE,
                                      w->drag ? WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE : WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
    } else {
        wl_data_offer_accept(w->dnd, w->dnd_serial, NULL);
        if (v3) wl_data_offer_set_actions(w->dnd, WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE, WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE);
    }
    w->dnd_accepted = ok;
}

static void device_enter(void *data, struct wl_data_device *dev, uint32_t serial, struct wl_surface *s, wl_fixed_t x,
                         wl_fixed_t y, struct wl_data_offer *o) {
    Win *w = data;
    (void)dev; (void)s;
    offer_free(w->dnd);
    w->dnd = o;
    w->dnd_serial = serial;
    w->dnd_action = WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE;
    w->dnd_x = wl_fixed_to_double(x);
    w->dnd_y = wl_fixed_to_double(y);
    if (o) dnd_reply(w);
}

static void device_leave(void *data, struct wl_data_device *dev) {
    Win *w = data;
    (void)dev;
    if (!w->dnd) return;
    if (w->handlers.drop) w->handlers.drop(w->data, DROP_LEAVE, 0, 0, NULL, false);
    offer_free(w->dnd);
    w->dnd = NULL;
    w->dnd_accepted = false;
}

static void device_motion(void *data, struct wl_data_device *dev, uint32_t t, wl_fixed_t x, wl_fixed_t y) {
    Win *w = data;
    (void)dev; (void)t;
    if (!w->dnd) return;
    w->dnd_x = wl_fixed_to_double(x);
    w->dnd_y = wl_fixed_to_double(y);
    dnd_reply(w);
}

static char *read_offer(Win *w, struct wl_data_offer *offer, const char *mime, size_t *len_out);
static char *uri_list_paths(const char *text, size_t len, bool gnome, bool *cut);
static const char *files_mime(const OfferInfo *info) { return info->gnome ? MIME_GNOME : MIME_URIS; }

static void device_drop(void *data, struct wl_data_device *dev) {
    Win *w = data;
    (void)dev;
    if (!w->dnd) return;
    struct wl_data_offer *offer = w->dnd;
    w->dnd = NULL;
    bool moved = w->dnd_action == WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE;
    if (w->dnd_accepted && w->handlers.drop) {
        char *paths = NULL;
        if (w->drag) {   /* from this window: no need to ask ourselves through the compositor, which we could not answer while reading */
            paths = strdup(w->drag->text ? w->drag->text : "");
        } else {
            OfferInfo *info = wl_data_offer_get_user_data(offer);
            size_t len = 0;
            char *raw = read_offer(w, offer, files_mime(info), &len);
            if (raw) {
                bool cut = false;
                paths = uri_list_paths(raw, len, info->gnome, &cut);
                free(raw);
            }
        }
        if (paths && paths[0]) w->handlers.drop(w->data, DROP_DROP, w->dnd_x, w->dnd_y, paths, moved);
        free(paths);
        if (wl_data_offer_get_version(offer) >= 3 && w->dnd_action != WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE) wl_data_offer_finish(offer);
    }
    w->dnd_accepted = false;
    offer_free(offer);
}

static const struct wl_data_device_listener device_listener = {
    .data_offer = device_data_offer, .enter = device_enter, .leave = device_leave, .motion = device_motion,
    .drop = device_drop, .selection = device_selection,
};

/* What is put in the clipboard: whoever pastes asks for it by a file descriptor, and until another program copies something this
 * window answers. */
/* write() that a closed reader cannot answer with SIGPIPE (which ends the process): the signal is blocked for the call and, if it came, taken. */
static ssize_t write_nosigpipe(int fd, const void *data, size_t n) {
    sigset_t pipe_sig, old;
    sigemptyset(&pipe_sig);
    sigaddset(&pipe_sig, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_sig, &old);
    ssize_t w = write(fd, data, n);
    if (w < 0 && errno == EPIPE) sigtimedwait(&pipe_sig, NULL, &(struct timespec){ 0, 0 });
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return w;
}

static void source_target(void *d, struct wl_data_source *s, const char *mime) { (void)d; (void)s; (void)mime; }
static void source_send(void *data, struct wl_data_source *s, const char *mime, int32_t fd) {
    Win *w = data;
    (void)mime;
    if (s == w->copy_source) {
        const char *p = w->copy_text;
        size_t left = strlen(p);
        while (left > 0) {
            ssize_t n = write_nosigpipe(fd, p, left);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            p += n;
            left -= (size_t)n;
        }
    }
    close(fd);
}
static void source_cancelled(void *data, struct wl_data_source *s) {
    Win *w = data;
    if (s == w->copy_source) {
        w->copy_source = NULL;
        explicit_bzero(w->copy_text, sizeof(w->copy_text));
    }
    wl_data_source_destroy(s);
}
static void source_dnd(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void source_action(void *d, struct wl_data_source *s, uint32_t a) { (void)d; (void)s; (void)a; }

static const struct wl_data_source_listener source_listener = {
    .target = source_target, .send = source_send, .cancelled = source_cancelled, .dnd_drop_performed = source_dnd,
    .dnd_finished = source_dnd, .action = source_action,
};

bool win_copy(Win *w, const char *text) {
    if (w->embedded) {
        if (!text || strlen(text) >= WIN_COPY_MAX || strlen(text) >= EMBED_TEXT_MAX) return false;
        embed_say(w, EM_COPY, text);
        return true;
    }
    if (!w->data_manager || !w->data_device || !text || strlen(text) >= WIN_COPY_MAX) return false;
    struct wl_data_source *src = wl_data_device_manager_create_data_source(w->data_manager);
    if (!src) return false;
    if (w->copy_source) wl_data_source_destroy(w->copy_source);   /* the new one replaces it */
    snprintf(w->copy_text, sizeof(w->copy_text), "%s", text);
    w->copy_source = src;
    wl_data_source_add_listener(src, &source_listener, w);
    for (int i = 0; text_mimes[i]; i++) wl_data_source_offer(src, text_mimes[i]);
    wl_data_device_set_selection(w->data_device, src, w->input_serial);
    wl_display_flush(w->display);
    return true;
}

/* Reads what an offer gives for a kind of data. The owner is another program (or this one, handled by the callers before), so this waits for
 * it, a second at most; the answer is at most WIN_FILES_MAX bytes. NUL-ended, in a block the caller frees, or NULL. */
static char *read_offer(Win *w, struct wl_data_offer *offer, const char *mime, size_t *len_out) {
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) < 0) return NULL;
    wl_data_offer_receive(offer, mime, fds[1]);
    close(fds[1]);
    wl_display_flush(w->display);
    size_t cap = 4096, len = 0;
    char *buf = malloc(cap);   /* the size of a list of files is only known when it has been read */
    bool ok = buf != NULL;
    long long deadline = now_ms() + 1000;   /* all of it, not each wait: a slow trickle must not hold the window */
    while (ok) {
        if (len + 1 >= cap) {
            if (cap >= WIN_FILES_MAX) { ok = false; break; }
            char *bigger = realloc(buf, cap * 2);
            if (!bigger) { ok = false; break; }
            buf = bigger;
            cap *= 2;
        }
        struct pollfd p = { .fd = fds[0], .events = POLLIN };
        long long left = deadline - now_ms();
        int r = left > 0 ? poll(&p, 1, (int)left) : 0;
        if (r <= 0) { ok = false; break; }   /* the owner did not answer, or too slowly */
        ssize_t n = read(fds[0], buf + len, cap - 1 - len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fds[0]);
    if (!ok) {
        free(buf);
        return NULL;
    }
    buf[len] = '\0';
    if (len_out) *len_out = len;
    return buf;
}

/* The paths of a list of URIs, one on each line ("\n" after each): those that are files on this computer. The list that file managers copy
 * with has "copy" or "cut" as its first line (gnome). NULL when out of memory; "" when none is a file. */
static char *uri_list_paths(const char *text, size_t len, bool gnome, bool *cut) {
    char *out = malloc(len + 2);   /* a path is never longer than its URI */
    if (!out) return NULL;
    size_t n = 0;
    bool first = true;
    for (size_t i = 0; i < len;) {
        const char *line = text + i;
        const char *nl = memchr(line, '\n', len - i);
        size_t l = nl ? (size_t)(nl - line) : len - i;
        i += l + (nl ? 1 : 0);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ')) l--;
        if (gnome && first) {
            first = false;
            if (l == 3 && memcmp(line, "cut", 3) == 0) {
                if (cut) *cut = true;
                continue;
            }
            if (l == 4 && memcmp(line, "copy", 4) == 0) continue;
        }
        if (l == 0 || line[0] == '#') continue;
        char path[PATH_MAX];
        if (!fileuri_decode(line, l, path, sizeof(path))) continue;
        size_t pl = strlen(path);
        if (n + pl + 2 > len + 2) continue;
        memcpy(out + n, path, pl);
        n += pl;
        out[n++] = '\n';
    }
    out[n] = '\0';
    return out;
}

bool win_paste(Win *w, char *out, size_t size) {
    if (w->embedded) {   /* what the host sent before the key: one line, the ends trimmed, as below */
        size_t n = strlen(w->embed_clip);
        if (n == 0 || n >= size) return false;
        memcpy(out, w->embed_clip, n + 1);
        for (size_t i = 0; i < n; i++)
            if (out[i] == '\n' || out[i] == '\r' || out[i] == '\t') out[i] = ' ';
        while (n > 0 && out[n - 1] == ' ') out[--n] = '\0';
        size_t lead = strspn(out, " ");
        memmove(out, out + lead, n - lead + 1);
        return out[0] != '\0';
    }
    if (w->copy_source) {   /* ours: this window could not answer its own request while it waits */
        size_t n = strlen(w->copy_text);
        if (n == 0 || n >= size) return false;
        memcpy(out, w->copy_text, n + 1);
        return true;
    }
    if (!w->selection || !w->selection_mime || size < 2) return false;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) < 0) return false;
    wl_data_offer_receive(w->selection, w->selection_mime, fds[1]);
    close(fds[1]);
    wl_display_flush(w->display);

    char raw[512];
    size_t len = 0;
    bool ok = true;
    long long deadline = now_ms() + 500;
    for (;;) {
        struct pollfd p = { .fd = fds[0], .events = POLLIN };
        long long left = deadline - now_ms();
        int r = left > 0 ? poll(&p, 1, (int)left) : 0;
        if (r <= 0) { ok = false; break; }   /* the owner did not answer */
        ssize_t n = read(fds[0], raw + len, sizeof(raw) - 1 - len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        len += (size_t)n;
        if (len == sizeof(raw) - 1) { ok = false; break; }   /* more than any password */
    }
    close(fds[0]);
    raw[len] = '\0';
    if (ok) {
        char *start = raw, *end = raw + len;
        char *nl = memchr(raw, '\n', len);
        if (nl) end = nl;
        while (start < end && (*start == ' ' || *start == '\t' || *start == '\r')) start++;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) end--;
        size_t n = (size_t)(end - start);
        ok = n > 0 && n < size && utf8_plain(start, n);
        if (ok) {
            memcpy(out, start, n);
            out[n] = '\0';
        }
    }
    explicit_bzero(raw, sizeof(raw));
    return ok;
}

static void payload_free(Payload *p) {
    if (!p) return;
    if (p->source) wl_data_source_destroy(p->source);
    if (p->icon) wl_surface_destroy(p->icon);
    if (p->icon_buffer) wl_buffer_destroy(p->icon_buffer);
    free(p->uris);
    free(p->gnome);
    free(p->text);
    free(p);
}

static bool write_all(int fd, const char *data, size_t n) {
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);   /* a reader that stops reading does not stop us */
    size_t done = 0;
    while (done < n) {
        ssize_t w = write_nosigpipe(fd, data + done, n - done);
        if (w > 0) { done += (size_t)w; continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            struct pollfd p = { .fd = fd, .events = POLLOUT };
            if (poll(&p, 1, 1000) > 0) continue;
        }
        return false;
    }
    return true;
}

static void payload_send(void *data, struct wl_data_source *src, const char *mime, int32_t fd) {
    Payload *p = data;
    (void)src;
    const char *text = NULL;
    size_t n = 0;
    if (strcmp(mime, MIME_URIS) == 0) { text = p->uris; n = p->n_uris; }
    else if (strcmp(mime, MIME_GNOME) == 0) { text = p->gnome; n = p->n_gnome; }
    else for (int i = 0; text_mimes[i]; i++)
        if (strcmp(mime, text_mimes[i]) == 0) { text = p->text; n = p->n_text; }
    if (text) write_all(fd, text, n);
    close(fd);
}

/* Taken over by another selection, or the drag ended (dropped and done, or let go where nothing takes it): what was offered goes. */
static void payload_ended(void *data, struct wl_data_source *src) {
    Payload *p = data;
    (void)src;
    if (p->win->clip == p) p->win->clip = NULL;
    if (p->win->drag == p) p->win->drag = NULL;
    payload_free(p);
}

static void payload_target(void *d, struct wl_data_source *s, const char *m) { (void)d; (void)s; (void)m; }
static void payload_performed(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void payload_action(void *d, struct wl_data_source *s, uint32_t a) { (void)d; (void)s; (void)a; }

static const struct wl_data_source_listener payload_listener = {
    .target = payload_target, .send = payload_send, .cancelled = payload_ended, .dnd_drop_performed = payload_performed,
    .dnd_finished = payload_ended, .action = payload_action,
};

static bool grow_append(char **buf, size_t *len, size_t *cap, const char *text, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t c = *cap ? *cap : 1024;
        while (c < *len + n + 1) c *= 2;
        char *b = realloc(*buf, c);
        if (!b) return false;
        *buf = b;
        *cap = c;
    }
    memcpy(*buf + *len, text, n);
    *len += n;
    (*buf)[*len] = '\0';
    return true;
}

/* The three texts of a list of paths. Paths that are not absolute, or that have a line break in them (which a list of lines cannot hold in
 * text), are left out. None left, or more than WIN_FILES_MAX bytes: NULL. */
static Payload *payload_build(Win *w, const char *const *paths, size_t n, bool cut) {
    Payload *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    p->win = w;
    p->cut = cut;
    size_t cg = 0, count = 0;
    bool ok = grow_append(&p->gnome, &p->n_gnome, &cg, cut ? "cut" : "copy", cut ? 3 : 4);
    size_t cap_u = 0, cap_t = 0;
    for (size_t i = 0; ok && i < n; i++) {
        const char *path = paths[i];
        char uri[3 * PATH_MAX + 16];
        if (path[0] != '/' || strpbrk(path, "\n\r") || !fileuri_encode(path, uri, sizeof(uri))) continue;
        size_t ul = strlen(uri), pl = strlen(path);
        ok = grow_append(&p->uris, &p->n_uris, &cap_u, uri, ul) && grow_append(&p->uris, &p->n_uris, &cap_u, "\r\n", 2) &&
             grow_append(&p->gnome, &p->n_gnome, &cg, "\n", 1) && grow_append(&p->gnome, &p->n_gnome, &cg, uri, ul) &&
             grow_append(&p->text, &p->n_text, &cap_t, path, pl) && grow_append(&p->text, &p->n_text, &cap_t, "\n", 1);
        count++;
        if (p->n_uris + p->n_gnome + p->n_text > WIN_FILES_MAX) ok = false;
    }
    if (!ok || count == 0) {
        payload_free(p);
        return NULL;
    }
    return p;
}

static struct wl_data_source *source_make(Win *w, Payload *p, bool drag) {
    struct wl_data_source *src = wl_data_device_manager_create_data_source(w->data_manager);
    if (!src) return NULL;
    wl_data_source_add_listener(src, &payload_listener, p);
    wl_data_source_offer(src, MIME_URIS);
    if (!drag) wl_data_source_offer(src, MIME_GNOME);
    wl_data_source_offer(src, text_mimes[0]);
    wl_data_source_offer(src, text_mimes[1]);
    return src;
}

bool win_copy_files(Win *w, const char *const *paths, size_t n, bool cut) {
    if (!w->data_device || !w->data_manager || n == 0) return false;
    Payload *p = payload_build(w, paths, n, cut);
    if (!p) return false;
    p->source = source_make(w, p, false);
    if (!p->source) {
        payload_free(p);
        return false;
    }
    wl_data_device_set_selection(w->data_device, p->source, w->input_serial);   /* the one that was ours is told it is not, and goes */
    w->clip = p;
    wl_display_flush(w->display);
    return true;
}

void win_clear_clipboard(Win *w) {
    Payload *p = w->clip;
    if (!p) return;
    w->clip = NULL;
    wl_data_device_set_selection(w->data_device, NULL, w->input_serial);
    payload_free(p);
    wl_display_flush(w->display);
}

const char *win_clipboard_ours(const Win *w, bool *cut) {
    if (cut) *cut = false;
    if (!w->clip || !w->clip->text) return NULL;
    if (cut) *cut = w->clip->cut;
    return w->clip->text;
}
bool win_clipboard_has_files(const Win *w) { return has_files(w); }

char *win_paste_files(Win *w, bool *cut) {
    if (cut) *cut = false;
    if (w->clip) {   /* ours: no need to ask the compositor, which we could not answer while we wait */
        if (cut) *cut = w->clip->cut;
        return strdup(w->clip->text ? w->clip->text : "");
    }
    if (!w->selection || !offer_has_files(w->selection)) return NULL;
    OfferInfo *info = wl_data_offer_get_user_data(w->selection);
    size_t len = 0;
    char *raw = read_offer(w, w->selection, files_mime(info), &len);
    if (!raw) return NULL;
    char *paths = uri_list_paths(raw, len, info->gnome, cut);
    free(raw);
    return paths;
}

/* The picture under the pointer while dragging: its pixels in a buffer of their own. */
static bool icon_make(Win *w, Payload *p, cairo_surface_t *icon) {
    if (!icon || cairo_surface_get_type(icon) != CAIRO_SURFACE_TYPE_IMAGE || cairo_image_surface_get_format(icon) != CAIRO_FORMAT_ARGB32) return false;
    int iw = cairo_image_surface_get_width(icon), ih = cairo_image_surface_get_height(icon), stride = cairo_image_surface_get_stride(icon);
    if (iw < 1 || ih < 1 || iw > 1024 || ih > 1024) return false;
    size_t size = (size_t)stride * (size_t)ih;
    int fd = memfd_create(app_name, MFD_CLOEXEC);
    if (fd < 0) return false;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return false; }
    void *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) { close(fd); return false; }
    cairo_surface_flush(icon);
    memcpy(mem, cairo_image_surface_get_data(icon), size);
    munmap(mem, size);
    struct wl_shm_pool *pool = wl_shm_create_pool(w->shm, fd, (int32_t)size);
    close(fd);
    p->icon_buffer = wl_shm_pool_create_buffer(pool, 0, iw, ih, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    p->icon = wl_compositor_create_surface(w->compositor);
    wl_surface_attach(p->icon, p->icon_buffer, 0, 0);
    wl_surface_commit(p->icon);
    return true;
}

bool win_drag_files(Win *w, const char *const *paths, size_t n, cairo_surface_t *icon) {
    if (!w->data_device || !w->data_manager || w->drag || w->button_serial == 0 || n == 0) return false;
    Payload *p = payload_build(w, paths, n, false);
    if (!p) return false;
    p->source = source_make(w, p, true);
    if (!p->source) {
        payload_free(p);
        return false;
    }
    if (wl_data_source_get_version(p->source) >= 3)
        wl_data_source_set_actions(p->source, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY | WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE);
    icon_make(w, p, icon);   /* without one the compositor shows its own */
    wl_data_device_start_drag(w->data_device, p->source, w->surface, p->icon, w->button_serial);
    w->drag = p;
    w->button_serial = 0;    /* one drag for each press */
    wl_display_flush(w->display);
    return true;
}

bool win_dragging(const Win *w) { return w->drag != NULL; }

/* ---- the pen: the tablet protocol, for a window that shows what the pen does ---- */

typedef struct {
    Win *win;
    WinTablet pen;
} ToolState;

/* Events that are not used. */
static void tool_u2(void *d, struct zwp_tablet_tool_v2 *t, uint32_t a, uint32_t b) { (void)d; (void)t; (void)a; (void)b; }
static void tool_u1(void *d, struct zwp_tablet_tool_v2 *t, uint32_t a) { (void)d; (void)t; (void)a; }
static void tool_i1(void *d, struct zwp_tablet_tool_v2 *t, int32_t a) { (void)d; (void)t; (void)a; }
static void tool_f1(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t a) { (void)d; (void)t; (void)a; }
static void tool_fi(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t a, int32_t b) { (void)d; (void)t; (void)a; (void)b; }
static void tool_u3(void *d, struct zwp_tablet_tool_v2 *t, uint32_t a, uint32_t b, uint32_t c) { (void)d; (void)t; (void)a; (void)b; (void)c; }
static void tool_done(void *d, struct zwp_tablet_tool_v2 *t) { (void)d; (void)t; }
static void tab_uu(void *d, struct zwp_tablet_v2 *t, uint32_t a, uint32_t b) { (void)d; (void)t; (void)a; (void)b; }
static void tab_s(void *d, struct zwp_tablet_v2 *t, const char *a) { (void)d; (void)t; (void)a; }
static void tab_done(void *d, struct zwp_tablet_v2 *t) { (void)d; (void)t; }
static void tool_type(void *d, struct zwp_tablet_tool_v2 *t, uint32_t type) {
    (void)t;
    ((ToolState *)d)->pen.eraser = type == ZWP_TABLET_TOOL_V2_TYPE_ERASER;
}
static void tool_proximity_in(void *d, struct zwp_tablet_tool_v2 *t, uint32_t serial, struct zwp_tablet_v2 *tab, struct wl_surface *s) {
    (void)t; (void)serial; (void)tab;
    ToolState *st = d;
    st->pen.near = s == st->win->surface;
}
static void tool_proximity_out(void *d, struct zwp_tablet_tool_v2 *t) {
    (void)t;
    ToolState *st = d;
    st->pen.near = false;
    st->pen.down = false;
    st->pen.pressure = 0;
    if (st->win->handlers.tablet) st->win->handlers.tablet(st->win->data, &st->pen);
}
static void tool_down(void *d, struct zwp_tablet_tool_v2 *t, uint32_t serial) { (void)t; (void)serial; ((ToolState *)d)->pen.down = true; }
static void tool_up(void *d, struct zwp_tablet_tool_v2 *t) { (void)t; ((ToolState *)d)->pen.down = false; ((ToolState *)d)->pen.pressure = 0; }
static void tool_motion(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t x, wl_fixed_t y) {
    (void)t;
    ((ToolState *)d)->pen.x = wl_fixed_to_double(x);
    ((ToolState *)d)->pen.y = wl_fixed_to_double(y);
}
static void tool_pressure(void *d, struct zwp_tablet_tool_v2 *t, uint32_t p) { (void)t; ((ToolState *)d)->pen.pressure = p / 65535.0; }
static void tool_tilt(void *d, struct zwp_tablet_tool_v2 *t, wl_fixed_t x, wl_fixed_t y) {
    (void)t;
    ((ToolState *)d)->pen.tilt_x = wl_fixed_to_double(x);
    ((ToolState *)d)->pen.tilt_y = wl_fixed_to_double(y);
}
static void tool_frame(void *d, struct zwp_tablet_tool_v2 *t, uint32_t time) {
    (void)t; (void)time;
    ToolState *st = d;
    if (st->pen.near && st->win->handlers.tablet) st->win->handlers.tablet(st->win->data, &st->pen);
}
static void tool_removed(void *d, struct zwp_tablet_tool_v2 *t) {
    free(d);
    zwp_tablet_tool_v2_destroy(t);
}

static const struct zwp_tablet_tool_v2_listener tool_listener = {
    .type = tool_type,
    .hardware_serial = tool_u2,
    .hardware_id_wacom = tool_u2,
    .capability = tool_u1,
    .done = tool_done,
    .removed = tool_removed,
    .proximity_in = tool_proximity_in,
    .proximity_out = tool_proximity_out,
    .down = tool_down,
    .up = tool_up,
    .motion = tool_motion,
    .pressure = tool_pressure,
    .distance = tool_u1,
    .tilt = tool_tilt,
    .rotation = tool_f1,
    .slider = tool_i1,
    .wheel = tool_fi,
    .button = tool_u3,
    .frame = tool_frame,
};

static void tablet_name_event(void *d, struct zwp_tablet_v2 *t, const char *name) {
    (void)t;
    Win *w = d;
    if (!w->tablet_name[0]) snprintf(w->tablet_name, sizeof(w->tablet_name), "%s", name);
}
static void tablet_removed(void *d, struct zwp_tablet_v2 *t) { (void)d; zwp_tablet_v2_destroy(t); }
static const struct zwp_tablet_v2_listener tablet_listener = {
    .name = tablet_name_event,
    .id = tab_uu,
    .path = tab_s,
    .done = tab_done,
    .removed = tablet_removed,
};

static void seat_tablet_added(void *d, struct zwp_tablet_seat_v2 *s, struct zwp_tablet_v2 *t) {
    (void)s;
    zwp_tablet_v2_add_listener(t, &tablet_listener, d);
}
static void seat_tool_added(void *d, struct zwp_tablet_seat_v2 *s, struct zwp_tablet_tool_v2 *t) {
    (void)s;
    ToolState *st = calloc(1, sizeof(*st));
    if (!st) {
        zwp_tablet_tool_v2_destroy(t);
        return;
    }
    st->win = d;
    zwp_tablet_tool_v2_add_listener(t, &tool_listener, st);
}
/* The pad: only how many buttons it has is wanted (to offer them); its groups, rings and strips are not listened to. */
static void pad_group(void *d, struct zwp_tablet_pad_v2 *p, struct zwp_tablet_pad_group_v2 *g) { (void)d; (void)p; (void)g; }
static void pad_path(void *d, struct zwp_tablet_pad_v2 *p, const char *s) { (void)d; (void)p; (void)s; }
static void pad_buttons(void *d, struct zwp_tablet_pad_v2 *p, uint32_t n) {
    (void)p;
    Win *w = d;
    if (w->pad_buttons == 0) w->pad_buttons = (int)n;
}
static void pad_done(void *d, struct zwp_tablet_pad_v2 *p) { (void)d; (void)p; }
static void pad_button(void *d, struct zwp_tablet_pad_v2 *p, uint32_t t, uint32_t b, uint32_t s) { (void)d; (void)p; (void)t; (void)b; (void)s; }
static void pad_enter(void *d, struct zwp_tablet_pad_v2 *p, uint32_t serial, struct zwp_tablet_v2 *t, struct wl_surface *s) { (void)d; (void)p; (void)serial; (void)t; (void)s; }
static void pad_leave(void *d, struct zwp_tablet_pad_v2 *p, uint32_t serial, struct wl_surface *s) { (void)d; (void)p; (void)serial; (void)s; }
static void pad_removed(void *d, struct zwp_tablet_pad_v2 *p) { (void)d; zwp_tablet_pad_v2_destroy(p); }
static const struct zwp_tablet_pad_v2_listener pad_listener = {
    .group = pad_group, .path = pad_path, .buttons = pad_buttons, .done = pad_done, .button = pad_button,
    .enter = pad_enter, .leave = pad_leave, .removed = pad_removed,
};
static void seat_pad_added(void *d, struct zwp_tablet_seat_v2 *s, struct zwp_tablet_pad_v2 *p) {
    (void)s;
    zwp_tablet_pad_v2_add_listener(p, &pad_listener, d);
}
static const struct zwp_tablet_seat_v2_listener tablet_seat_listener = {
    .tablet_added = seat_tablet_added, .tool_added = seat_tool_added, .pad_added = seat_pad_added,
};

const char *win_tablet_name(const Win *w) { return w->tablet_name; }
int win_pad_buttons(const Win *w) { return w->pad_buttons; }
int win_output_count(const Win *w) { return w->output_count; }
const char *win_output_name(const Win *w, int i) { return i >= 0 && i < w->output_count ? w->outputs[i].name : ""; }

/* ---- seat and registry ---- */

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
    Win *w = data;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !w->keyboard) {
        w->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(w->keyboard, &keyboard_listener, w);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && w->keyboard) {
        wl_keyboard_release(w->keyboard);
        w->keyboard = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !w->pointer) {
        w->pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(w->pointer, &pointer_listener, w);
        if (w->cursor_manager) w->cursor_device = wp_cursor_shape_manager_v1_get_pointer(w->cursor_manager, w->pointer);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && w->pointer) {
        if (w->cursor_device) wp_cursor_shape_device_v1_destroy(w->cursor_device);
        w->cursor_device = NULL;
        wl_pointer_release(w->pointer);
        w->pointer = NULL;
    }
}

static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }

static const struct wl_seat_listener seat_listener = { .capabilities = seat_capabilities, .name = seat_name };

/* ---- outputs: only their size is wanted, to make the text a real size ---- */

static void output_geometry(void *data, struct wl_output *o, int32_t x, int32_t y, int32_t pw, int32_t ph,
                            int32_t subpixel, const char *make, const char *model, int32_t transform) {
    (void)o; (void)x; (void)y; (void)ph; (void)subpixel; (void)make; (void)model; (void)transform;
    ((Output *)data)->physical_mm = pw;
}
static void output_mode(void *data, struct wl_output *o, uint32_t flags, int32_t w, int32_t h, int32_t refresh) {
    (void)o; (void)refresh;
    if (flags & WL_OUTPUT_MODE_CURRENT) {
        ((Output *)data)->mode_px = w;
        ((Output *)data)->mode_h = h;
    }
}
static void output_done(void *d, struct wl_output *o) { (void)d; (void)o; }
static void output_name(void *data, struct wl_output *o, const char *name) {
    (void)o;
    snprintf(((Output *)data)->name, sizeof(((Output *)data)->name), "%s", name);
}
static void output_description(void *d, struct wl_output *o, const char *t) { (void)d; (void)o; (void)t; }
static void output_scale(void *data, struct wl_output *o, int32_t factor) {
    (void)o;
    ((Output *)data)->scale = factor < 1 ? 1 : factor;
}
static const struct wl_output_listener output_listener = {
    .geometry = output_geometry, .mode = output_mode, .done = output_done, .scale = output_scale,
    .name = output_name, .description = output_description,
};

/* The output the window will most likely be on: the only one, else the first that says how large it is. */
static const Output *likely_output(const Win *w) {
    if (w->output_count == 1) return &w->outputs[0];
    for (int i = 0; i < w->output_count; i++)
        if (w->outputs[i].physical_mm > 0 && w->outputs[i].mode_px > 0) return &w->outputs[i];
    return w->output_count ? &w->outputs[0] : NULL;
}

static void registry_global(void *data, struct wl_registry *r, uint32_t name, const char *interface,
                            uint32_t version) {
    Win *w = data;
#define BIND(iface, ver) wl_registry_bind(r, name, &iface##_interface, version < (ver) ? version : (ver))
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        w->compositor = BIND(wl_compositor, 6);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        w->shm = BIND(wl_shm, 1);
    } else if (strcmp(interface, wl_seat_interface.name) == 0 && !w->seat) {
        w->seat = BIND(wl_seat, 5);
        wl_seat_add_listener(w->seat, &seat_listener, w);
    } else if (strcmp(interface, wl_data_device_manager_interface.name) == 0) {
        w->data_manager = BIND(wl_data_device_manager, 3);
    } else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
        w->layer_shell = BIND(zwlr_layer_shell_v1, 4);
        w->layer_shell_version = version < 4 ? version : 4;
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
        w->wm_base = BIND(xdg_wm_base, 2);
        xdg_wm_base_add_listener(w->wm_base, &wm_listener, w);
    } else if (strcmp(interface, wl_output_interface.name) == 0 && w->output_count < MAX_OUTPUTS) {
        Output *o = &w->outputs[w->output_count++];
        o->scale = 1;
        o->output = BIND(wl_output, 4);
        wl_output_add_listener(o->output, &output_listener, o);
    } else if (strcmp(interface, zwp_tablet_manager_v2_interface.name) == 0) {
        w->tablet_manager = BIND(zwp_tablet_manager_v2, 1);
    } else if (strcmp(interface, wp_cursor_shape_manager_v1_interface.name) == 0) {
        w->cursor_manager = BIND(wp_cursor_shape_manager_v1, 1);
    }
#undef BIND
}

static void registry_remove(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }

static const struct wl_registry_listener registry_listener = { .global = registry_global, .global_remove = registry_remove };

/* ---- create and destroy ---- */

static uint32_t anchor_bits(Anchor a) {
    switch (a) {
    case ANCHOR_TOP_RIGHT: return ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    case ANCHOR_TOP_LEFT: return ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    case ANCHOR_BOTTOM_RIGHT: return ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    case ANCHOR_BOTTOM_LEFT: return ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    default: return 0;
    }
}

static Win *create(int width, int height, Anchor anchor, int margin, bool toplevel, const WinHandlers *handlers, void *data,
                   const WinOverlay *ov) {
    Win *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->handlers = *handlers;
    w->data = data;
    w->anchor = anchor;
    w->margin = margin;
    w->width = width;
    w->height = height;
    w->scale = 1;
    w->repeat_due = REPEAT_NONE;
    w->running = true;

    w->display = wl_display_connect(NULL);
    if (!w->display) {
        free(w);
        return NULL;
    }
    w->xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (w->xkb) {
        const char *locale = getenv("LC_ALL");
        if (!locale || !*locale) locale = getenv("LC_CTYPE");
        if (!locale || !*locale) locale = getenv("LANG");
        if (!locale || !*locale) locale = "C";
        struct xkb_compose_table *table =
            xkb_compose_table_new_from_locale(w->xkb, locale, XKB_COMPOSE_COMPILE_NO_FLAGS);
        if (table) {
            w->compose = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
            xkb_compose_table_unref(table);
        }
    }
    w->registry = wl_display_get_registry(w->display);
    wl_registry_add_listener(w->registry, &registry_listener, w);
    wl_display_roundtrip(w->display);
    wl_display_roundtrip(w->display);   /* the seat's capabilities */
    if (!w->compositor || !w->shm || !(toplevel ? w->wm_base != NULL : w->layer_shell != NULL) || !w->xkb) {
        win_destroy(w);
        return NULL;
    }
    struct wl_output *on = NULL;   /* the screen of an overlay: by name, since the order of the screens is each connection's own */
    if (ov && ov->output && ov->output[0])
        for (int i = 0; i < w->output_count; i++)
            if (strcmp(w->outputs[i].name, ov->output) == 0) on = w->outputs[i].output;

    double known = 0, guess = PAC_DPI_DEFAULT / 25.4, shortest = 0;
    const Output *out = likely_output(w);
    if (out) {
        known = pac_px_per_mm_known(out->physical_mm, out->mode_px, out->scale);
        guess = pac_px_per_mm(out->physical_mm, out->mode_px, out->scale);
        shortest = (out->mode_px < out->mode_h ? out->mode_px : out->mode_h) / (double)out->scale;
    }
    double zoom = w->handlers.scale ? w->handlers.scale(w->data, known, guess, shortest) : 1;
    w->width = width = (int)(width * zoom + 0.5);
    w->height = height = (int)(height * zoom + 0.5);   /* 0 stays 0: the compositor gives the screen's height */

    /* Asked only by a window that wants the pen: the tablets that are there are announced at once. */
    if (w->handlers.tablet && w->tablet_manager && w->seat) {
        w->tablet_seat = zwp_tablet_manager_v2_get_tablet_seat(w->tablet_manager, w->seat);
        zwp_tablet_seat_v2_add_listener(w->tablet_seat, &tablet_seat_listener, w);
        wl_display_roundtrip(w->display);
    }

    if (w->data_manager && w->seat) {   /* without it there is no paste, and everything else works */
        w->data_device = wl_data_device_manager_get_data_device(w->data_manager, w->seat);
        wl_data_device_add_listener(w->data_device, &device_listener, w);
    }

    w->surface = wl_compositor_create_surface(w->compositor);
    wl_surface_add_listener(w->surface, &surface_listener, w);
    if (toplevel) {
        if (height == 0) w->height = height = width * 3 / 4;
        w->xsurface = xdg_wm_base_get_xdg_surface(w->wm_base, w->surface);
        xdg_surface_add_listener(w->xsurface, &xsurface_listener, w);
        w->toplevel = xdg_surface_get_toplevel(w->xsurface);
        xdg_toplevel_add_listener(w->toplevel, &toplevel_listener, w);
        xdg_toplevel_set_title(w->toplevel, app_name);
        xdg_toplevel_set_app_id(w->toplevel, app_name);
        xdg_toplevel_set_min_size(w->toplevel, width, height);
    } else {
        w->layer = zwlr_layer_shell_v1_get_layer_surface(w->layer_shell, w->surface, on,
                                                         ov ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : ZWLR_LAYER_SHELL_V1_LAYER_TOP,
                                                         app_name);
        zwlr_layer_surface_v1_add_listener(w->layer, &layer_listener, w);
        zwlr_layer_surface_v1_set_size(w->layer, (uint32_t)width, (uint32_t)height);
        zwlr_layer_surface_v1_set_anchor(
            w->layer, anchor_bits(anchor) | (height ? 0 : ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM));
        zwlr_layer_surface_v1_set_margin(w->layer, margin, margin, margin, margin);
        if (ov && ov->fill) {   /* the whole output, over the panels too */
            zwlr_layer_surface_v1_set_anchor(w->layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                                           ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
            zwlr_layer_surface_v1_set_exclusive_zone(w->layer, -1);
        }
        zwlr_layer_surface_v1_set_keyboard_interactivity(
            w->layer, ov ? (ov->keyboard ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE
                                         : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE)
                         : w->layer_shell_version >= 4 ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND
                                                       : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE);
    }
    wl_surface_commit(w->surface);
    return w;
}

Win *win_create(int width, int height, Anchor anchor, int margin, bool toplevel, const WinHandlers *handlers, void *data) {
    return create(width, height, anchor, margin, toplevel, handlers, data, NULL);
}

Win *win_create_overlay(int width, int height, Anchor anchor, int margin, const WinOverlay *overlay, const WinHandlers *handlers,
                        void *data) {
    return create(width, height, anchor, margin, false, handlers, data, overlay);
}

void win_set_input(Win *w, bool takes_input) {
    if (!w->surface) return;
    struct wl_region *region = takes_input ? NULL : wl_compositor_create_region(w->compositor);
    wl_surface_set_input_region(w->surface, region);   /* NULL: all of it; an empty region: none, the pointer goes through */
    if (region) wl_region_destroy(region);
    wl_surface_commit(w->surface);
}

void win_destroy(Win *w) {
    if (!w) return;
    if (w->embedded) {
        explicit_bzero(w->embed_clip, sizeof(w->embed_clip));
        close(w->embed_fd);
        free(w);
        return;
    }
    if (w->toplevel) xdg_toplevel_destroy(w->toplevel);
    if (w->xsurface) xdg_surface_destroy(w->xsurface);
    if (w->layer) zwlr_layer_surface_v1_destroy(w->layer);
    if (w->surface) wl_surface_destroy(w->surface);
    if (w->keyboard) wl_keyboard_release(w->keyboard);
    if (w->tablet_seat) zwp_tablet_seat_v2_destroy(w->tablet_seat);
    if (w->tablet_manager) zwp_tablet_manager_v2_destroy(w->tablet_manager);
    for (int i = 0; i < w->output_count; i++)
        if (w->outputs[i].output) wl_output_destroy(w->outputs[i].output);
    if (w->cursor_device) wp_cursor_shape_device_v1_destroy(w->cursor_device);
    if (w->cursor_manager) wp_cursor_shape_manager_v1_destroy(w->cursor_manager);
    if (w->pointer) wl_pointer_release(w->pointer);
    offer_free(w->selection);
    offer_free(w->dnd);
    if (w->copy_source) wl_data_source_destroy(w->copy_source);
    explicit_bzero(w->copy_text, sizeof(w->copy_text));
    payload_free(w->clip);   /* a source that is gone cannot be asked for its data: the others' paste then finds nothing */
    payload_free(w->drag);
    if (w->data_device) wl_data_device_release(w->data_device);
    if (w->data_manager) wl_data_device_manager_destroy(w->data_manager);
    if (w->xkb_state) xkb_state_unref(w->xkb_state);
    if (w->keymap) xkb_keymap_unref(w->keymap);
    if (w->compose) xkb_compose_state_unref(w->compose);
    if (w->xkb) xkb_context_unref(w->xkb);
    if (w->layer_shell) zwlr_layer_shell_v1_destroy(w->layer_shell);
    if (w->wm_base) xdg_wm_base_destroy(w->wm_base);
    if (w->seat) wl_seat_destroy(w->seat);
    if (w->shm) wl_shm_destroy(w->shm);
    if (w->compositor) wl_compositor_destroy(w->compositor);
    if (w->registry) wl_registry_destroy(w->registry);
    if (w->display) {
        wl_display_flush(w->display);
        wl_display_disconnect(w->display);
    }
    free(w);
}

/* ---- the loop ---- */

int win_fd(const Win *w) { return w->embedded ? w->embed_fd : wl_display_get_fd(w->display); }

static bool embed_read(Win *w);

bool win_prepare(Win *w) {
    if (w->embedded) return true;
    while (wl_display_prepare_read(w->display) != 0)
        if (wl_display_dispatch_pending(w->display) < 0) return false;
    if (wl_display_flush(w->display) < 0 && errno != EAGAIN) {
        wl_display_cancel_read(w->display);
        return false;
    }
    return true;
}

bool win_read(Win *w, bool readable) {
    if (w->embedded) return readable ? embed_read(w) : true;
    if (readable) {
        if (wl_display_read_events(w->display) < 0) return false;
    } else {
        wl_display_cancel_read(w->display);
    }
    return wl_display_dispatch_pending(w->display) >= 0;
}

bool win_running(const Win *w) { return w->running; }
void win_close(Win *w) { w->running = false; }
bool win_ready(const Win *w) { return w->embedded ? w->configured && w->visible : w->configured; }
bool win_toplevel(const Win *w) { return w->embedded || w->toplevel != NULL; }
bool win_pointer_in(const Win *w) { return w->pointer_in; }
bool win_fullscreen(const Win *w) { return w->embedded ? w->embed_fullscreen : w->fullscreen; }
void win_set_fullscreen(Win *w, bool on) {
    if (w->embedded) {
        EmbedMsg m = { .type = EM_WANT_FULLSCREEN, .a = on };
        embed_send(w, &m, -1);
        return;
    }
    if (!w->toplevel) return;
    if (on) xdg_toplevel_set_fullscreen(w->toplevel, NULL);
    else xdg_toplevel_unset_fullscreen(w->toplevel);
}
int win_width(const Win *w) { return w->width; }
int win_height(const Win *w) { return w->height; }

/* ---- drawing ---- */

typedef struct {
    struct wl_buffer *buffer;
    void *data;
    size_t size;
} Shot;

static void buffer_release(void *data, struct wl_buffer *buffer) {
    Shot *s = data;
    wl_buffer_destroy(buffer);
    munmap(s->data, s->size);
    free(s);
}

static const struct wl_buffer_listener buffer_listener = { .release = buffer_release };

/* The buffer and its context go together: win_end finds the buffer from the context. */
static const cairo_user_data_key_t shot_key;

static cairo_t *embed_begin(Win *w);

cairo_t *win_begin(Win *w) {
    if (w->embedded) return embed_begin(w);
    int pw = w->width * w->scale, ph = w->height * w->scale;
    int stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, pw);
    size_t size = (size_t)stride * (size_t)ph;
    int fd = memfd_create(app_name, MFD_CLOEXEC);
    if (fd < 0) return NULL;
    if (ftruncate(fd, (off_t)size) < 0) {
        close(fd);
        return NULL;
    }
    void *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (mem == MAP_FAILED) {
        close(fd);
        return NULL;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(w->shm, fd, (int32_t)size);
    close(fd);
    Shot *shot = calloc(1, sizeof(*shot));
    if (!shot) {
        wl_shm_pool_destroy(pool);
        munmap(mem, size);
        return NULL;
    }
    shot->data = mem;
    shot->size = size;
    shot->buffer = wl_shm_pool_create_buffer(pool, 0, pw, ph, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    wl_buffer_add_listener(shot->buffer, &buffer_listener, shot);

    cairo_surface_t *surface = cairo_image_surface_create_for_data(mem, CAIRO_FORMAT_ARGB32, pw, ph, stride);
    cairo_t *cr = cairo_create(surface);
    cairo_surface_destroy(surface);
    cairo_set_user_data(cr, &shot_key, shot, NULL);
    cairo_scale(cr, w->scale, w->scale);
    return cr;
}

static void embed_end(Win *w, cairo_t *cr);

void win_end(Win *w, cairo_t *cr) {
    if (w->embedded) {
        embed_end(w, cr);
        return;
    }
    Shot *shot = cairo_get_user_data(cr, &shot_key);
    cairo_surface_flush(cairo_get_target(cr));
    cairo_destroy(cr);
    wl_surface_set_buffer_scale(w->surface, w->scale);
    wl_surface_attach(w->surface, shot->buffer, 0, 0);
    wl_surface_damage_buffer(w->surface, 0, 0, w->width * w->scale, w->height * w->scale);
    wl_surface_commit(w->surface);
}

/* ---- inside another program ---- */

/* The window of a program that a host shows in a place of its own (pacweb's tabs): no Wayland here. The host sends the size and the input over `fd`
 * (embed_proto.h); what is drawn goes back as a shared-memory frame. */

static bool embed_send(Win *w, const EmbedMsg *m, int fd) {
    struct iovec iov = { (void *)m, sizeof *m };
    union { struct cmsghdr align; char buf[CMSG_SPACE(sizeof(int))]; } control;
    struct msghdr msg = { 0 };
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    if (fd >= 0) {
        memset(&control, 0, sizeof control);
        msg.msg_control = control.buf;
        msg.msg_controllen = sizeof control.buf;
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &fd, sizeof(int));
    }
    ssize_t n;
    do n = sendmsg(w->embed_fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
    while (n < 0 && errno == EINTR);
    return n == (ssize_t)sizeof *m;   /* a host that does not keep up loses this one: a frame is soon followed by another */
}

static void embed_say(Win *w, EmbedType type, const char *text) {
    EmbedMsg m = { .type = type };
    snprintf(m.text, sizeof m.text, "%s", text ? text : "");
    embed_send(w, &m, -1);
}

static bool in_range(int v, int lo, int hi) { return v >= lo && v <= hi; }

static void embed_handle(Win *w, EmbedMsg *m) {
    m->text[sizeof m->text - 1] = '\0';
    switch (m->type) {
    case EM_SIZE:
        if (!in_range(m->a, 1, EMBED_SIZE_MAX) || !in_range(m->b, 1, EMBED_SIZE_MAX) || !in_range(m->c, 1, 4)) return;
        w->width = m->a;
        w->height = m->b;
        w->scale = m->c;
        w->configured = true;
        if (w->handlers.redraw) w->handlers.redraw(w->data);
        break;
    case EM_KEY:
        w->embed_held = (unsigned)m->b & (FIELD_CTRL | FIELD_ALT | FIELD_LOGO | FIELD_SHIFT);
        if (w->handlers.key) w->handlers.key(w->data, (uint32_t)m->a, utf8_plain(m->text, strlen(m->text)) ? m->text : "", w->embed_held);
        break;
    case EM_POINTER:
        if (!in_range(m->a, 0, 3)) return;
        w->px = m->x;
        w->py = m->y;
        w->pointer_in = true;
        if (w->handlers.pointer) w->handlers.pointer(w->data, m->x, m->y, m->a);
        break;
    case EM_LEAVE:
        w->pointer_in = false;
        if (w->handlers.pointer_leave) w->handlers.pointer_leave(w->data);
        break;
    case EM_SCROLL:
        if (w->handlers.scroll) w->handlers.scroll(w->data, m->y);
        break;
    case EM_VISIBLE:
        w->visible = m->a != 0;
        if (w->visible && w->handlers.redraw) w->handlers.redraw(w->data);
        break;
    case EM_CLIPBOARD:
        snprintf(w->embed_clip, sizeof w->embed_clip, "%s", m->text);
        break;
    case EM_FULLSCREEN:
        w->embed_fullscreen = m->a != 0;
        if (w->handlers.redraw) w->handlers.redraw(w->data);
        break;
    case EM_CLOSE:
        w->running = false;
        break;
    default:   /* EM_FOCUS and what is not known: nothing to do */
        break;
    }
}

static bool embed_read(Win *w) {
    for (;;) {
        EmbedMsg m;
        ssize_t n = recv(w->embed_fd, &m, sizeof m, MSG_DONTWAIT);
        if (n == (ssize_t)sizeof m) {
            embed_handle(w, &m);
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return true;
        w->running = false;   /* the host is gone (0), or sent what is not a message */
        return false;
    }
}

Win *win_create_embedded(int fd, const WinHandlers *handlers, void *data) {
    struct stat st;
    if (fd < 0 || !handlers || fstat(fd, &st) != 0 || !S_ISSOCK(st.st_mode)) return NULL;   /* a descriptor that is not the host's socket would spin the loop */
    Win *w = calloc(1, sizeof(*w));
    if (!w) return NULL;
    w->handlers = *handlers;
    w->data = data;
    w->embedded = true;
    w->embed_fd = fd;
    w->scale = 1;
    w->repeat_due = REPEAT_NONE;
    w->running = true;
    /* The host knows no screen to ask: the size of the text is the default one (the kit's own scale for a screen of unknown size). */
    if (w->handlers.scale) w->handlers.scale(w->data, 0, PAC_DPI_DEFAULT / 25.4, 0);
    embed_say(w, EM_TITLE, app_name);
    return w;
}

int win_embed_arg(int *argc, char **argv) {
    for (int i = 1; i < *argc; i++) {
        if (strncmp(argv[i], "--embed=", 8) != 0) continue;
        char *end;
        long fd = strtol(argv[i] + 8, &end, 10);
        for (int j = i; j < *argc; j++) argv[j] = argv[j + 1];   /* argv[*argc] is NULL: moved too */
        --*argc;
        return *end == '\0' && fd >= 3 && fd < 1024 ? (int)fd : -1;
    }
    return -1;
}

bool win_embedded(const Win *w) { return w->embedded; }

void win_set_title(Win *w, const char *title) {
    if (w->embedded) embed_say(w, EM_TITLE, title);
    else if (w->toplevel && title) xdg_toplevel_set_title(w->toplevel, title);
}

void win_set_address(Win *w, const char *address) {
    if (w->embedded) embed_say(w, EM_ADDRESS, address);
}

bool win_open_address(Win *w, const char *address) {
    if (!w->embedded || !address || strlen(address) >= EMBED_TEXT_MAX) return false;
    embed_say(w, EM_OPEN, address);
    return true;
}

typedef struct {
    int fd;
    void *data;
    size_t size;
    int pw, ph, stride;
} EmbedShot;

static const cairo_user_data_key_t embed_shot_key;

static cairo_t *embed_begin(Win *w) {
    EmbedShot *shot = calloc(1, sizeof(*shot));
    if (!shot) return NULL;
    shot->pw = w->width * w->scale;
    shot->ph = w->height * w->scale;
    shot->stride = cairo_format_stride_for_width(CAIRO_FORMAT_ARGB32, shot->pw);
    shot->size = (size_t)shot->stride * (size_t)shot->ph;
    shot->fd = memfd_create(app_name, MFD_CLOEXEC);
    if (shot->fd < 0) { free(shot); return NULL; }
    shot->data = ftruncate(shot->fd, (off_t)shot->size) == 0 ? mmap(NULL, shot->size, PROT_READ | PROT_WRITE, MAP_SHARED, shot->fd, 0) : MAP_FAILED;
    if (shot->data == MAP_FAILED) { close(shot->fd); free(shot); return NULL; }
    cairo_surface_t *surface = cairo_image_surface_create_for_data(shot->data, CAIRO_FORMAT_ARGB32, shot->pw, shot->ph, shot->stride);
    cairo_t *cr = cairo_create(surface);
    cairo_surface_destroy(surface);
    cairo_set_user_data(cr, &embed_shot_key, shot, NULL);
    cairo_scale(cr, w->scale, w->scale);
    return cr;
}

static void embed_end(Win *w, cairo_t *cr) {
    EmbedShot *shot = cairo_get_user_data(cr, &embed_shot_key);
    cairo_surface_flush(cairo_get_target(cr));
    cairo_destroy(cr);
    EmbedMsg m = { .type = EM_FRAME, .a = shot->pw, .b = shot->ph, .c = shot->stride, .d = w->scale };
    embed_send(w, &m, shot->fd);   /* the host has its own reference to the memory once it has the descriptor */
    munmap(shot->data, shot->size);
    close(shot->fd);
    free(shot);
}
