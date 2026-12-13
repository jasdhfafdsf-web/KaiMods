#include "image.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "image_config.h"
#include "stb_image.h"

#include "util.h"

#ifdef KAIMODS_WEBP
#include <webp/decode.h>
#endif

#ifndef KAIMODS_NO_NET
#include "net.h"
#endif

void imageFree(Image *img)
{
    free(img->pixels);
    img->pixels = NULL;
    img->w = img->h = 0;
}

// Coverage of a pixel by a rounded rectangle's corner (0-255).
static unsigned cornerAlpha(int x, int y, int w, int h, int r)
{
    if (r <= 0)
        return 255;
    float cx = -1, cy = -1;
    if (x < r && y < r) {
        cx = (float)r;
        cy = (float)r;
    } else if (x >= w - r && y < r) {
        cx = (float)(w - r);
        cy = (float)r;
    } else if (x < r && y >= h - r) {
        cx = (float)r;
        cy = (float)(h - r);
    } else if (x >= w - r && y >= h - r) {
        cx = (float)(w - r);
        cy = (float)(h - r);
    } else {
        return 255;
    }
    float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
    float d = sqrtf(dx * dx + dy * dy) - (float)r;
    if (d <= -0.5f)
        return 255;
    if (d >= 0.5f)
        return 0;
    return (unsigned)((0.5f - d) * 255.0f);
}

bool imageFromPixels(const uint32_t *src, int sw, int sh, int w, int h, int radius, Image *out)
{
    memset(out, 0, sizeof(*out));
    if (!src || sw <= 0 || sh <= 0 || w <= 0 || h <= 0)
        return false;
    out->pixels = malloc((size_t)w * (size_t)h * 4);
    if (!out->pixels)
        return false;
    out->w = w;
    out->h = h;
    // Cover: scale so both sides fill, crop the middle.
    float scale = fmaxf((float)w / (float)sw, (float)h / (float)sh);
    float vw = (float)w / scale, vh = (float)h / scale;  // The source area shown.
    float x0 = ((float)sw - vw) / 2, y0 = ((float)sh - vh) / 2;
    float step_x = vw / (float)w, step_y = vh / (float)h;
    // Shrinking: the average of up to 6x6 evenly spread samples per pixel.
    // Enlarging: bilinear.
    int nx = step_x > 1 ? (int)ceilf(step_x) : 1, ny = step_y > 1 ? (int)ceilf(step_y) : 1;
    if (nx > 6)
        nx = 6;
    if (ny > 6)
        ny = 6;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            float r = 0, g = 0, b = 0, a = 0;
            for (int j = 0; j < ny; j++) {
                float sy = y0 + ((float)y + ((float)j + 0.5f) / (float)ny) * step_y - 0.5f;
                for (int i = 0; i < nx; i++) {
                    float sx = x0 + ((float)x + ((float)i + 0.5f) / (float)nx) * step_x - 0.5f;
                    int ix = (int)floorf(sx), iy = (int)floorf(sy);
                    float fx = sx - (float)ix, fy = sy - (float)iy;
                    int ax = ix < 0 ? 0 : ix >= sw ? sw - 1 : ix, bx = ix + 1 < 0 ? 0 : ix + 1 >= sw ? sw - 1 : ix + 1;
                    int ay = iy < 0 ? 0 : iy >= sh ? sh - 1 : iy, by = iy + 1 < 0 ? 0 : iy + 1 >= sh ? sh - 1 : iy + 1;
                    uint32_t p00 = src[(size_t)ay * (size_t)sw + (size_t)ax];
                    uint32_t p10 = src[(size_t)ay * (size_t)sw + (size_t)bx];
                    uint32_t p01 = src[(size_t)by * (size_t)sw + (size_t)ax];
                    uint32_t p11 = src[(size_t)by * (size_t)sw + (size_t)bx];
                    float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
#define CH(p, s) ((float)((p) >> (s) & 0xFF))
                    r += CH(p00, 0) * w00 + CH(p10, 0) * w10 + CH(p01, 0) * w01 + CH(p11, 0) * w11;
                    g += CH(p00, 8) * w00 + CH(p10, 8) * w10 + CH(p01, 8) * w01 + CH(p11, 8) * w11;
                    b += CH(p00, 16) * w00 + CH(p10, 16) * w10 + CH(p01, 16) * w01 + CH(p11, 16) * w11;
                    a += CH(p00, 24) * w00 + CH(p10, 24) * w10 + CH(p01, 24) * w01 + CH(p11, 24) * w11;
#undef CH
                }
            }
            float n = (float)(nx * ny);
            unsigned ur = (unsigned)(r / n + 0.5f), ug = (unsigned)(g / n + 0.5f), ub = (unsigned)(b / n + 0.5f);
            unsigned ua = (unsigned)(a / n + 0.5f);
            ur = ur > 255 ? 255 : ur;
            ug = ug > 255 ? 255 : ug;
            ub = ub > 255 ? 255 : ub;
            ua = (ua > 255 ? 255 : ua) * cornerAlpha(x, y, w, h, radius) / 255;
            out->pixels[(size_t)y * (size_t)w + (size_t)x] = ur | ug << 8 | ub << 16 | ua << 24;
        }
    }
    return true;
}

// w x h made as large as fits in the box w x h with the shape sw x sh.
static void fitInside(int sw, int sh, int *w, int *h)
{
    if (sw <= 0 || sh <= 0)
        return;
    if ((long long)sw * *h > (long long)sh * *w) {
        int fh = (int)((long long)*w * sh / sw);
        *h = fh > 0 ? fh : 1;
    } else {
        int fw = (int)((long long)*h * sw / sh);
        *w = fw > 0 ? fw : 1;
    }
}

static bool decodeAny(const void *data, size_t size, int w, int h, int radius, bool fit, Image *out);

bool imageDecode(const void *data, size_t size, int w, int h, int radius, Image *out)
{
    return decodeAny(data, size, w, h, radius, false, out);
}

bool imageDecodeFit(const void *data, size_t size, int w, int h, Image *out)
{
    return decodeAny(data, size, w, h, 0, true, out);
}

static bool decodeAny(const void *data, size_t size, int w, int h, int radius, bool fit, Image *out)
{
    memset(out, 0, sizeof(*out));
    if (!data || size == 0 || size > 64 * 1024 * 1024)
        return false;
    int sw = 0, sh = 0, channels = 0;
#ifdef KAIMODS_WEBP
    // WebP (Nexus Mods' pictures): "RIFF" <size> "WEBP".
    const uint8_t *b = data;
    if (size > 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WEBP", 4)) {
        if (!WebPGetInfo(b, size, &sw, &sh) || sw <= 0 || sh <= 0 || (long long)sw * sh > 40LL * 1000 * 1000)
            return false;
        uint8_t *pixels = WebPDecodeRGBA(b, size, &sw, &sh);
        if (!pixels)
            return false;
        if (fit)
            fitInside(sw, sh, &w, &h);
        bool ok = imageFromPixels((const uint32_t *)pixels, sw, sh, w, h, radius, out);
        WebPFree(pixels);
        return ok;
    }
#endif
    unsigned char *rgba = stbi_load_from_memory(data, (int)size, &sw, &sh, &channels, 4);
    if (!rgba)
        return false;
    if (fit)
        fitInside(sw, sh, &w, &h);
    bool ok = imageFromPixels((const uint32_t *)rgba, sw, sh, w, h, radius, out);
    stbi_image_free(rgba);
    return ok;
}

// ---------------------------------------------------------------- EXIF

static unsigned get16(const uint8_t *p, bool le)
{
    return le ? (unsigned)(p[0] | p[1] << 8) : (unsigned)(p[0] << 8 | p[1]);
}

static uint32_t get32(const uint8_t *p, bool le)
{
    return le ? (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24
              : (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

bool imageExifThumbnail(const uint8_t *data, size_t size, size_t *offset, size_t *length)
{
    if (size < 4 || data[0] != 0xFF || data[1] != 0xD8)
        return false;
    size_t at = 2;
    while (at + 4 <= size && data[at] == 0xFF) {
        uint8_t marker = data[at + 1];
        size_t len = (size_t)data[at + 2] << 8 | data[at + 3];
        if (marker == 0xDA || len < 2 || at + 2 + len > size)
            return false;  // Image data: no EXIF before it.
        if (marker == 0xE1 && len >= 16 && !memcmp(data + at + 4, "Exif\0\0", 6)) {
            const uint8_t *tiff = data + at + 10;
            size_t tiff_size = len - 8;
            bool le = tiff[0] == 'I';
            if (tiff_size < 8 || (tiff[0] != 'I' && tiff[0] != 'M'))
                return false;
            uint32_t ifd0 = get32(tiff + 4, le);
            if (ifd0 + 2 > tiff_size)
                return false;
            unsigned entries = get16(tiff + ifd0, le);
            size_t next_at = ifd0 + 2 + (size_t)entries * 12;
            if (next_at + 4 > tiff_size)
                return false;
            uint32_t ifd1 = get32(tiff + next_at, le);
            if (!ifd1 || ifd1 + 2 > tiff_size)
                return false;
            unsigned count = get16(tiff + ifd1, le);
            uint32_t thumb_off = 0, thumb_len = 0;
            for (unsigned i = 0; i < count; i++) {
                size_t e = ifd1 + 2 + (size_t)i * 12;
                if (e + 12 > tiff_size)
                    return false;
                unsigned tag = get16(tiff + e, le);
                uint32_t value = get16(tiff + e + 2, le) == 3 ? get16(tiff + e + 8, le) : get32(tiff + e + 8, le);
                if (tag == 0x0201)
                    thumb_off = value;
                else if (tag == 0x0202)
                    thumb_len = value;
            }
            if (!thumb_off || !thumb_len || (size_t)thumb_off + thumb_len > tiff_size)
                return false;
            *offset = (size_t)(tiff - data) + thumb_off;
            *length = thumb_len;
            return data[*offset] == 0xFF && data[*offset + 1] == 0xD8;
        }
        at += 2 + len;
    }
    return false;
}

// ---------------------------------------------------------------- web pictures

#define WEB_SLOTS 64
// Pictures load this many at a time (as a browser does), each on its own thread
// and connection.
#define WEB_THREADS 3
#define WEB_MAX_BYTES (4 * 1024 * 1024)

typedef enum { SLOT_FREE, SLOT_WANTED, SLOT_LOADING, SLOT_READY, SLOT_FAILED } SlotState;

typedef struct {
    SlotState state;
    char url[320];
    int w, h, radius;
    Image img;
    uint64_t used;  // When it was last asked for (for reuse).
} Slot;

static Slot g_slots[WEB_SLOTS];
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_threads[WEB_THREADS];
static int g_thread_count;
static volatile bool g_running;
static uint64_t g_clock;
static volatile bool g_arrived;
static volatile bool g_cancel;  // Stops a download in progress when the app closes.

#ifndef KAIMODS_NO_NET
static void *webMain(void *arg)
{
    (void)arg;
    NetClient *client = netClientOpen();
    netClientSetCancel(client, &g_cancel);
    while (g_running) {
        int pick = -1;
        pthread_mutex_lock(&g_lock);
        uint64_t newest = 0;
        for (int i = 0; i < WEB_SLOTS; i++)  // The most recently asked for first.
            if (g_slots[i].state == SLOT_WANTED && g_slots[i].used >= newest) {
                newest = g_slots[i].used;
                pick = i;
            }
        char url[320];
        int w = 0, h = 0, radius = 0;
        if (pick >= 0) {
            g_slots[pick].state = SLOT_LOADING;
            strCopy(url, sizeof(url), g_slots[pick].url);
            w = g_slots[pick].w;
            h = g_slots[pick].h;
            radius = g_slots[pick].radius;
        }
        pthread_mutex_unlock(&g_lock);
        if (pick < 0) {
            usleep(30000);
            continue;
        }
        NetResponse r;
        Image img = {0};
        bool ok = client && netFetchText(client, url, NULL, WEB_MAX_BYTES, &r);
        if (ok) {
            ok = radius < 0 ? imageDecodeFit(r.data, r.size, w, h, &img) : imageDecode(r.data, r.size, w, h, radius, &img);
            netResponseFree(&r);
        }
        pthread_mutex_lock(&g_lock);
        if (g_slots[pick].state == SLOT_LOADING && !strcmp(g_slots[pick].url, url)) {
            g_slots[pick].img = img;
            g_slots[pick].state = ok ? SLOT_READY : SLOT_FAILED;
            img.pixels = NULL;
        }
        pthread_mutex_unlock(&g_lock);
        imageFree(&img);
        g_arrived = true;
    }
    netClientClose(client);
    return NULL;
}
#endif

void imageWebStart(void)
{
#ifndef KAIMODS_NO_NET
    if (g_running)
        return;
    g_running = true;
    g_cancel = false;
    // curl, TLS and the image decoders run on them: libounce's default 128 KB is too tight.
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    g_thread_count = 0;
    for (int i = 0; i < WEB_THREADS; i++)
        if (pthread_create(&g_threads[g_thread_count], &attr, webMain, NULL) == 0)
            g_thread_count++;
    g_running = g_thread_count > 0;
    pthread_attr_destroy(&attr);
#endif
}

void imageWebDropLarge(void (*forget)(const uint32_t *pixels))
{
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < WEB_SLOTS; i++) {
        Slot *s = &g_slots[i];
        if (s->state == SLOT_READY && (long)s->img.w * s->img.h >= 1000000L) {
            if (forget)
                forget(s->img.pixels);
            imageFree(&s->img);
            s->state = SLOT_FREE;
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void imageWebStop(void)
{
    if (g_running) {
        g_running = false;
        g_cancel = true;
        for (int i = 0; i < g_thread_count; i++)
            pthread_join(g_threads[i], NULL);
        g_thread_count = 0;
    }
    for (int i = 0; i < WEB_SLOTS; i++) {
        imageFree(&g_slots[i].img);
        g_slots[i].state = SLOT_FREE;
    }
}

#ifdef KAIMODS_PREVIEW
// The PC previews draw a stand-in picture for each address: no downloads.
static const Image *previewPicture(const char *url, int w, int h, int radius)
{
    static struct {
        char url[320];
        int w, h;
        Image img;
    } made[64];
    static int next;
    for (int i = 0; i < 64; i++)
        if (made[i].img.pixels && made[i].w == w && made[i].h == h && !strcmp(made[i].url, url))
            return &made[i].img;
    unsigned hash = 2166136261u;
    for (const char *c = url; *c; c++)
        hash = (hash ^ (unsigned char)*c) * 16777619u;
    int sw = 64, sh = 36;
    uint32_t src[64 * 36];
    unsigned r0 = 40 + hash % 160, g0 = 40 + (hash >> 8) % 160, b0 = 60 + (hash >> 16) % 160;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            unsigned k = (unsigned)(x * 3 + y * 5);
            unsigned r = (r0 * (100 - y * 2) / 100 + k / 3) & 0xFF, g = (g0 * (100 - y) / 100 + k / 4) & 0xFF;
            unsigned b = (b0 + (unsigned)x) & 0xFF;
            bool hill = y > 22 + (int)(6 * sinf((float)x / 9.0f + (float)(hash % 7)));
            if (hill) {
                r = r / 3;
                g = g / 2 + 30;
                b = b / 3;
            }
            src[y * sw + x] = r | g << 8 | b << 16 | 0xFFu << 24;
        }
    int i = next++ % 64;
    imageFree(&made[i].img);
    if (!imageFromPixels(src, sw, sh, w, h, radius > 0 ? radius : 0, &made[i].img))
        return NULL;
    strCopy(made[i].url, sizeof(made[i].url), url);
    made[i].w = w;
    made[i].h = h;
    return &made[i].img;
}
#endif

const Image *imageWebGet(const char *url, int w, int h, int radius)
{
    if (!url || !url[0])
        return NULL;
#ifdef KAIMODS_PREVIEW
    return previewPicture(url, w, h, radius);
#endif
    pthread_mutex_lock(&g_lock);
    g_clock++;
    int free_slot = -1, oldest = -1;
    const Image *result = NULL;
    bool found = false;
    for (int i = 0; i < WEB_SLOTS; i++) {
        Slot *s = &g_slots[i];
        if (s->state != SLOT_FREE && s->w == w && s->h == h && !strcmp(s->url, url)) {
            s->used = g_clock;
            result = s->state == SLOT_READY ? &s->img : NULL;
            found = true;
            break;
        }
        if (s->state == SLOT_FREE && free_slot < 0)
            free_slot = i;
        if (s->state != SLOT_LOADING && (oldest < 0 || s->used < g_slots[oldest].used))
            oldest = i;
    }
    if (!found) {
        int i = free_slot >= 0 ? free_slot : oldest;
        if (i >= 0) {
            Slot *s = &g_slots[i];
            imageFree(&s->img);
            s->state = SLOT_WANTED;
            strCopy(s->url, sizeof(s->url), url);
            s->w = w;
            s->h = h;
            s->radius = radius;
            s->used = g_clock;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

bool imageWebPoll(void)
{
    bool arrived = g_arrived;
    g_arrived = false;
    return arrived;
}
