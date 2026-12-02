#ifndef PACOMMON_TUNABLES_H
#define PACOMMON_TUNABLES_H

/* Everything in the shared code that a person may want to change: sizes, limits and defaults.
 * Each one can be set when building, without editing a file:
 *
 *     make CFLAGS="-O2 -DFIELD_MAX=1024 -DPAC_SETTING_POOL=8192"
 *
 * Build every file of a tool with the same values: some of them are the size of a structure that
 * is shared between files (FIELD_MAX is the size of a Field). A value that would make the code
 * unsafe or useless is refused by the checks at the end of this file, at build time.
 *
 * Features that are switched on or off when building (SPEECH, I18N, ...) belong to each tool's own
 * tunables.h, with its sizes. pacommon has one: -DPACOMMON_I18N='"i18n.h"' (config_file.c). */

/* ---- language, atomic_file ---- */

/* The longest language list pac_set_language takes, in bytes ("pt_BR:pt" is 8). */
#ifndef PAC_LANGUAGE_MAX
#define PAC_LANGUAGE_MAX 63
#endif
/* The longest path atomic_write takes, in bytes, including the end. */
#ifndef PAC_FILE_PATH_MAX
#define PAC_FILE_PATH_MAX 1024
#endif

/* ---- layout ---- */

/* The most keyboard layouts a LayoutPicker and layouts_load hold (xkeyboard-config has about 250). */
#ifndef MAX_LAYOUTS
#define MAX_LAYOUTS 256
#endif
/* The largest xkeyboard-config rules list that is read, in bytes. A real evdev.lst is about
 * 100 KiB; a bigger file is a mistake, and a pipe or a device is never read. */
#ifndef LAYOUT_LIST_MAX
#define LAYOUT_LIST_MAX (1 << 20)
#endif

/* ---- icon_theme ---- */

/* Pictures kept: what is on the screen at once is about 40; the rest is room for scrolling. A tool
 * that shows fewer sets less (pacout builds with -DICON_CACHE=64). */
#ifndef ICON_CACHE
#define ICON_CACHE 160
#endif
/* The most icons made from an SVG file in one frame, each by a run of rsvg-convert (about 15 ms):
 * the rest come in the next frames, so that a window opens at once. */
#ifndef ICON_SVG_PER_FRAME
#define ICON_SVG_PER_FRAME 6
#endif
/* The longest a rsvg-convert run may take, in milliseconds, and the most it may write, in bytes. */
#ifndef SVG_WAIT_MS
#define SVG_WAIT_MS 1500
#endif
#ifndef SVG_OUT_MAX
#define SVG_OUT_MAX (512 * 1024)
#endif

/* ---- config_file ---- */

/* Where the system-wide settings are. A distribution that keeps them elsewhere sets this. */
#ifndef SYSCONFDIR
#define SYSCONFDIR "/etc"
#endif
/* The largest settings file that is read, in bytes. A real one is a few hundred. */
#ifndef PAC_CONFIG_MAX_SIZE
#define PAC_CONFIG_MAX_SIZE 65536
#endif
/* The longest line of a settings file, in bytes. A longer one is skipped whole. */
#ifndef PAC_CONFIG_MAX_LINE
#define PAC_CONFIG_MAX_LINE 1023
#endif
/* The longest path of a settings file, in bytes, including the end. */
#ifndef PAC_CONFIG_PATH_MAX
#define PAC_CONFIG_PATH_MAX 1024
#endif

/* The range of the shared text_scale setting (0.5 to 2.5, as docs/configuration.md says). */
#ifndef PAC_TEXT_SCALE_MIN
#define PAC_TEXT_SCALE_MIN 0.5
#endif
#ifndef PAC_TEXT_SCALE_MAX
#define PAC_TEXT_SCALE_MAX 2.5
#endif

/* A length with a unit (length.c): the largest value one may have, and the dots per inch an
 * output may report before it is not believed (96 is then assumed). */
#ifndef PAC_LENGTH_MAX
#define PAC_LENGTH_MAX 100000.0
#endif
/* The text size limits a person sets (text_size_min, text_size_max) are held between these, in
 * millimetres: a maximum under the floor, or a minimum over the ceiling, is taken as a mistake and
 * not as a wish (docs/configuration.md). */
#ifndef PAC_TEXT_MM_FLOOR
#define PAC_TEXT_MM_FLOOR 2.0
#endif
#ifndef PAC_TEXT_MM_CEILING
#define PAC_TEXT_MM_CEILING 40.0
#endif
#ifndef PAC_DPI_MIN
#define PAC_DPI_MIN 50.0
#endif
#ifndef PAC_DPI_MAX
#define PAC_DPI_MAX 600.0
#endif
#ifndef PAC_DPI_DEFAULT
#define PAC_DPI_DEFAULT 96.0
#endif

/* textlayout.c: the most characters of one line it lays out, the most glyphs it gives back (a few
 * characters can become more than one glyph), and the fonts it keeps shaping data for. */
#ifndef PAC_TEXT_CHARS_MAX
#define PAC_TEXT_CHARS_MAX 256
#endif
#ifndef PAC_TEXT_GLYPHS_MAX
#define PAC_TEXT_GLYPHS_MAX 320
#endif
#ifndef PAC_TEXT_FONTS_MAX
#define PAC_TEXT_FONTS_MAX 16
#endif

/* ---- setting ---- */

/* Settings are kept in one block of this many bytes, with no allocation: each takes its key, its
 * value and two ends. The biggest tool so far (66 options, every one set) needs about 3,000. The
 * block is in static memory that is not touched, so it is not resident, until it is used. */
#ifndef PAC_SETTING_POOL
#define PAC_SETTING_POOL 4096
#endif
#ifndef PAC_SETTING_KEY_MAX      /* bytes in a key */
#define PAC_SETTING_KEY_MAX 63
#endif
#ifndef PAC_SETTING_VALUE_MAX    /* bytes in a value */
#define PAC_SETTING_VALUE_MAX 1023
#endif

/* ---- field ---- */

/* Bytes of what an input method is composing in a Field (the preedit: text that is shown but is not yet part of it),
 * ending included. What does not fit is cut at a character. */
#ifndef FIELD_PREEDIT_MAX
#define FIELD_PREEDIT_MAX 256
#endif
/* The most bytes taken from one string of an input method (a preedit or a commit); a Wayland message is at most
 * 4096 bytes. Longer is refused. */
#ifndef PAC_TEXTINPUT_TEXT_MAX
#define PAC_TEXTINPUT_TEXT_MAX 1024
#endif

/* The most window sizes the compositor may ask for, each way, in pixels: more is refused (sizes are multiplied by the scale, and a buffer that large is an error). */
#ifndef WIN_SIZE_MAX
#define WIN_SIZE_MAX 16384
#endif

/* The highest file descriptor loop_add takes (the handlers are a table indexed by it). */
/* How long job_read waits, after a command has closed its output, for it to end, before it returns to its caller (who keeps the deadline). */
#ifndef JOB_EXIT_WAIT_MS
#define JOB_EXIT_WAIT_MS 10
#endif

#ifndef LOOP_FDS_MAX
#define LOOP_FDS_MAX 256
#endif

/* The most bytes of a list of files that the clipboard or a drop carries, either way (a thousand paths of a hundred bytes are 100 KB). */
#ifndef WIN_FILES_MAX
#define WIN_FILES_MAX 262144
#endif

/* Bytes in a TextEdit, ending included: one line of text that is edited anywhere in it (a name, a path). */
#ifndef TEXTEDIT_MAX
#define TEXTEDIT_MAX 1024
#endif

/* Two clicks within this many ms (and a few pixels) of each other in a text are a double click: select a word; three, the whole line. */
#ifndef TEXTEDIT_CLICK_MS
#define TEXTEDIT_CLICK_MS 450
#endif

/* Bytes in a Field, ending included, and so at most FIELD_MAX - 1 characters of a password. */
#ifndef FIELD_MAX
#define FIELD_MAX 512
#endif

/* ---- fontfind ---- */

#ifndef FONT_MAX_DIRS            /* directories searched */
#define FONT_MAX_DIRS 16
#endif
#ifndef FONT_DIR_MAX             /* bytes in the path of one of them */
#define FONT_DIR_MAX 256
#endif
#ifndef FONT_PATH_MAX            /* bytes in the path of the font that is found */
#define FONT_PATH_MAX 256
#endif
#ifndef FONT_WALK_FDS            /* file descriptors the folder walk may hold open */
#define FONT_WALK_FDS 16
#endif

/* ---- speech ---- */

/* The longest part (lead, name or description) of speech_announce, in bytes, including the end. */
#ifndef PAC_SPEECH_PART_MAX
#define PAC_SPEECH_PART_MAX 256
#endif

/* ---- checks: a build with values that cannot work stops here ---- */

/* ---- the windows (gui_kit, gui_win, gui_img) ---- */

/* The size of the smallest text (the design size is SMALLEST_TEXT_PX), in millimetres on the screen: a real size,
 * the same to read on every screen. Everything else (the rest of the text, the spacing, the window) keeps its
 * proportion to it. text_scale multiplies it; text_size_min and text_size_max hold it between two sizes. */
#ifndef UI_TEXT_MM
#define UI_TEXT_MM 4.2
#endif
#define SMALLEST_TEXT_PX 13.0
/* Where the screen does not say how large it is: everything is this much larger than its design size. */
#ifndef UI_ZOOM
#define UI_ZOOM 1.2
#endif
/* A message that says something went well (the green dot) is taken away after this long. */
#ifndef OK_MESSAGE_MS
#define OK_MESSAGE_MS 5000
#endif
#ifndef MAX_SCALE
#define MAX_SCALE 8
#endif
#ifndef IMG_PIXELS_MAX
#define IMG_PIXELS_MAX (100u * 1000 * 1000)   /* a JPEG or WebP with more pixels is not decoded (it would take 400 MB) */
#endif
/* The width of what a window shows. */
/* The content of a window is a column in the middle, at most UI_MAX_W wide (design pixels): lines of text and rows that are a screen wide are hard to
 * follow, with a label far from its value. A window that can lay its cards out in two columns (UI_TWO_COLUMNS_MIN: how wide the window must be for that)
 * uses up to UI_MAX_W_WIDE. */
#ifndef UI_MAX_W
#define UI_MAX_W 860
#endif
#ifndef UI_MAX_W_WIDE
#define UI_MAX_W_WIDE 1480
#endif
#ifndef UI_TWO_COLUMNS_MIN
#define UI_TWO_COLUMNS_MIN 1240
#endif
/* The biggest picture file gui_img decodes, in bytes. */
#ifndef IMG_FILE_MAX
#define IMG_FILE_MAX (12 * 1024 * 1024)
#endif
/* The biggest picture file pacimage_load reads, in bytes (a photo to look at, not a thumbnail: more than IMG_FILE_MAX). */
#ifndef PACIMAGE_FILE_MAX
#define PACIMAGE_FILE_MAX (128 * 1024 * 1024)
#endif

_Static_assert(PAC_CONFIG_MAX_LINE >= 63 && PAC_CONFIG_MAX_LINE < PAC_CONFIG_MAX_SIZE,
               "PAC_CONFIG_MAX_LINE must hold a setting and be smaller than a file");
_Static_assert(PAC_CONFIG_PATH_MAX >= 64, "PAC_CONFIG_PATH_MAX is too small for a path");
_Static_assert(PAC_TEXT_SCALE_MIN > 0 && PAC_TEXT_SCALE_MAX > PAC_TEXT_SCALE_MIN,
               "the text scale range is wrong");
_Static_assert(PAC_LENGTH_MAX > 0 && PAC_DPI_MIN > 0 && PAC_DPI_MAX > PAC_DPI_MIN &&
               PAC_DPI_DEFAULT >= PAC_DPI_MIN && PAC_DPI_DEFAULT <= PAC_DPI_MAX,
               "the length limits are wrong");
_Static_assert(PAC_TEXT_MM_FLOOR > 0 && PAC_TEXT_MM_CEILING > PAC_TEXT_MM_FLOOR,
               "the text size sanity range is wrong");
_Static_assert(PAC_TEXT_CHARS_MAX >= 16 && PAC_TEXT_GLYPHS_MAX >= PAC_TEXT_CHARS_MAX && PAC_TEXT_FONTS_MAX >= 2,
               "the text layout limits are too small");
_Static_assert(PAC_SETTING_KEY_MAX >= 1 && PAC_SETTING_VALUE_MAX >= 0 &&
               PAC_SETTING_POOL >= PAC_SETTING_KEY_MAX + PAC_SETTING_VALUE_MAX + 2,
               "PAC_SETTING_POOL must hold at least one setting of the largest size");
_Static_assert(PAC_SPEECH_PART_MAX >= 32, "PAC_SPEECH_PART_MAX is too small");
_Static_assert(PAC_LANGUAGE_MAX >= 5 && PAC_FILE_PATH_MAX >= 32, "the language or file path limit is too small");
_Static_assert(MAX_LAYOUTS > 0 && LAYOUT_LIST_MAX > 0, "the layout limits must be positive");
_Static_assert(FIELD_MAX >= 16 && FIELD_MAX <= 65536, "FIELD_MAX is out of range");
_Static_assert(FIELD_PREEDIT_MAX >= 16 && FIELD_PREEDIT_MAX <= 4096 && PAC_TEXTINPUT_TEXT_MAX >= 16 && PAC_TEXTINPUT_TEXT_MAX <= 4096,
               "the input method limits are out of range");
_Static_assert(FONT_MAX_DIRS >= 1 && FONT_DIR_MAX >= 32 && FONT_PATH_MAX >= 32 && FONT_WALK_FDS >= 1,
               "the font search limits are too small");

_Static_assert(ICON_CACHE >= 8, "ICON_CACHE too small");

/* How long the pointer stays on something before its tooltip is shown (ms). */
#ifndef KIT_TIP_MS
#define KIT_TIP_MS 500
#endif

#endif
