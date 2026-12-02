# pacommon is not installed: each pac tool compiles these files from ../pacommon. This Makefile
# builds them with the same hardening flags the tools use, and runs their tests.
CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra

# Warnings that guard against overflows and bad data: no variable-length arrays (a size that comes
# from input), format strings that are not literals, and shadowed names. Added to CFLAGS, so a user
# who sets their own CFLAGS still gets them.
GUARD_CFLAGS = -Wvla -Wformat=2 -Wshadow -Wstrict-prototypes -Wundef

# Hardening, as in the tools. Control-flow protection only exists on some compilers: ask the
# compiler rather than guess from the architecture.
CET_CFLAGS := $(shell echo 'int main(void){return 0;}' | $(CC) -x c - -fcf-protection=full \
                -o /dev/null 2>/dev/null && echo -fcf-protection=full)
ALL_CFLAGS := $(CFLAGS) $(GUARD_CFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -fstack-protector-strong \
              -fstack-clash-protection $(CET_CFLAGS) -fPIE -MMD -MP -Isrc
ALL_LDFLAGS := $(LDFLAGS) -Wl,--as-needed -pie -Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack

SRCS = $(addprefix src/,atomic_file.c cmdjob.c config_file.c daemon_value.c field.c fileuri.c fontfind.c language.c layout.c layout_detect.c layout_text.c length.c loop.c md5.c palette.c paths.c setting.c speech.c textedit.c textinput.c thumbnail.c utf8.c)
OBJS = $(SRCS:src/%.c=build/%.o)

# layout.c is also built with -DNO_I18N, as a tool built with I18N=0 gets it; only checked to compile.
OBJS += build/layout-plain.o

# The part of the input method support that talks to Wayland (textinput_wayland.c) needs the client header of the
# text-input-v3 protocol, which wayland-scanner makes from wayland-protocols' XML: built where those are installed,
# only to check that it compiles (a tool links it, with the code that the same XML makes).
WL_PROTOCOLS := $(shell pkg-config --variable=pkgdatadir wayland-protocols 2>/dev/null)
TEXT_INPUT_XML := $(WL_PROTOCOLS)/unstable/text-input/text-input-unstable-v3.xml
HAVE_TEXT_INPUT := $(shell command -v wayland-scanner >/dev/null 2>&1 && test -f '$(TEXT_INPUT_XML)' && pkg-config --exists wayland-client 2>/dev/null && echo 1)
ifeq ($(HAVE_TEXT_INPUT),1)
OBJS += build/textinput_wayland.o
endif

# Text layout (textlayout.c) needs FreeType, and HarfBuzz and FriBidi unless it is built with -DNO_I18N (the
# plain flavour, which a tool built with I18N=0 gets). It is built and tested where those are installed.
TEXT_PKGS = freetype2 harfbuzz fribidi
# Drawing it (textdraw.c) also needs Cairo.
DRAW_PKGS = $(TEXT_PKGS) cairo
HAVE_DRAW := $(shell pkg-config --exists $(DRAW_PKGS) 2>/dev/null && echo 1)
HAVE_TEXT := $(shell pkg-config --exists $(TEXT_PKGS) 2>/dev/null && echo 1)
ifeq ($(HAVE_TEXT),1)
TEXT_CFLAGS := $(shell pkg-config --cflags $(TEXT_PKGS))
TEXT_LIBS := $(shell pkg-config --libs $(TEXT_PKGS))
PLAIN_CFLAGS := $(shell pkg-config --cflags freetype2)
PLAIN_LIBS := $(shell pkg-config --libs freetype2)
OBJS += build/textlayout.o build/textlayout-plain.o
TEXT_TESTS = text-test
endif
ifeq ($(HAVE_DRAW),1)
DRAW_CFLAGS := $(shell pkg-config --cflags $(DRAW_PKGS))
DRAW_LIBS := $(shell pkg-config --libs $(DRAW_PKGS))
PLAIN_DRAW_CFLAGS := $(shell pkg-config --cflags freetype2 cairo)
PLAIN_DRAW_LIBS := $(shell pkg-config --libs freetype2 cairo)
OBJS += build/textdraw.o build/textdraw-plain.o
endif

all: $(OBJS)

build/%.o: src/%.c | build
	$(CC) $(ALL_CFLAGS) -c $< -o $@

build/text-input-unstable-v3-client-protocol.h: $(TEXT_INPUT_XML) | build
	wayland-scanner client-header $< $@

build/textinput_wayland.o: src/textinput_wayland.c build/text-input-unstable-v3-client-protocol.h | build
	$(CC) $(ALL_CFLAGS) -Ibuild $(shell pkg-config --cflags wayland-client) -c $< -o $@

build/layout-plain.o: src/layout.c | build
	$(CC) $(ALL_CFLAGS) -DNO_I18N -c $< -o $@

build/textlayout.o: src/textlayout.c | build
	$(CC) $(ALL_CFLAGS) $(TEXT_CFLAGS) -c $< -o $@

build/textlayout-plain.o: src/textlayout.c | build
	$(CC) $(ALL_CFLAGS) $(PLAIN_CFLAGS) -DNO_I18N -c $< -o $@

build/textdraw.o: src/textdraw.c | build
	$(CC) $(ALL_CFLAGS) $(DRAW_CFLAGS) -c $< -o $@

build/textdraw-plain.o: src/textdraw.c | build
	$(CC) $(ALL_CFLAGS) $(PLAIN_DRAW_CFLAGS) -DNO_I18N -c $< -o $@

build:
	mkdir -p build

build/test: tests/test.c $(filter-out build/textlayout.o build/textlayout-plain.o build/layout-plain.o build/textinput_wayland.o build/textdraw.o build/textdraw-plain.o,$(OBJS))
	$(CC) $(ALL_CFLAGS) $(ALL_LDFLAGS) $^ -o $@ $(LDLIBS) -lm

build/textdraw-test: tests/textdraw_test.c build/textdraw.o build/textlayout.o build/fontfind.o | build
	$(CC) $(ALL_CFLAGS) $(DRAW_CFLAGS) $(ALL_LDFLAGS) $^ -o $@ $(DRAW_LIBS) -lm

build/textdraw-test-plain: tests/textdraw_test.c build/textdraw-plain.o build/textlayout-plain.o build/fontfind.o | build
	$(CC) $(ALL_CFLAGS) $(PLAIN_DRAW_CFLAGS) -DNO_I18N $(ALL_LDFLAGS) $^ -o $@ $(PLAIN_DRAW_LIBS) -lm

build/text-test: tests/text_test.c build/textlayout.o build/fontfind.o | build
	$(CC) $(ALL_CFLAGS) $(TEXT_CFLAGS) $(ALL_LDFLAGS) $^ -o $@ $(TEXT_LIBS) -lm

build/text-test-plain: tests/text_test.c build/textlayout-plain.o build/fontfind.o | build
	$(CC) $(ALL_CFLAGS) $(PLAIN_CFLAGS) -DNO_I18N $(ALL_LDFLAGS) $^ -o $@ $(PLAIN_LIBS) -lm

# pacimage (PNG, JPEG, WebP, JPEG XL and AVIF to plain pixels) needs their libraries: built and tested where those are installed.
IMAGE_PKGS = libpng libjpeg libwebp libjxl libavif
HAVE_IMAGE := $(shell pkg-config --exists $(IMAGE_PKGS) 2>/dev/null && echo 1)
IMAGE_CFLAGS := $(shell pkg-config --cflags $(IMAGE_PKGS) 2>/dev/null)
IMAGE_LIBS := $(shell pkg-config --libs $(IMAGE_PKGS) 2>/dev/null)

build/pacimage-test: tests/pacimage_test.c src/pacimage.c src/img_common.h | build
	$(CC) $(ALL_CFLAGS) $(IMAGE_CFLAGS) $(ALL_LDFLAGS) $^ -o $@ $(IMAGE_LIBS)

# The pictures drawn with Cairo (gui_img.c, icon_theme.c): built and tested where their libraries are installed.
PICTURE_PKGS = cairo libjpeg libwebp
HAVE_PICTURE := $(shell pkg-config --exists $(PICTURE_PKGS) 2>/dev/null && echo 1)
PICTURE_CFLAGS := $(shell pkg-config --cflags $(PICTURE_PKGS) 2>/dev/null)
PICTURE_LIBS := $(shell pkg-config --libs $(PICTURE_PKGS) 2>/dev/null)
PICTURE_SRCS = tests/picture_test.c src/gui_img.c src/icon_theme.c src/paths.c

build/picture-test: $(PICTURE_SRCS) src/img_common.h | build
	$(CC) $(filter-out -MMD -MP,$(ALL_CFLAGS)) $(PICTURE_CFLAGS) $(ALL_LDFLAGS) $(PICTURE_SRCS) -o $@ $(PICTURE_LIBS)

test: build/test $(if $(HAVE_PICTURE),build/picture-test) $(if $(HAVE_IMAGE),build/pacimage-test) $(if $(HAVE_TEXT),build/text-test build/text-test-plain) $(if $(HAVE_DRAW),build/textdraw-test build/textdraw-test-plain)
	./build/test
ifeq ($(HAVE_PICTURE),1)
	./build/picture-test
else
	@echo "gui_img and icon_theme not tested: Cairo, libjpeg or libwebp not found by pkg-config"
endif
ifeq ($(HAVE_IMAGE),1)
	./build/pacimage-test
else
	@echo "pacimage not tested: libpng, libjpeg, libwebp, libjxl or libavif not found by pkg-config"
endif
ifeq ($(HAVE_TEXT),1)
	./build/text-test
	./build/text-test-plain
else
	@echo "text layout not tested: HarfBuzz, FriBidi or FreeType not found by pkg-config"
endif
ifeq ($(HAVE_DRAW),1)
	./build/textdraw-test
	./build/textdraw-test-plain
else
	@echo "text drawing not tested: Cairo (and what text layout needs) not found by pkg-config"
endif

# The tests again under AddressSanitizer and UBSan.
sanitize:
	mkdir -p build
	$(CC) -g -fsanitize=address,undefined -Isrc $(SRCS) tests/test.c -o build/test-sanitize -lm
	./build/test-sanitize
ifeq ($(HAVE_PICTURE),1)
	$(CC) -g -fsanitize=address,undefined -Isrc $(PICTURE_CFLAGS) $(PICTURE_SRCS) -o build/picture-test-sanitize $(PICTURE_LIBS) -lm
	./build/picture-test-sanitize
endif
ifeq ($(HAVE_IMAGE),1)
	$(CC) -g -fsanitize=address,undefined -Isrc $(IMAGE_CFLAGS) src/pacimage.c tests/pacimage_test.c -o build/pacimage-test-sanitize $(IMAGE_LIBS)
	./build/pacimage-test-sanitize
endif
ifeq ($(HAVE_TEXT),1)
	$(CC) -g -fsanitize=address,undefined -Isrc $(TEXT_CFLAGS) src/textlayout.c src/fontfind.c tests/text_test.c -o build/text-test-sanitize $(TEXT_LIBS) -lm
	./build/text-test-sanitize
	$(CC) -g -fsanitize=address,undefined -Isrc $(PLAIN_CFLAGS) -DNO_I18N src/textlayout.c src/fontfind.c tests/text_test.c -o build/text-test-plain-sanitize $(PLAIN_LIBS) -lm
	./build/text-test-plain-sanitize
endif
ifeq ($(HAVE_DRAW),1)
	$(CC) -g -fsanitize=address,undefined -Isrc $(DRAW_CFLAGS) src/textdraw.c src/textlayout.c src/fontfind.c tests/textdraw_test.c -o build/textdraw-test-sanitize $(DRAW_LIBS) -lm
	./build/textdraw-test-sanitize
	$(CC) -g -fsanitize=address,undefined -Isrc $(PLAIN_DRAW_CFLAGS) -DNO_I18N src/textdraw.c src/textlayout.c src/fontfind.c tests/textdraw_test.c -o build/textdraw-test-plain-sanitize $(PLAIN_DRAW_LIBS) -lm
	./build/textdraw-test-plain-sanitize
endif

# ---- libpacommon: the same code as a library, for a tool that asks for it (PACOMMON_LINK=static or shared in its
# Makefile, see docs/library.md). Only the files that do not depend on how a tool is configured: no translation hook
# (-DPACOMMON_I18N), no I18N or SPEECH choice, no tool-defined symbol (app_name), no tunable that changes the size of a
# type that is shared with the tool. They are built with the defaults of tunables.h, so a tool that changes one of them
# links the files instead (the default).
LIB_SRCS = atomic_file config_file daemon_value fileuri fontfind length loop palette paths setting utf8 cmdjob
LIB_A = build/libpacommon.a
LIB_SO = build/libpacommon.so.0
LIB_PREFIX ?= /usr/local
LIB_MAP = build/libpacommon.map

lib: $(LIB_A) $(LIB_SO)

build/pic/%.o: src/%.c | build/pic
	$(CC) $(filter-out -fPIE,$(ALL_CFLAGS)) -fPIC -c $< -o $@

build/pic:
	mkdir -p build/pic

$(LIB_A): $(LIB_SRCS:%=build/%.o)
	ar rcsD $@ $^

# Only the names the headers declare are exported (pac_*, font_*, atomic_*, daemon_*, loop_*, paths_*, job_*, utf8_*): nothing
# else of the code can be called.
$(LIB_SO): $(LIB_SRCS:%=build/pic/%.o)
	printf '{ global: pac_*; font_*; atomic_*; daemon_*; loop_*; paths_*; job_*; fileuri_*; utf8_*; PAC_*; local: *; };\n' > $(LIB_MAP)
	$(CC) -shared -Wl,-soname,libpacommon.so.0 -Wl,--version-script=$(LIB_MAP) $(subst -pie,,$(ALL_LDFLAGS)) $^ -o $@ -lm
	ln -sf libpacommon.so.0 build/libpacommon.so

# The library and its headers, for a tool built with PACOMMON_LINK=shared or static.
install-lib: lib
	install -Dm644 $(LIB_A) $(DESTDIR)$(LIB_PREFIX)/lib/libpacommon.a
	install -Dm755 $(LIB_SO) $(DESTDIR)$(LIB_PREFIX)/lib/libpacommon.so.0
	ln -sf libpacommon.so.0 $(DESTDIR)$(LIB_PREFIX)/lib/libpacommon.so
	for h in $(LIB_SRCS:%=src/%.h) src/tunables.h; do if [ -f $$h ]; then install -Dm644 $$h $(DESTDIR)$(LIB_PREFIX)/include/pacommon/$$(basename $$h); fi; done

clean:
	rm -rf build

-include $(OBJS:.o=.d)

.PHONY: all test sanitize clean lib install-lib
