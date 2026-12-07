#!/bin/sh
# Draws every preview screen (tests/preview.c) with the CPU backend (gfx.c)
# and with the GPU one (gfx_gl.c, on Mesa's software OpenGL ES), then
# compares them scene by scene. From the KaiMods folder:
#   docker build -t kaimods-gltest tools/gltest     (after kaimods-host: tests/Dockerfile)
#   docker run --rm -v "$PWD:/w" -w /w kaimods-gltest sh tools/gltest/run.sh
set -e
T=tests
OUT=tools/gltest/build
rm -rf "$OUT" && mkdir -p "$OUT/cpu" "$OUT/gpu"
make -s -C "$T" build/font_regular_ttf.c build/font_bold_ttf.c
CORE="util.c ini.c log.c mods.c convert.c unpack.c db.c json.c gallery.c image.c image_impl.c gamefiles.c dumpinfo.c
      dumpkit.c nexus.c compat.c checker.c files.c touch.c phone.c qr.c app.c ui.c font.c loader.c ftpd.c"
SRC=""
for f in $CORE; do SRC="$SRC source/$f"; done
FLAGS="-std=gnu11 -O1 -Isource -Ithird_party -I$T/build -DKAIMODS_VERSION=\"1.0.0\" -DKAIMODS_WEBP -DKAIMODS_PREVIEW
       -DKAIMODS_NO_NET -w"
LIBS="-larchive -lwebp -lm -lpthread"
gcc $FLAGS $T/preview.c $T/preview_platform.c $SRC source/gfx.c $T/build/font_regular_ttf.c \
    $T/build/font_bold_ttf.c -o "$OUT/preview_cpu" $LIBS
gcc $FLAGS -DKAIPLAYER_GPU $T/preview.c $T/preview_platform.c $SRC source/gfx_gl.c tools/gltest/gfx_gl_host.c \
    $T/build/font_regular_ttf.c $T/build/font_bold_ttf.c -o "$OUT/preview_gpu" $LIBS -lEGL -lGLESv2
(cd "$T" && "../$OUT/preview_cpu" "../$OUT/cpu" >/dev/null)
(cd "$T" && "../$OUT/preview_gpu" "../$OUT/gpu" >/dev/null)
echo "drew $(ls "$OUT/gpu" | grep -c ppm) screens each way"
python3 tools/gltest/compare.py "$OUT"
