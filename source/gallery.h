// The gallery: the console's screenshots and videos (the Album), from
// console memory and the SD card. Read only.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "image.h"
#include "util.h"

#define GALLERY_MAX 4000

typedef struct {
    char path[KM_PATH_MAX];
    char when[32];  // "2026-11-30 21:14", from the file name; "" if it has none.
    bool video;
    long long size;
} GalleryItem;

typedef struct {
    GalleryItem *items;
    int count;
    int roots;          // Album folders found.
    char where[96];     // "console memory and SD card"
} Gallery;

// Mounts the album folders (gallery_switch.c on the console) and lists every
// picture and video in them, newest first.
void galleryLoad(Gallery *g);
void galleryFree(Gallery *g);
// The folders it read: device paths ("album:/", "sdmc:/Nintendo/Album").
int galleryRoots(char roots[][KM_PATH_MAX], int max, char *where, size_t where_size);
void galleryUnmount(void);

// A picture's small preview (from its EXIF thumbnail when it has one), w x h.
bool galleryThumb(const GalleryItem *item, int w, int h, int radius, Image *out);
// The whole picture, to fit w x h.
bool galleryFull(const GalleryItem *item, int w, int h, Image *out);

// ---- pieces, for the tests
// Lists the album files below root into g (appending).
void galleryScan(Gallery *g, const char *root);
void gallerySort(Gallery *g);
// "2026113021140800-ABCDEF.jpg" -> "2026-11-30 21:14".
bool galleryWhen(const char *name, char *out, size_t size);
