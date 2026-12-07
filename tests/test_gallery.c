// The gallery: Album file names, listing and sorting, and the small EXIF
// preview inside a JPEG.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "gallery.h"
#include "image.h"
#include "util.h"

static void put(const char *path, const void *data, size_t n)
{
    mkdirsFor(path);
    fileWrite(path, data, n);
}

void testGallery(void)
{
    char when[32];
    CHECK(galleryWhen("2026113021140800-0123ABCD.jpg", when, sizeof(when)));
    CHECK_STR(when, "2026-11-30 21:14");
    CHECK(!galleryWhen("screenshot.jpg", when, sizeof(when)));

    // A JPEG whose EXIF (little-endian TIFF) has a thumbnail in IFD1.
    uint8_t jpeg[200] = {0xFF, 0xD8, 0xFF, 0xE1};
    const uint8_t thumb[] = {0xFF, 0xD8, 0xFF, 0xD9};
    size_t at = 6;
    memcpy(jpeg + at, "Exif\0\0", 6);
    at += 6;
    size_t tiff = at;
    const uint8_t header[] = {'I', 'I', 42, 0, 8, 0, 0, 0};
    memcpy(jpeg + at, header, 8);
    at += 8;
    // IFD0: no entries, next IFD at 14.
    const uint8_t ifd0[] = {0, 0, 14, 0, 0, 0};
    memcpy(jpeg + at, ifd0, 6);
    at += 6;
    // IFD1 at 14: two entries (0x201 offset, 0x202 length), next 0.
    const uint8_t ifd1[] = {2, 0,
                            0x01, 0x02, 4, 0, 1, 0, 0, 0, 44, 0, 0, 0,
                            0x02, 0x02, 4, 0, 1, 0, 0, 0, 4, 0, 0, 0,
                            0, 0, 0, 0};
    memcpy(jpeg + at, ifd1, sizeof(ifd1));
    at += sizeof(ifd1);
    memcpy(jpeg + tiff + 44, thumb, sizeof(thumb));
    size_t app1_len = (tiff + 44 + sizeof(thumb)) - 4;
    jpeg[4] = (uint8_t)(app1_len >> 8);
    jpeg[5] = (uint8_t)app1_len;
    size_t total = 4 + app1_len;
    jpeg[total] = 0xFF;
    jpeg[total + 1] = 0xD9;
    size_t offset = 0, length = 0;
    CHECK(imageExifThumbnail(jpeg, total + 2, &offset, &length));
    CHECK(offset == tiff + 44 && length == 4);
    // Damaged: the length runs past the end.
    jpeg[5] = 0xF0;
    CHECK(!imageExifThumbnail(jpeg, total + 2, &offset, &length));
    CHECK(!imageExifThumbnail((const uint8_t *)"not a jpeg", 10, &offset, &length));

    // Listing: pictures and videos, newest first.
    const char *root = "/tmp/kmtest/album";
    put("/tmp/kmtest/album/2026/11/29/2026112912000900-AAAA.jpg", "x", 1);
    put("/tmp/kmtest/album/2026/11/30/2026113021140800-BBBB.jpg", "x", 1);
    put("/tmp/kmtest/album/2026/11/30/2026113022000000-CCCC.mp4", "x", 1);
    put("/tmp/kmtest/album/2026/11/30/notes.txt", "x", 1);
    Gallery g;
    memset(&g, 0, sizeof(g));
    galleryScan(&g, root);
    gallerySort(&g);
    CHECK(g.count == 3);
    CHECK(g.count == 3 && strstr(g.items[0].path, "2026113022000000") && g.items[0].video);
    CHECK(g.count == 3 && strstr(g.items[2].path, "2026112912000900") && !g.items[2].video);
    galleryFree(&g);

    // Scaling: an image fills the size asked, cropping the middle, corners rounded.
    uint32_t src[4 * 2];
    for (int i = 0; i < 8; i++)
        src[i] = 0xFF0000FFu;  // red
    Image img;
    CHECK(imageFromPixels(src, 4, 2, 10, 10, 3, &img));
    CHECK(img.w == 10 && img.h == 10);
    CHECK((img.pixels[5 * 10 + 5] & 0xFF) == 0xFF && (img.pixels[5 * 10 + 5] >> 24) == 0xFF);
    CHECK((img.pixels[0] >> 24) < 0x40);  // A rounded corner is see-through.
    imageFree(&img);
}

// The console's album folders aren't on the PC: galleryLoad finds none here.
int galleryRoots(char roots[][KM_PATH_MAX], int max, char *where, size_t where_size)
{
    (void)roots;
    (void)max;
    snprintf(where, where_size, "none");
    return 0;
}
