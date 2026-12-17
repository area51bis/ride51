/*
 * core/inflate.c - DEFLATE decompression (see inflate.h).
 */
#include "core/inflate.h"

#include "core/checksum.h"

#include <string.h>

/* ---- Bits ----------------------------------------------------------------- */

typedef struct Bits {
    const uint8_t *in, *end;
    uint64_t       buffer;   /* bits not used yet, the first in bit 0 */
    unsigned       count;
    bool           overrun;  /* more bits were taken than the stream has */
} Bits;

/* At least 57 bits in the buffer while the stream lasts. */
static void refill(Bits *b)
{
    while (b->count <= 56 && b->in < b->end) {
        b->buffer |= (uint64_t)*b->in++ << b->count;
        b->count += 8;
    }
}

/* The next `n` bits (n <= 32) without taking them; past the end they read 0. */
static uint32_t peek(Bits *b, unsigned n)
{
    if (b->count < n) {
        refill(b);
    }
    return (uint32_t)(b->buffer & ((1ull << n) - 1u));
}

static void drop(Bits *b, unsigned n)
{
    if (b->count < n) {
        b->overrun = true;
        b->buffer = 0;
        b->count = 0;
        return;
    }
    b->buffer >>= n;
    b->count -= n;
}

static uint32_t take(Bits *b, unsigned n)
{
    uint32_t v = peek(b, n);
    drop(b, n);
    return v;
}

/* ---- Huffman codes --------------------------------------------------------- */

#define MAX_BITS  15
#define FAST_BITS 10
#define MAX_CODES 320   /* 288 literal/length codes, or 30 distances, or 19 */

typedef struct Huffman {
    /* A code of FAST_BITS or fewer, by its first FAST_BITS bits as they
     * come: (symbol << 4) | length; 0 when the code is longer. */
    uint16_t fast[1u << FAST_BITS];
    uint16_t count[MAX_BITS + 1];   /* codes of each length */
    uint16_t symbol[MAX_CODES];     /* by length, then value (canonical order) */
} Huffman;

static uint32_t reverse(uint32_t code, unsigned length)
{
    uint32_t r = 0;
    unsigned i;
    for (i = 0; i < length; i++) {
        r = (r << 1) | (code & 1u);
        code >>= 1;
    }
    return r;
}

/* Builds the code of `n` symbols from their lengths (0: unused). False
 * when the lengths give too many codes; a code that is short of some is
 * kept (the unused ones fail when met), as one distance code may be. */
static bool build(Huffman *h, const uint8_t *lengths, unsigned n)
{
    uint16_t offset[MAX_BITS + 1];
    uint32_t code = 0;
    int left = 1;
    unsigned i, len;
    memset(h->count, 0, sizeof h->count);
    memset(h->fast, 0, sizeof h->fast);
    for (i = 0; i < n; i++) {
        h->count[lengths[i]]++;
    }
    h->count[0] = 0;
    for (len = 1; len <= MAX_BITS; len++) {
        left = left * 2 - h->count[len];
        if (left < 0) {
            return false;
        }
    }
    offset[1] = 0;
    for (len = 1; len < MAX_BITS; len++) {
        offset[len + 1] = (uint16_t)(offset[len] + h->count[len]);
    }
    for (i = 0; i < n; i++) {
        if (lengths[i] != 0) {
            h->symbol[offset[lengths[i]]++] = (uint16_t)i;
        }
    }
    /* the fast table: the canonical codes, reversed as the stream sends them */
    i = 0;
    for (len = 1; len <= FAST_BITS; len++) {
        unsigned k;
        for (k = 0; k < h->count[len]; k++, i++) {
            uint32_t at = reverse(code + k, len);
            for (; at < (1u << FAST_BITS); at += 1u << len) {
                h->fast[at] = (uint16_t)((h->symbol[i] << 4) | len);
            }
        }
        code = (code + h->count[len]) << 1;
    }
    return true;
}

/* The next symbol, or -1 for a code the table does not have. */
static int decode(Bits *b, const Huffman *h)
{
    uint32_t bits = peek(b, MAX_BITS);
    uint16_t f = h->fast[bits & ((1u << FAST_BITS) - 1u)];
    int code = 0, first = 0, index = 0;
    unsigned len;
    if (f != 0) {
        drop(b, f & 15u);
        return f >> 4;
    }
    for (len = 1; len <= MAX_BITS; len++) {   /* canonical, a bit at a time */
        int count = h->count[len];
        code |= (int)((bits >> (len - 1)) & 1u);
        if (code - count < first) {
            drop(b, len);
            return h->symbol[index + (code - first)];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

/* ---- Blocks ----------------------------------------------------------------- */

static const uint16_t LENGTH_BASE[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static const uint8_t LENGTH_EXTRA[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static const uint16_t DISTANCE_BASE[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static const uint8_t DISTANCE_EXTRA[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};
/* The order the lengths of the code-length code come in. */
static const uint8_t CLEN_ORDER[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

typedef struct Inflate {
    Bits     bits;
    uint8_t *out;
    size_t   capacity, at;
    Huffman  lengths, distances;
    CoreError *err;
} Inflate;

static CoreStatus broken(Inflate *s, const char *what)
{
    return core_error_set(s->err, CORE_STATUS_PARSE_ERROR, "broken DEFLATE stream: %s", what);
}

static CoreStatus too_big(Inflate *s)
{
    return core_error_set(s->err, CORE_STATUS_LIMIT_EXCEEDED,
                          "DEFLATE stream: more than the %zu bytes expected", s->capacity);
}

/* A stored block: whole bytes after the header's. */
static CoreStatus stored(Inflate *s)
{
    Bits *b = &s->bits;
    uint32_t len, nlen;
    drop(b, b->count & 7u);
    len = take(b, 16);
    nlen = take(b, 16);
    if (b->overrun || len != (~nlen & 0xFFFFu)) {
        return broken(s, "a stored block's length");
    }
    /* what the buffer holds is whole bytes: give it back to the input */
    b->in -= b->count / 8u;
    b->buffer = 0;
    b->count = 0;
    if ((size_t)(b->end - b->in) < len) {
        return broken(s, "a stored block past the end");
    }
    if (s->capacity - s->at < len) {
        return too_big(s);
    }
    memcpy(s->out + s->at, b->in, len);
    s->at += len;
    b->in += len;
    return CORE_STATUS_OK;
}

/* The symbols of a block with the current codes, to its end (256). */
static CoreStatus codes(Inflate *s)
{
    Bits *b = &s->bits;
    for (;;) {
        int sym = decode(b, &s->lengths);
        if (sym < 256) {
            if (sym < 0) {
                return broken(s, "a literal or length code");
            }
            if (s->at == s->capacity) {
                return b->overrun ? broken(s, "it ends too soon") : too_big(s);
            }
            s->out[s->at++] = (uint8_t)sym;
        } else if (sym == 256) {
            return b->overrun ? broken(s, "it ends too soon") : CORE_STATUS_OK;
        } else {
            size_t len, dist, i;
            const uint8_t *from;
            uint8_t *to;
            sym -= 257;
            if (sym >= 29) {
                return broken(s, "a length code");
            }
            len = LENGTH_BASE[sym] + take(b, LENGTH_EXTRA[sym]);
            sym = decode(b, &s->distances);
            if (sym < 0 || sym >= 30) {
                return broken(s, "a distance code");
            }
            dist = DISTANCE_BASE[sym] + take(b, DISTANCE_EXTRA[sym]);
            if (b->overrun) {
                return broken(s, "it ends too soon");
            }
            if (dist > s->at) {
                return broken(s, "a distance before the start");
            }
            if (s->capacity - s->at < len) {
                return too_big(s);
            }
            to = s->out + s->at;
            from = to - dist;
            for (i = 0; i < len; i++) {   /* overlapping copies repeat, byte by byte */
                to[i] = from[i];
            }
            s->at += len;
        }
    }
}

static CoreStatus fixed(Inflate *s)
{
    uint8_t lengths[288];
    unsigned i;
    for (i = 0; i < 144; i++) {
        lengths[i] = 8;
    }
    for (; i < 256; i++) {
        lengths[i] = 9;
    }
    for (; i < 280; i++) {
        lengths[i] = 7;
    }
    for (; i < 288; i++) {
        lengths[i] = 8;
    }
    build(&s->lengths, lengths, 288);
    memset(lengths, 5, 30);
    build(&s->distances, lengths, 30);
    return codes(s);
}

static CoreStatus dynamic(Inflate *s)
{
    Bits *b = &s->bits;
    uint8_t lengths[288 + 32];
    unsigned nlen = take(b, 5) + 257, ndist = take(b, 5) + 1, ncode = take(b, 4) + 4;
    unsigned i;
    if (nlen > 286 || ndist > 30) {
        return broken(s, "too many codes");
    }
    memset(lengths, 0, 19);
    for (i = 0; i < ncode; i++) {
        lengths[CLEN_ORDER[i]] = (uint8_t)take(b, 3);
    }
    if (!build(&s->lengths, lengths, 19)) {
        return broken(s, "the code lengths' code");
    }
    for (i = 0; i < nlen + ndist;) {
        int sym = decode(b, &s->lengths);
        unsigned repeat;
        uint8_t value = 0;
        if (sym < 0) {
            return broken(s, "a code length");
        }
        if (sym < 16) {
            lengths[i++] = (uint8_t)sym;
            continue;
        }
        if (sym == 16) {
            if (i == 0) {
                return broken(s, "a repeat with nothing before");
            }
            value = lengths[i - 1];
            repeat = 3 + take(b, 2);
        } else if (sym == 17) {
            repeat = 3 + take(b, 3);
        } else {
            repeat = 11 + take(b, 7);
        }
        if (i + repeat > nlen + ndist) {
            return broken(s, "code lengths past their count");
        }
        memset(lengths + i, value, repeat);
        i += repeat;
    }
    if (b->overrun || lengths[256] == 0) {
        return broken(s, "no end-of-block code");
    }
    if (!build(&s->lengths, lengths, nlen) || !build(&s->distances, lengths + nlen, ndist)) {
        return broken(s, "too many codes of a length");
    }
    return codes(s);
}

CoreStatus core_inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t capacity,
                        size_t *out_size, CoreError *err)
{
    Inflate s;
    CoreStatus status = CORE_STATUS_OK;
    bool last = false;
    memset(&s.bits, 0, sizeof s.bits);
    s.bits.in = in;
    s.bits.end = in + in_size;
    s.out = out;
    s.capacity = capacity;
    s.at = 0;
    s.err = err;
    while (!last && status == CORE_STATUS_OK) {
        unsigned type;
        last = take(&s.bits, 1) != 0;
        type = take(&s.bits, 2);
        if (s.bits.overrun) {
            status = broken(&s, "it ends too soon");
            break;
        }
        switch (type) {
        case 0: status = stored(&s); break;
        case 1: status = fixed(&s); break;
        case 2: status = dynamic(&s); break;
        default: status = broken(&s, "a block of type 3"); break;
        }
    }
    *out_size = s.at;
    return status;
}

/* ---- zlib (RFC 1950) ------------------------------------------------------- */

#define ZLIB_HEADER  2u
#define ZLIB_TRAILER 4u
#define ADLER_BASE   65521u
#define ADLER_BLOCK  5552u   /* bytes summed before b can overflow 32 bits */

static uint32_t adler32(const uint8_t *data, size_t size)
{
    uint32_t a = 1, b = 0;
    while (size > 0) {
        size_t n = size < ADLER_BLOCK ? size : ADLER_BLOCK, i;
        for (i = 0; i < n; i++) {
            a += data[i];
            b += a;
        }
        a %= ADLER_BASE;
        b %= ADLER_BASE;
        data += n;
        size -= n;
    }
    return (b << 16) | a;
}

CoreStatus core_zlib_inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t capacity,
                             size_t *out_size, CoreError *err)
{
    CoreStatus status;
    const uint8_t *trailer;
    *out_size = 0;
    if (in_size < ZLIB_HEADER + ZLIB_TRAILER || (in[0] & 0x0Fu) != 8u ||
        ((unsigned)in[0] << 8 | in[1]) % 31u != 0 || (in[1] & 0x20u) != 0) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "not a zlib stream of DEFLATE data without a dictionary");
    }
    status = core_inflate(in + ZLIB_HEADER, in_size - ZLIB_HEADER - ZLIB_TRAILER, out, capacity,
                          out_size, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    trailer = in + in_size - ZLIB_TRAILER;
    if (adler32(out, *out_size) != ((uint32_t)trailer[0] << 24 | (uint32_t)trailer[1] << 16 |
                                    (uint32_t)trailer[2] << 8 | trailer[3])) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "the zlib stream's Adler-32 does not match its data");
    }
    return CORE_STATUS_OK;
}

/* ---- gzip (RFC 1952) ------------------------------------------------------- */

#define GZIP_HEADER  10u
#define GZIP_TRAILER 8u
#define GZIP_FHCRC    0x02u
#define GZIP_FEXTRA   0x04u
#define GZIP_FNAME    0x08u
#define GZIP_FCOMMENT 0x10u

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* The end of a NUL-terminated field from `at`, past its NUL; 0 if none. */
static size_t past_string(const uint8_t *in, size_t at, size_t end)
{
    while (at < end && in[at] != 0) {
        at++;
    }
    return at < end ? at + 1u : 0;
}

size_t core_gzip_size(const uint8_t *in, size_t in_size)
{
    if (in_size < GZIP_HEADER + GZIP_TRAILER) {
        return 0;
    }
    return le32(in + in_size - 4u);
}

CoreStatus core_gzip_inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t capacity,
                             size_t *out_size, CoreError *err)
{
    CoreStatus status;
    size_t at = GZIP_HEADER, end = in_size - GZIP_TRAILER;
    unsigned flags;
    *out_size = 0;
    if (in_size < GZIP_HEADER + GZIP_TRAILER || in[0] != 0x1Fu || in[1] != 0x8Bu ||
        in[2] != 8u) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not a gzip stream of DEFLATE data");
    }
    flags = in[3];
    if (flags & GZIP_FEXTRA) {
        at = at + 2u <= end ? at + 2u + (in[at] | (size_t)in[at + 1u] << 8) : end + 1u;
    }
    if ((flags & GZIP_FNAME) && at <= end) {
        at = past_string(in, at, end);
    }
    if ((flags & GZIP_FCOMMENT) && at != 0 && at <= end) {
        at = past_string(in, at, end);
    }
    if (flags & GZIP_FHCRC) {
        at += 2u;
    }
    if (at == 0 || at > end) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a gzip header past its data");
    }
    status = core_inflate(in + at, end - at, out, capacity, out_size, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    if (core_crc32(0, out, *out_size) != le32(in + end) ||
        (uint32_t)*out_size != le32(in + end + 4u)) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "the gzip stream's CRC-32 or size does not match its data");
    }
    return CORE_STATUS_OK;
}
