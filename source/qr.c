// QR codes (ISO/IEC 18004): byte mode, error correction level M, versions 1
// to 10. Written for KaiMods; the layout follows the standard's steps: the
// data and its Reed-Solomon codewords, the fixed patterns, the codewords in
// the zigzag, then the mask that reads best.
#include "qr.h"

#include <stdlib.h>
#include <string.h>

// Level M, by version: error correction codewords in each block, and blocks.
static const uint8_t ECC_PER_BLOCK[QR_VERSION_MAX + 1] = {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26};
static const uint8_t BLOCKS[QR_VERSION_MAX + 1] = {0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5};

#define MAX_CODEWORDS 346  // Version 10's.
#define MAX_BLOCK 80

typedef struct {
    int size;
    uint8_t *m;                             // 1: dark.
    uint8_t fn[QR_SIZE_MAX * QR_SIZE_MAX];  // 1: part of a fixed pattern (never data, never masked).
} Qr;

// Modules left for data (and its error correction) in a version.
static int rawModules(int ver)
{
    int result = (16 * ver + 128) * ver + 64;
    if (ver >= 2) {
        int align = ver / 7 + 2;
        result -= (25 * align - 10) * align - 55;
        if (ver >= 7)
            result -= 36;
    }
    return result;
}

static int dataCodewords(int ver)
{
    return rawModules(ver) / 8 - ECC_PER_BLOCK[ver] * BLOCKS[ver];
}

// ---- Reed-Solomon over GF(256), polynomial x^8 + x^4 + x^3 + x^2 + 1

static uint8_t gfMul(uint8_t x, uint8_t y)
{
    int z = 0;
    for (int i = 7; i >= 0; i--) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return (uint8_t)z;
}

// The generator polynomial of the given degree, highest term first (its leading 1 left out).
static void rsDivisor(int degree, uint8_t *out)
{
    memset(out, 0, (size_t)degree);
    out[degree - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; i++) {
        for (int j = 0; j < degree; j++) {
            out[j] = gfMul(out[j], root);
            if (j + 1 < degree)
                out[j] ^= out[j + 1];
        }
        root = gfMul(root, 0x02);
    }
}

static void rsRemainder(const uint8_t *data, int len, const uint8_t *divisor, int degree, uint8_t *out)
{
    memset(out, 0, (size_t)degree);
    for (int i = 0; i < len; i++) {
        uint8_t factor = data[i] ^ out[0];
        memmove(out, out + 1, (size_t)degree - 1);
        out[degree - 1] = 0;
        for (int j = 0; j < degree; j++)
            out[j] ^= gfMul(divisor[j], factor);
    }
}

// ---- the fixed patterns

static void setFn(Qr *q, int x, int y, int dark)
{
    q->m[y * q->size + x] = (uint8_t)(dark != 0);
    q->fn[y * q->size + x] = 1;
}

static void drawFinder(Qr *q, int cx, int cy)
{
    for (int dy = -4; dy <= 4; dy++)
        for (int dx = -4; dx <= 4; dx++) {
            int x = cx + dx, y = cy + dy, ax = abs(dx), ay = abs(dy), d = ax > ay ? ax : ay;
            if (x >= 0 && x < q->size && y >= 0 && y < q->size)
                setFn(q, x, y, d != 2 && d != 4);  // The 3x3 middle, a ring, and the light separator.
        }
}

static void drawAlignment(Qr *q, int cx, int cy)
{
    for (int dy = -2; dy <= 2; dy++)
        for (int dx = -2; dx <= 2; dx++) {
            int ax = abs(dx), ay = abs(dy);
            setFn(q, cx + dx, cy + dy, (ax > ay ? ax : ay) != 1);
        }
}

// Where alignment patterns go along each axis (rows and columns alike).
static int alignmentPositions(int ver, int size, int *out)
{
    if (ver == 1)
        return 0;
    int n = ver / 7 + 2;
    int step = (ver * 4 + n * 2 + 1) / (n * 2 - 2) * 2;
    out[0] = 6;
    for (int i = n - 1, pos = size - 7; i >= 1; i--, pos -= step)
        out[i] = pos;
    return n;
}

// The 15 format bits (level M and the mask), twice, and the dark module.
static void drawFormat(Qr *q, int mask)
{
    int data = (0 << 3) | mask;  // Level M is 00.
    int rem = data;
    for (int i = 0; i < 10; i++)
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = ((data << 10) | rem) ^ 0x5412;
    int size = q->size;
    for (int i = 0; i <= 5; i++)
        setFn(q, 8, i, (bits >> i) & 1);
    setFn(q, 8, 7, (bits >> 6) & 1);
    setFn(q, 8, 8, (bits >> 7) & 1);
    setFn(q, 7, 8, (bits >> 8) & 1);
    for (int i = 9; i < 15; i++)
        setFn(q, 14 - i, 8, (bits >> i) & 1);
    for (int i = 0; i < 8; i++)
        setFn(q, size - 1 - i, 8, (bits >> i) & 1);
    for (int i = 8; i < 15; i++)
        setFn(q, 8, size - 15 + i, (bits >> i) & 1);
    setFn(q, 8, size - 8, 1);
}

// Versions 7 and up: their number, with error correction, in two 6x3 blocks.
static void drawVersion(Qr *q, int ver)
{
    if (ver < 7)
        return;
    int rem = ver;
    for (int i = 0; i < 12; i++)
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    long bits = ((long)ver << 12) | rem;
    for (int i = 0; i < 18; i++) {
        int bit = (int)((bits >> i) & 1), a = q->size - 11 + i % 3, b = i / 3;
        setFn(q, a, b, bit);
        setFn(q, b, a, bit);
    }
}

static void drawFixed(Qr *q, int ver)
{
    int size = q->size;
    for (int i = 0; i < size; i++) {
        setFn(q, 6, i, i % 2 == 0);
        setFn(q, i, 6, i % 2 == 0);
    }
    drawFinder(q, 3, 3);
    drawFinder(q, size - 4, 3);
    drawFinder(q, 3, size - 4);
    int pos[8];
    int n = alignmentPositions(ver, size, pos);
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            if (!((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0)))  // Not on a finder.
                drawAlignment(q, pos[i], pos[j]);
    drawFormat(q, 0);  // Its modules taken now; the real bits once the mask is chosen.
    drawVersion(q, ver);
}

// The codewords in the zigzag: two columns at a time from the right, up then
// down, around the fixed patterns (column 6 is the timing pattern's).
static void drawCodewords(Qr *q, const uint8_t *data, int len)
{
    int size = q->size, i = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        for (int vert = 0; vert < size; vert++)
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? size - 1 - vert : vert;
                if (!q->fn[y * size + x] && i < len * 8) {
                    q->m[y * size + x] = (data[i >> 3] >> (7 - (i & 7))) & 1;
                    i++;
                }
            }
    }
}

static void applyMask(Qr *q, int mask)
{
    int size = q->size;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            if (q->fn[y * size + x])
                continue;
            bool invert;
            switch (mask) {
            case 0: invert = (x + y) % 2 == 0; break;
            case 1: invert = y % 2 == 0; break;
            case 2: invert = x % 3 == 0; break;
            case 3: invert = (x + y) % 3 == 0; break;
            case 4: invert = (x / 3 + y / 2) % 2 == 0; break;
            case 5: invert = x * y % 2 + x * y % 3 == 0; break;
            case 6: invert = (x * y % 2 + x * y % 3) % 2 == 0; break;
            default: invert = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
            }
            q->m[y * size + x] ^= (uint8_t)invert;
        }
}

// ---- how well a mask reads (lower is better): long runs, 2x2 blocks, finder look-alikes, and too much of one colour

static int moduleAt(const Qr *q, int x, int y, bool column)
{
    int size = q->size;
    int cx = column ? y : x, cy = column ? x : y;
    if (cx < 0 || cx >= size || cy < 0 || cy >= size)
        return 0;  // Around the code: light.
    return q->m[cy * size + cx];
}

static long penalty(const Qr *q)
{
    int size = q->size;
    long score = 0;
    static const uint8_t FINDER_A[11] = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0};
    static const uint8_t FINDER_B[11] = {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1};
    for (int pass = 0; pass < 2; pass++) {
        bool column = pass == 1;
        for (int y = 0; y < size; y++) {
            int run = 1;
            for (int x = 1; x <= size; x++) {
                if (x < size && moduleAt(q, x, y, column) == moduleAt(q, x - 1, y, column)) {
                    run++;
                    continue;
                }
                if (run >= 5)
                    score += 3 + (run - 5);
                run = 1;
            }
            for (int x = -10; x < size; x++) {
                bool a = true, b = true;
                for (int k = 0; k < 11 && (a || b); k++) {
                    int v = moduleAt(q, x + k, y, column);
                    a = a && v == FINDER_A[k];
                    b = b && v == FINDER_B[k];
                }
                score += (a ? 40 : 0) + (b ? 40 : 0);
            }
        }
    }
    int dark = 0;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            int c = q->m[y * size + x];
            dark += c;
            if (x + 1 < size && y + 1 < size && c == q->m[y * size + x + 1] && c == q->m[(y + 1) * size + x] &&
                c == q->m[(y + 1) * size + x + 1])
                score += 3;
        }
    int total = size * size;
    int k = (abs(dark * 20 - total * 10) + total - 1) / total - 1;
    score += (long)k * 10;
    return score;
}

static void putBits(uint8_t *buf, int *used, unsigned value, int count)
{
    for (int i = count - 1; i >= 0; i--) {
        if ((value >> i) & 1)
            buf[*used >> 3] |= (uint8_t)(0x80 >> (*used & 7));
        (*used)++;
    }
}

int qrEncode(const char *text, uint8_t modules[QR_SIZE_MAX * QR_SIZE_MAX])
{
    size_t len = strlen(text);
    int ver = 1;
    for (; ver <= QR_VERSION_MAX; ver++) {
        int count_bits = ver <= 9 ? 8 : 16;
        if (4 + count_bits + 8 * (long)len <= dataCodewords(ver) * 8L)
            break;
    }
    if (ver > QR_VERSION_MAX)
        return 0;
    // The data: byte mode, its length, the bytes, a terminator, then padding.
    uint8_t data[MAX_CODEWORDS];
    memset(data, 0, sizeof(data));
    int used = 0, capacity = dataCodewords(ver) * 8;
    putBits(data, &used, 0x4, 4);
    putBits(data, &used, (unsigned)len, ver <= 9 ? 8 : 16);
    for (size_t i = 0; i < len; i++)
        putBits(data, &used, (uint8_t)text[i], 8);
    int terminator = capacity - used < 4 ? capacity - used : 4;
    used += terminator;
    used = (used + 7) / 8 * 8;
    for (uint8_t pad = 0xEC; used < capacity; pad ^= 0xEC ^ 0x11)
        putBits(data, &used, pad, 8);
    // Blocks, each with its error correction, then interleaved a codeword at a time.
    int blocks = BLOCKS[ver], ecc_len = ECC_PER_BLOCK[ver], raw = rawModules(ver) / 8;
    int short_blocks = blocks - raw % blocks, short_len = raw / blocks;
    uint8_t divisor[32], block[8][MAX_BLOCK], ecc[32];
    rsDivisor(ecc_len, divisor);
    for (int i = 0, k = 0; i < blocks; i++) {
        int dat_len = short_len - ecc_len + (i < short_blocks ? 0 : 1);
        rsRemainder(data + k, dat_len, divisor, ecc_len, ecc);
        memcpy(block[i], data + k, (size_t)dat_len);
        if (i < short_blocks)
            block[i][dat_len] = 0;  // A gap, so every block lines up; skipped below.
        memcpy(block[i] + short_len + 1 - ecc_len, ecc, (size_t)ecc_len);
        k += dat_len;
    }
    uint8_t all[MAX_CODEWORDS];
    int n = 0;
    for (int i = 0; i <= short_len; i++)
        for (int j = 0; j < blocks; j++)
            if (i != short_len - ecc_len || j >= short_blocks)
                all[n++] = block[j][i];
    // The symbol.
    static Qr q;
    memset(&q, 0, sizeof(q));
    q.size = 17 + 4 * ver;
    q.m = modules;
    memset(modules, 0, (size_t)q.size * q.size);
    drawFixed(&q, ver);
    drawCodewords(&q, all, n);
    int best = 0;
    long best_score = -1;
    for (int mask = 0; mask < 8; mask++) {
        applyMask(&q, mask);
        drawFormat(&q, mask);
        long score = penalty(&q);
        if (best_score < 0 || score < best_score) {
            best = mask;
            best_score = score;
        }
        applyMask(&q, mask);  // Undone.
    }
    applyMask(&q, best);
    drawFormat(&q, best);
    return q.size;
}
