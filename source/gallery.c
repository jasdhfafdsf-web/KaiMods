#include "gallery.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define THUMB_FILE_MAX (24 * 1024 * 1024)

bool galleryWhen(const char *name, char *out, size_t size)
{
    for (int i = 0; i < 12; i++)
        if (!isdigit((unsigned char)name[i]))
            return false;
    snprintf(out, size, "%.4s-%.2s-%.2s %.2s:%.2s", name, name + 4, name + 6, name + 8, name + 10);
    return true;
}

typedef struct {
    Gallery *g;
    int cap;
} ScanCtx;

static bool scanOne(const char *full, const char *rel, long long size, void *user)
{
    (void)rel;
    ScanCtx *c = user;
    const char *name = pathName(full);
    bool picture = strEndsWithCase(name, ".jpg") || strEndsWithCase(name, ".jpeg") || strEndsWithCase(name, ".png");
    bool video = strEndsWithCase(name, ".mp4");
    if (!picture && !video)
        return true;
    if (c->g->count >= GALLERY_MAX)
        return false;
    if (c->g->count == c->cap) {
        int cap = c->cap ? c->cap * 2 : 256;
        GalleryItem *grown = realloc(c->g->items, (size_t)cap * sizeof(GalleryItem));
        if (!grown)
            return false;
        c->g->items = grown;
        c->cap = cap;
    }
    GalleryItem *it = &c->g->items[c->g->count++];
    memset(it, 0, sizeof(*it));
    strCopy(it->path, sizeof(it->path), full);
    galleryWhen(name, it->when, sizeof(it->when));
    it->video = video;
    it->size = size;
    return true;
}

void galleryScan(Gallery *g, const char *root)
{
    ScanCtx c = {g, g->count};
    // The capacity is at least the count; growing reallocs from there.
    walkFiles(root, scanOne, &c);
}

static int compareItems(const void *a, const void *b)
{
    const GalleryItem *x = a, *y = b;
    // Album names start with the date and time: newest first.
    int c = strcmp(pathName(y->path), pathName(x->path));
    return c ? c : strcmp(y->path, x->path);
}

void gallerySort(Gallery *g)
{
    if (g->count)
        qsort(g->items, (size_t)g->count, sizeof(GalleryItem), compareItems);
}

void galleryLoad(Gallery *g)
{
    memset(g, 0, sizeof(*g));
    char roots[4][KM_PATH_MAX];
    int n = galleryRoots(roots, 4, g->where, sizeof(g->where));
    g->roots = n;
    for (int i = 0; i < n; i++)
        galleryScan(g, roots[i]);
    gallerySort(g);
}

void galleryFree(Gallery *g)
{
    free(g->items);
    memset(g, 0, sizeof(*g));
}

bool galleryThumb(const GalleryItem *item, int w, int h, int radius, Image *out)
{
    if (item->video)
        return false;
    size_t size = 0;
    uint8_t *data = (uint8_t *)fileRead(item->path, THUMB_FILE_MAX, &size);
    if (!data)
        return false;
    size_t offset = 0, length = 0;
    bool ok = imageExifThumbnail(data, size, &offset, &length) &&
              imageDecode(data + offset, length, w, h, radius, out);
    if (!ok)
        ok = imageDecode(data, size, w, h, radius, out);
    free(data);
    return ok;
}

bool galleryFull(const GalleryItem *item, int w, int h, Image *out)
{
    if (item->video)
        return false;
    size_t size = 0;
    uint8_t *data = (uint8_t *)fileRead(item->path, THUMB_FILE_MAX, &size);
    if (!data)
        return false;
    bool ok = imageDecode(data, size, w, h, 0, out);
    free(data);
    return ok;
}
