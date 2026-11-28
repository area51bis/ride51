/*
 * core/deflate.c - DEFLATE compression and zlib streams (see deflate.h).
 */
#include "core/deflate.h"

#include "core/alloc.h"
#include "core/checksum.h"

#include <string.h>

#define WINDOW     32768u
#define MIN_MATCH  3u
#define MAX_MATCH  258u
#define HASH_BITS  15u
#define MAX_CHAIN  64u
#define NO_POS     (-1)

/* ---- Bits, least significant first ------------------------------------------- */

typedef struct Bits {
    CoreStrBuf *out;
    uint32_t    buffer;
    unsigned    count;
} Bits;

static void put_bits(Bits *b, uint32_t value, unsigned n)
{
    b->buffer |= value << b->count;
    b->count += n;
    while (b->count >= 8) {
        core_strbuf_append_char(b->out, (char)(b->buffer & 0xFF));
        b->buffer >>= 8;
        b->count -= 8;
    }
}

static void flush_bits(Bits *b)
{
    if (b->count > 0) {
        core_strbuf_append_char(b->out, (char)(b->buffer & 0xFF));
    }
    b->buffer = 0;
    b->count = 0;
}

/* A Huffman code (written most significant bit first) of `n` bits. */
static void put_code(Bits *b, uint32_t code, unsigned n)
{
    uint32_t reversed = 0;
    unsigned i;
    for (i = 0; i < n; i++) {
        reversed = reversed << 1 | ((code >> i) & 1u);
    }
    put_bits(b, reversed, n);
}

/* ---- The fixed codes (RFC 1951 3.2.6) ------------------------------------------ */

static void put_literal(Bits *b, unsigned symbol)
{
    if (symbol < 144) {
        put_code(b, 0x30u + symbol, 8);
    } else if (symbol < 256) {
        put_code(b, 0x190u + symbol - 144, 9);
    } else if (symbol < 280) {
        put_code(b, symbol - 256, 7);
    } else {
        put_code(b, 0xC0u + symbol - 280, 8);
    }
}

static const uint16_t LENGTH_BASE[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
};
static const uint8_t LENGTH_EXTRA[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0,
};
static const uint16_t DISTANCE_BASE[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
};
static const uint8_t DISTANCE_EXTRA[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};

static void put_match(Bits *b, unsigned length, unsigned distance)
{
    unsigned i = 28;
    while (LENGTH_BASE[i] > length) {
        i--;
    }
    put_literal(b, 257 + i);
    put_bits(b, length - LENGTH_BASE[i], LENGTH_EXTRA[i]);
    i = 29;
    while (DISTANCE_BASE[i] > distance) {
        i--;
    }
    put_code(b, i, 5);
    put_bits(b, distance - DISTANCE_BASE[i], DISTANCE_EXTRA[i]);
}

/* ---- LZ77 ---------------------------------------------------------------------- */

static unsigned hash3(const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    return (v * 2654435761u) >> (32 - HASH_BITS);
}

/* The longest earlier match of `in + at` within the window, through the chain. */
static unsigned longest(const uint8_t *in, size_t size, size_t at, const int32_t *head,
                        const int32_t *prev, unsigned *distance)
{
    size_t   limit = size - at < MAX_MATCH ? size - at : MAX_MATCH;
    int32_t  candidate = head[hash3(in + at)];
    unsigned best = 0, chain = 0;
    while (candidate != NO_POS && at - (size_t)candidate <= WINDOW && chain++ < MAX_CHAIN) {
        const uint8_t *a = in + candidate, *b = in + at;
        size_t n = 0;
        if (a[best] == b[best]) {   /* only one that could be longer */
            while (n < limit && a[n] == b[n]) {
                n++;
            }
            if (n > best) {
                best = (unsigned)n;
                *distance = (unsigned)(at - (size_t)candidate);
                if (n == limit) {
                    break;
                }
            }
        }
        candidate = prev[candidate];
    }
    return best >= MIN_MATCH ? best : 0;
}

static void insert(const uint8_t *in, size_t size, size_t at, int32_t *head, int32_t *prev)
{
    if (at + MIN_MATCH <= size) {
        unsigned h = hash3(in + at);
        prev[at] = head[h];
        head[h] = (int32_t)at;
    }
}

/* One block with the fixed codes. */
static void fixed_block(const uint8_t *in, size_t size, CoreStrBuf *out)
{
    int32_t *head = (int32_t *)core_alloc((size_t)(1u << HASH_BITS) * sizeof(int32_t));
    int32_t *prev = (int32_t *)core_alloc((size > 0 ? size : 1) * sizeof(int32_t));
    Bits     b = { out, 0, 0 };
    size_t   at = 0;
    size_t   i;
    for (i = 0; i < (1u << HASH_BITS); i++) {
        head[i] = NO_POS;
    }
    put_bits(&b, 1, 1);   /* the last block */
    put_bits(&b, 1, 2);   /* fixed codes */
    while (at < size) {
        unsigned distance = 0;
        unsigned length = at + MIN_MATCH <= size ? longest(in, size, at, head, prev, &distance)
                                                 : 0;
        if (length > 0) {
            put_match(&b, length, distance);
            for (i = 0; i < length; i++) {
                insert(in, size, at + i, head, prev);
            }
            at += length;
        } else {
            put_literal(&b, in[at]);
            insert(in, size, at, head, prev);
            at++;
        }
    }
    put_literal(&b, 256);
    flush_bits(&b);
    core_free(head);
    core_free(prev);
}

/* Stored blocks of at most 65535 bytes. */
static void stored_blocks(const uint8_t *in, size_t size, CoreStrBuf *out)
{
    size_t at = 0;
    do {
        size_t n = size - at < 0xFFFFu ? size - at : 0xFFFFu;
        uint8_t header[5];
        header[0] = at + n == size ? 1 : 0;   /* BFINAL, BTYPE 00 */
        header[1] = (uint8_t)n;
        header[2] = (uint8_t)(n >> 8);
        header[3] = (uint8_t)~n;
        header[4] = (uint8_t)(~n >> 8);
        core_strbuf_append(out, (const char *)header, sizeof(header));
        core_strbuf_append(out, (const char *)in + at, n);
        at += n;
    } while (at < size);
}

void core_deflate(const uint8_t *in, size_t size, CoreStrBuf *out)
{
    size_t start = out->len;
    size_t stored = size + 5 * (size / 0xFFFFu + 1);
    fixed_block(in, size, out);
    if (out->len - start > stored) {   /* incompressible: stored is smaller */
        core_strbuf_truncate(out, start);
        stored_blocks(in, size, out);
    }
}

void core_zlib_compress(const uint8_t *in, size_t size, CoreStrBuf *out)
{
    uint32_t adler = core_adler32(1, in, size);
    uint8_t  tail[4];
    core_strbuf_append(out, "\x78\x01", 2);   /* deflate, 32 KB window, (78h*256+01h) % 31 == 0 */
    core_deflate(in, size, out);
    tail[0] = (uint8_t)(adler >> 24);
    tail[1] = (uint8_t)(adler >> 16);
    tail[2] = (uint8_t)(adler >> 8);
    tail[3] = (uint8_t)adler;
    core_strbuf_append(out, (const char *)tail, sizeof(tail));
}
