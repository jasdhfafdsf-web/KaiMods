# KaiMods' PC tests and screen previews, in the kaimods-host image:
#   docker build -t kaimods-host tests
#   docker run --rm --security-opt seccomp=unconfined -v "$PWD:/w" -w /w/tests kaimods-host make
#                                                        (tests, then previews in preview_out/)
#   ... kaimods-host make test | preview | real DL=<folder> | live LIVE=<folder>
#
# AddressSanitizer can loop forever ("DEADLYSIGNAL") on kernels with
# high-entropy address randomization (Docker Desktop's). The tests run with
# randomization off when setarch may do that: Docker needs
# --security-opt seccomp=unconfined for it. Without it they run as they are.
CC      := gcc
SRC     := ../source
OUT     := build
CFLAGS  := -std=gnu11 -O1 -g -Wall -Wextra -Werror -Wno-format-truncation -I$(SRC) -I../third_party -I$(OUT) \
           -DKAIMODS_VERSION=\"1.0.3\" -DKAIMODS_WEBP
SAN     := -fsanitize=address,undefined -fno-omit-frame-pointer
# Without sanitizers (MSYS2 on Windows has none): make SAN= UBSAN= NORAND=
UBSAN   := -fsanitize=undefined
NORAND  := $(shell setarch $$(uname -m) -R true 2>/dev/null && echo setarch $$(uname -m) -R)

CORE    := util.c cores.c ini.c log.c mods.c convert.c unpack.c db.c json.c gallery.c image.c image_impl.c gamefiles.c dumpinfo.c dumpkit.c nexus.c compat.c checker.c files.c touch.c phone.c qr.c select.c xferlog.c
TLSLIBS := -lmbedtls -lmbedx509 -lmbedcrypto
UI      := app.c ui.c gfx.c font.c loader.c ftpd.c buildstamp.c

.PHONY: all test preview real live tlslive clean

all: test preview

$(OUT):
	mkdir -p $(OUT)

$(OUT)/test_core: test_core.c test_net.c test_gallery.c test_tls.c test_dumpkit.c test_nexus.c test_compat.c test_files.c test_phone.c test_xferlog.c check.h \
                  $(addprefix $(SRC)/,$(CORE) tls.c loader.c) | $(OUT)
	$(CC) $(CFLAGS) $(SAN) -DKAIMODS_NO_NET test_core.c test_net.c test_gallery.c test_tls.c test_dumpkit.c \
	    test_nexus.c test_compat.c test_files.c test_phone.c test_xferlog.c $(addprefix $(SRC)/,$(CORE) tls.c loader.c) -larchive $(TLSLIBS) -lwebp -lm -lpthread -o $@

test: $(OUT)/test_core
	$(NORAND) ./$(OUT)/test_core

$(OUT)/font_regular_ttf.c: ../data/font_regular.ttf tools.py | $(OUT)
	python3 tools.py embed $< $(OUT) font_regular_ttf

$(OUT)/font_bold_ttf.c: ../data/font_bold.ttf tools.py | $(OUT)
	python3 tools.py embed $< $(OUT) font_bold_ttf

$(OUT)/preview: preview.c preview_platform.c $(addprefix $(SRC)/,$(CORE) $(UI)) $(OUT)/font_regular_ttf.c \
                $(OUT)/font_bold_ttf.c | $(OUT)
	$(CC) $(CFLAGS) $(UBSAN) -DKAIMODS_PREVIEW -DKAIMODS_NO_NET preview.c preview_platform.c \
	    $(addprefix $(SRC)/,$(CORE) $(UI)) $(OUT)/font_regular_ttf.c $(OUT)/font_bold_ttf.c \
	    -larchive -lwebp -lm -lpthread -o $@

preview: $(OUT)/preview
	rm -rf preview_out && mkdir -p preview_out
	./$(OUT)/preview preview_out
	for f in preview_out/*.ppm; do python3 tools.py png $$f $${f%.ppm}.png && rm $$f; done

# The real picks, from GameBanana files downloaded on the PC (DL=<folder of <file id>.bin>).
REAL    := util.c ini.c log.c mods.c convert.c unpack.c db.c json.c gamefiles.c

$(OUT)/realmods: realmods.c $(addprefix $(SRC)/,$(REAL)) | $(OUT)
	$(CC) $(CFLAGS) $(SAN) -DKAIMODS_NO_NET realmods.c $(addprefix $(SRC)/,$(REAL)) -larchive -lwebp -lm -lpthread -o $@

real: $(OUT)/realmods
	$(NORAND) ./$(OUT)/realmods $(DL)

# GameBanana's and Nexus's answers today, through the app's parsers. The
# requests need the internet: "livecheck urls" lists them, the answers are
# saved as $(LIVE)/<name>.json, then "make live LIVE=<that folder>".
LIVECHECK := db.c json.c util.c log.c convert.c mods.c ini.c gamefiles.c

$(OUT)/livecheck: livecheck.c $(addprefix $(SRC)/,$(LIVECHECK)) | $(OUT)
	$(CC) $(CFLAGS) $(UBSAN) -DKAIMODS_NO_NET livecheck.c $(addprefix $(SRC)/,$(LIVECHECK)) -lm -o $@

live: $(OUT)/livecheck
	./$(OUT)/livecheck parse $(LIVE)

# KaiMods' own HTTPS client against the real servers (needs the internet).
TLSLIVE := tls.c db.c json.c util.c log.c convert.c mods.c ini.c gamefiles.c

$(OUT)/tlslive: tlslive.c $(addprefix $(SRC)/,$(TLSLIVE)) | $(OUT)
	$(CC) $(CFLAGS) $(SAN) -DKAIMODS_NO_NET tlslive.c $(addprefix $(SRC)/,$(TLSLIVE)) $(TLSLIBS) -lm -lpthread -o $@

tlslive: $(OUT)/tlslive
	$(NORAND) ./$(OUT)/tlslive

# KaiMods' catalog: GameBanana files checked with the converter (tools/catalog/README.md).
$(OUT)/catalog: catalog.c $(addprefix $(SRC)/,$(REAL)) | $(OUT)
	$(CC) $(CFLAGS) $(UBSAN) -DKAIMODS_NO_NET catalog.c $(addprefix $(SRC)/,$(REAL)) -larchive -lm \
	    -lpthread -o $@

clean:
	rm -rf $(OUT) preview_out
