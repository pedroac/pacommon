# pacommon

Code shared by the pac tools, and their common [principles](PRINCIPLES.md).

Not a library to install: each tool's `Makefile` compiles the files it needs from `./pacommon` (the submodule) or
`../pacommon` (change `PACOMMON` to put it elsewhere), so every tool stays one `make`. A static or shared
`libpacommon` exists for the files that do not depend on a tool's configuration (`PACOMMON_LINK`):
[why the default stays source](docs/library.md).

| File | What | Used by |
| --- | --- | --- |
| `src/config_file.[ch]` | The settings file: where `<tool>.conf` is looked for and how it is read | all |
| `src/fontfind.[ch]` | Finds a font file by name in the system's font directories | pacgreet, paclock, pacpeek |
| `src/setting.[ch]` | A store for the settings read from the file | pacpeek, pacreact |
| `pac.conf` | The settings every tool shares, as an example: read before `<tool>.conf` | all |
| `pac.mk` | Install rules for the tools' Makefiles: keep what is there, `REPLACE=1` to replace | all |
| `src/tunables.h` | Every size, limit and default, changeable with `-DNAME=value` | all |
| `src/compiler.h` | `PAC_LIKELY`, `PAC_UNLIKELY`, `PAC_COLD` for GCC and Clang, for code a profile shows is hot | any |
| `src/fileuri.[ch]` | `file://` URIs of paths and back (percent-escaped, strict), as the clipboard and drag and drop carry files | gui_win, pacfiles |
| `src/textedit.[ch]` | One line of text edited anywhere in it, as a text box: caret, selection, cursor keys (a word with Ctrl), delete, copy, cut and paste (`gui_kit` does the clipboard, the drawing and the mouse) | pacfiles |
| `src/md5.[ch]`, `src/thumbnail.[ch]` | The freedesktop thumbnails: where the cache keeps one (the MD5 of the URI), whether it is still good, the PNG text chunks that make one, the `*.thumbnailer` files, and the kind of a file by its name | pacfiles |
| `src/field.[ch]` | A line of text edited at its end, remembering which key typed each character, and the keys that edit it | pacgreet, paclock |
| `src/speech.[ch]` | Speaks what a tool shows, through speech-dispatcher (`SPEECH=speechd`), or nothing (`SPEECH=none`) | paclock |
| `src/palette.[ch]` | The colors every tool shares (normal and high contrast), with the checks of principle 33 | pacgreet, paclock |
| `src/layout.[ch]`, `src/layout_detect.[ch]` | Keyboard layouts: the list xkeyboard-config has, `us(intl)` specs, the picker that searches and steps through them; and the layout the system says it has (`layout_detect`, for a greeter) | pacgreet, paclock |
| `src/layout_text.[ch]` | The words of the layout picker, shown and said ("Type to search", "No keyboard matches", "Portuguese keyboard") | pacgreet, paclock |
<<<<<<< HEAD
| `src/gui_kit.[ch]`, `gui_win.[ch]`, `gui_icons.[ch]`, `gui_img.[ch]` | The GUI layer: colors, text, buttons and clickable places, speech (`kit`); the Wayland window, pointer, keyboard, cursor, and files on the clipboard and in drag and drop (`win`); drawn icons; PNG, JPEG and WebP pictures. A tool that opens no window links none of it. The tool defines `app_name` and generates the protocol headers `gui_win.c` includes | paconf, pacfiles, pacrec |
=======
| `src/gui_kit.[ch]`, `gui_win.[ch]`, `gui_icons.[ch]`, `gui_img.[ch]` | The GUI layer: colors, text, buttons and clickable places, speech (`kit`); the Wayland window, pointer, keyboard, cursor, and files on the clipboard and in drag and drop (`win`); drawn icons; PNG, JPEG and WebP pictures. A tool that opens no window links none of it. The tool defines `app_name` and generates the protocol headers `gui_win.c` includes | paconf, pacfiles |
| `src/pacimage.[ch]` | A picture file (PNG, JPEG, WebP, JPEG XL, AVIF) as plain premultiplied ARGB32 pixels: the same memory is a `WL_SHM_FORMAT_ARGB8888` buffer, a Cairo `ARGB32` surface and a Pixman `a8r8g8b8` image. No Cairo or Wayland in it | pacimg |
>>>>>>> 9a7aa03aeb12f436e0a148c7bb7a2065563ada18
| `src/textdraw.[ch]` | Draws and measures text with Cairo right in every script: finds the font of each letter (the main one, else the one of its script) and draws what `textlayout` shapes; fits a line with an ellipsis, cuts one to wrap it | pacgreet, paclock, pacmenu |
| `src/utf8.[ch]` | Decodes one strictly valid UTF-8 sequence | pacpeek, pacreact |
| `src/language.[ch]` | Sets the language of the texts whatever the environment says (`pac_set_language`) | pacgreet, paclock, pacpeek, pacreact |
| `src/fcfont.[ch]` | Picks the text and symbol fonts through fontconfig (Nerd Fonts first), and the file of a family | pacmenu, pacout, pacolor |
| `src/icon_theme.[ch]` | Freedesktop icons by name from the installed themes (PNG with Cairo, SVG by `rsvg-convert`) | pacmenu, pacout |
| `src/paths.[ch]` | XDG data, config and state folders, the user folders, `$HOME`, as absolute paths only | pacmenu, pacout |
| `src/loop.[ch]` | An epoll loop: sources register their fds and sleep until one fires | pacreact, pacreactd |
| `src/cmdjob.[ch]` | Runs a command without a shell, in the C locale, and collects its output without blocking | paconf, pacpaper |
| `protocol/*.xml` | The Wayland protocol files every tool generates its code from (layer-shell, foreign-toplevel, the pac ones) | all that open a window |
| `src/atomic_file.[ch]` | Writes a file so that a crash never leaves half of it (`atomic_write`) | pacgreet, pacmenu |

## Build and test

```
make              # compile with the hardening flags the tools use
make test         # unit tests, no display needed
make sanitize     # the same under AddressSanitizer and UBSan
tests/distros.sh  # the tests on several distributions (needs podman or docker)
```

Linux only, developed on Arch Linux: [what has been tested](docs/platform.md).

## More

- [Using it in a tool](docs/using.md)
- [Style: colors, fonts, sizes, and where the tools differ](docs/style.md)
- [Consistency audit: what is shared, what is left](docs/consistency.md)
- [As a library: static, shared or source](docs/library.md)
- [Configuration: the file, shared keys, build options](docs/configuration.md)
- [Accessibility checklist](docs/accessibility.md)
- [Developing: rules, AI-assisted changes](docs/development.md)
- [Decisions](docs/decisions.md)
- [AGENTS.md](AGENTS.md) for AI agents, and [CONTRIBUTING.md](CONTRIBUTING.md) for everyone
- [APIs: documentation and tested versions of every library](docs/apis.md)

## Forks and alternatives

MIT licensed: use, change and fork it. Forks and alternatives for other needs, or written from
scratch, are as welcome as contributions, and [CONTRIBUTING.md](CONTRIBUTING.md) says how. If you
would rather not rely on AI-written code, the code and its documentation are still a reference.

## AI Assistance Disclosure

AI is used on purpose, in three roles:
- **Claude** generates code (the shared code, and later the Makefile, tests and documentation);
- **Dropstone** reviews and improves it;
- **Gemini**  and **ChatGPT** investigate.

The code is meant to stay simple and readable. A human, the author, reviews all of it and tests
every feature in different environments, to ensure performance, security, and minimal overhead
 ([principles 45 to 48](PRINCIPLES.md)).

## License

MIT, see [LICENSE](LICENSE).
