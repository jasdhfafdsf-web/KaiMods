// Raw DEFLATE decoder (RFC 1951), following the structure of zlib's puff.c
// (Mark Adler): canonical Huffman codes decoded one bit at a time. Small and
// slow, which is fine for a few kilobytes of game titles.
#include "inflate.h"

#include <string.h>

#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define FIXLCODES 288

typedef struct {
    const uint8_t* in;
    size_t in_size;
    size_t in_pos;
    uint32_t bit_buffer;
    int bit_count;
    uint8_t* out;
    size_t out_capacity;
    size_t out_pos;
} State;

typedef struct {
    uint16_t count[MAXBITS + 1];
    uint16_t symbol[FIXLCODES];
} Huffman;

static int bits(State* s, int need) {
    uint32_t value = s->bit_buffer;
    while (s->bit_count < need) {
        if (s->in_pos >= s->in_size) return -1;
        value |= (uint32_t)s->in[s->in_pos++] << s->bit_count;
        s->bit_count += 8;
    }
    s->bit_buffer = value >> need;
    s->bit_count -= need;
    return (int)(value & ((1u << need) - 1));
}

static int stored(State* s) {
    s->bit_buffer = 0;
    s->bit_count = 0;
    if (s->in_pos + 4 > s->in_size) return -1;
    unsigned length = s->in[s->in_pos] | (s->in[s->in_pos + 1] << 8);
    unsigned check = s->in[s->in_pos + 2] | (s->in[s->in_pos + 3] << 8);
    s->in_pos += 4;
    if (length != (~check & 0xffff)) return -2;
    if (s->in_pos + length > s->in_size) return -1;
    if (s->out_pos + length > s->out_capacity) return -3;
    memcpy(s->out + s->out_pos, s->in + s->in_pos, length);
    s->in_pos += length;
    s->out_pos += length;
    return 0;
}

static int decode(State* s, const Huffman* h) {
    int code = 0, first = 0, index = 0;
    for (int length = 1; length <= MAXBITS; length++) {
        int bit = bits(s, 1);
        if (bit < 0) return -1;
        code |= bit;
        int count = h->count[length];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -10;
}

// Returns 0 for a complete code, > 0 for an incomplete one, < 0 if over-subscribed.
static int construct(Huffman* h, const uint8_t* length, int n) {
    memset(h->count, 0, sizeof(h->count));
    for (int symbol = 0; symbol < n; symbol++) h->count[length[symbol]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;
    }
    uint16_t offsets[MAXBITS + 1];
    offsets[1] = 0;
    for (int len = 1; len < MAXBITS; len++) offsets[len + 1] = offsets[len] + h->count[len];
    for (int symbol = 0; symbol < n; symbol++)
        if (length[symbol] != 0) h->symbol[offsets[length[symbol]]++] = (uint16_t)symbol;
    return left;
}

static int codes(State* s, const Huffman* lencode, const Huffman* distcode) {
    static const uint16_t lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                       35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                     3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129,
                                       193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                       6145, 8193, 12289, 16385, 24577};
    static const uint8_t dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                     7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (;;) {
        int symbol = decode(s, lencode);
        if (symbol < 0) return symbol;
        if (symbol < 256) {
            if (s->out_pos >= s->out_capacity) return -3;
            s->out[s->out_pos++] = (uint8_t)symbol;
        } else if (symbol == 256) {
            return 0;
        } else {
            symbol -= 257;
            if (symbol >= 29) return -11;
            int extra = bits(s, lext[symbol]);
            if (extra < 0) return -1;
            size_t length = lbase[symbol] + (size_t)extra;
            symbol = decode(s, distcode);
            if (symbol < 0) return symbol;
            if (symbol >= 30) return -11;
            extra = bits(s, dext[symbol]);
            if (extra < 0) return -1;
            size_t distance = dbase[symbol] + (size_t)extra;
            if (distance > s->out_pos) return -12;
            if (s->out_pos + length > s->out_capacity) return -3;
            for (size_t i = 0; i < length; i++, s->out_pos++)
                s->out[s->out_pos] = s->out[s->out_pos - distance];
        }
    }
}

static int fixed(State* s) {
    static Huffman lencode, distcode;
    static int built = 0;
    if (!built) {
        uint8_t lengths[FIXLCODES];
        int symbol = 0;
        for (; symbol < 144; symbol++) lengths[symbol] = 8;
        for (; symbol < 256; symbol++) lengths[symbol] = 9;
        for (; symbol < 280; symbol++) lengths[symbol] = 7;
        for (; symbol < FIXLCODES; symbol++) lengths[symbol] = 8;
        construct(&lencode, lengths, FIXLCODES);
        for (symbol = 0; symbol < MAXDCODES; symbol++) lengths[symbol] = 5;
        construct(&distcode, lengths, MAXDCODES);
        built = 1;
    }
    return codes(s, &lencode, &distcode);
}

static int dynamic(State* s) {
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t lengths[MAXLCODES + MAXDCODES];
    Huffman lencode, distcode;
    int nlen = bits(s, 5), ndist = bits(s, 5), ncode = bits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return -1;
    nlen += 257;
    ndist += 1;
    ncode += 4;
    if (nlen > MAXLCODES || ndist > MAXDCODES) return -4;
    int index = 0;
    for (; index < ncode; index++) {
        int value = bits(s, 3);
        if (value < 0) return -1;
        lengths[order[index]] = (uint8_t)value;
    }
    for (; index < 19; index++) lengths[order[index]] = 0;
    if (construct(&lencode, lengths, 19) != 0) return -5;
    index = 0;
    while (index < nlen + ndist) {
        int symbol = decode(s, &lencode);
        if (symbol < 0) return symbol;
        if (symbol < 16) {
            lengths[index++] = (uint8_t)symbol;
        } else {
            int length = 0, repeat;
            if (symbol == 16) {
                if (index == 0) return -6;
                length = lengths[index - 1];
                repeat = bits(s, 2);
                if (repeat < 0) return -1;
                repeat += 3;
            } else if (symbol == 17) {
                repeat = bits(s, 3);
                if (repeat < 0) return -1;
                repeat += 3;
            } else {
                repeat = bits(s, 7);
                if (repeat < 0) return -1;
                repeat += 11;
            }
            if (index + repeat > nlen + ndist) return -6;
            while (repeat--) lengths[index++] = (uint8_t)length;
        }
    }
    if (lengths[256] == 0) return -9;
    // As puff.c: an incomplete code is only allowed when it is a single
    // one-bit code.
    int error = construct(&lencode, lengths, nlen);
    if (error < 0 || (error > 0 && nlen != lencode.count[0] + lencode.count[1])) return -7;
    error = construct(&distcode, lengths + nlen, ndist);
    if (error < 0 || (error > 0 && ndist != distcode.count[0] + distcode.count[1])) return -8;
    return codes(s, &lencode, &distcode);
}

int rawInflate(const uint8_t* source, size_t source_size,
               uint8_t* output, size_t output_capacity, size_t* out_size) {
    State s = {source, source_size, 0, 0, 0, output, output_capacity, 0};
    int last, error;
    do {
        last = bits(&s, 1);
        int type = bits(&s, 2);
        if (last < 0 || type < 0) return -1;
        if (type == 0) error = stored(&s);
        else if (type == 1) error = fixed(&s);
        else if (type == 2) error = dynamic(&s);
        else error = -13;
        if (error != 0) return error;
    } while (!last);
    *out_size = s.out_pos;
    return 0;
}
