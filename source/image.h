// Pictures: decoding (JPEG, PNG), scaling to the exact framebuffer size they
// are drawn at, rounded corners, and a loader thread for pictures on the
// internet (mod previews) with a small cache.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int w, h;          // Framebuffer pixels.
    uint32_t *pixels;  // RGBA (0xAABBGGRR), w * h.
} Image;

// Decodes a JPEG or PNG and scales it to cover w x h (cropping the middle,
// like a photo in a frame), with corners rounded by radius (framebuffer
// pixels). False if it isn't a picture.
bool imageDecode(const void *data, size_t size, int w, int h, int radius, Image *out);
// The whole picture, as large as fits in w x h (its own shape kept, nothing cut).
bool imageDecodeFit(const void *data, size_t size, int w, int h, Image *out);
// The same from RGBA pixels already decoded (sw x sh).
bool imageFromPixels(const uint32_t *src, int sw, int sh, int w, int h, int radius, Image *out);
void imageFree(Image *img);

// A JPEG's own small preview (EXIF thumbnail), if it has one: the start and
// size of that JPEG inside data. Screenshots carry one, so a gallery of
// hundreds needs no full decode.
bool imageExifThumbnail(const uint8_t *data, size_t size, size_t *offset, size_t *length);

// ---- pictures from the internet
// Asks for a picture at w x h (framebuffer pixels), filling it (radius < 0:
// as large as fits inside it, its shape kept). Returns it once loaded
// (owned by the cache: valid until the next imageWebPoll), NULL until then
// or if it failed. Call imageWebPoll once per frame.
void imageWebStart(void);
void imageWebStop(void);
const Image *imageWebGet(const char *url, int w, int h, int radius);
// True if a picture arrived since the last call (the screen should be drawn again).
bool imageWebPoll(void);
// Lets go of the screen-sized pictures loaded (a mod's, shown whole), each
// handed to forget first (the GPU's copy goes too).
void imageWebDropLarge(void (*forget)(const uint32_t *pixels));
