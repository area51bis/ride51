/*
 * core/xz.c - xz streams and LZMA2 (see xz.h).
 *
 * Three layers: the container (stream header, blocks, index, footer) as
 * a state machine fed a byte range at a time; LZMA2's chunks inside a
 * block; the LZMA decoder of a chunk. An LZMA chunk is gathered whole
 * (at most 64 KB) before it is decoded, so the range decoder never runs
 * out of input in the middle of a symbol; its output can stop at any
 * symbol (a match still to copy is kept), so the caller's output may be
 * as small as it likes. Decoded bytes go into the dictionary, a ring as
 * large as the stream asks, and are copied out from there.
 */
#include "core/xz.h"

#include "core/alloc.h"
#include "core/checksum.h"

#include <string.h>

/* ---- The dictionary ---------------------------------------------------------------- */

typedef struct Dict {
    uint8_t *buf;
    size_t   size;              /* the ring's size: the dictionary's */
    size_t   alloc;             /* bytes allocated for buf */
    size_t   pos;               /* next byte written */
    size_t   start;             /* first byte not yet copied out */
    size_t   full;              /* bytes of the ring holding data */
    size_t   limit;             /* where this run must stop */
} Dict;

static void dict_reset(Dict *d)
{
    d->pos = 0;
    d->start = 0;
    d->full = 0;
    d->limit = 0;
}

/* At most `room` bytes from here, never past the ring's end. */
static void dict_limit(Dict *d, size_t room)
{
    d->limit = d->size - d->pos <= room ? d->size : d->pos + room;
}

/* The byte `dist` + 1 back (0 before anything was written). */
CORE_FORCE_INLINE uint32_t dict_get(const Dict *d, uint32_t dist)
{
    size_t at = d->pos - dist - 1;
    if (dist >= d->pos) {
        at += d->size;
    }
    return d->full > 0 ? d->buf[at] : 0u;
}

CORE_FORCE_INLINE void dict_put(Dict *d, uint8_t byte)
{
    d->buf[d->pos++] = byte;
    if (d->full < d->pos) {
        d->full = d->pos;
    }
}

/* Copies as much of a match of *len bytes at `dist` + 1 back as fits;
 * *len keeps what is left. False if the distance is past the data. */
CORE_FORCE_INLINE bool dict_repeat(Dict *d, uint32_t *len, uint32_t dist)
{
    size_t back, left;
    if (dist >= d->full) {
        return false;
    }
    left = d->limit - d->pos < *len ? d->limit - d->pos : *len;
    *len -= (uint32_t)left;
    back = d->pos - dist - 1;
    if (dist >= d->pos) {
        back += d->size;
    }
    if (back + left <= d->size) {
        /* the source does not wrap: forwards a byte at a time, which also
         * repeats what this copy writes when the distance is shorter */
        uint8_t *dst = d->buf + d->pos;
        const uint8_t *src = d->buf + back;
        size_t i;
        for (i = 0; i < left; i++) {
            dst[i] = src[i];
        }
        d->pos += left;
    } else {
        while (left-- > 0) {
            d->buf[d->pos++] = d->buf[back++];
            if (back == d->size) {
                back = 0;
            }
        }
    }
    if (d->full < d->pos) {
        d->full = d->pos;
    }
    return true;
}

/* ---- The range decoder --------------------------------------------------------------- */

#define RC_TOP          (1u << 24)
#define RC_MODEL_BITS   11
#define RC_MODEL_TOTAL  (1u << RC_MODEL_BITS)
#define RC_MOVE_BITS    5
#define RC_INIT_BYTES   5
/* An LZMA symbol reads at most 21 bytes; past the chunk's end the decoder
 * reads zeros from this padding until the loop sees it went too far. */
#define RC_PADDING      32

typedef uint16_t Prob;

typedef struct Rc {
    uint32_t       range;
    uint32_t       code;
    const uint8_t *in;
    size_t         pos;
    size_t         size;
} Rc;

CORE_FORCE_INLINE void rc_normalize(Rc *rc)
{
    if (rc->range < RC_TOP) {
        rc->range <<= 8;
        rc->code = (rc->code << 8) | rc->in[rc->pos++];
    }
}

CORE_FORCE_INLINE uint32_t rc_bit(Rc *rc, Prob *prob)
{
    uint32_t bound;
    rc_normalize(rc);
    bound = (rc->range >> RC_MODEL_BITS) * *prob;
    if (rc->code < bound) {
        rc->range = bound;
        *prob = (Prob)(*prob + ((RC_MODEL_TOTAL - *prob) >> RC_MOVE_BITS));
        return 0;
    }
    rc->range -= bound;
    rc->code -= bound;
    *prob = (Prob)(*prob - (*prob >> RC_MOVE_BITS));
    return 1;
}

/* A symbol of a bit tree of `limit` leaves, from 0. */
CORE_FORCE_INLINE uint32_t rc_bittree(Rc *rc, Prob *probs, uint32_t limit)
{
    uint32_t symbol = 1;
    do {
        symbol = (symbol << 1) + rc_bit(rc, &probs[symbol]);
    } while (symbol < limit);
    return symbol - limit;
}

/* `bits` bits of a reversed bit tree added to *dest from its lowest. */
CORE_FORCE_INLINE void rc_bittree_reverse(Rc *rc, Prob *probs, uint32_t *dest, uint32_t bits)
{
    uint32_t symbol = 1, i = 0;
    do {
        uint32_t bit = rc_bit(rc, &probs[symbol]);
        symbol = (symbol << 1) + bit;
        *dest += bit << i;
    } while (++i < bits);
}

/* `count` bits of equal probability shifted into *dest. */
CORE_FORCE_INLINE void rc_direct(Rc *rc, uint32_t *dest, uint32_t count)
{
    do {
        uint32_t mask;
        rc_normalize(rc);
        rc->range >>= 1;
        rc->code -= rc->range;
        mask = 0u - (rc->code >> 31);
        rc->code += rc->range & mask;
        *dest = (*dest << 1) + (mask + 1);
    } while (--count > 0);
}

/* ---- LZMA ----------------------------------------------------------------------------- */

enum {
    STATES = 12,
    LIT_STATES = 7,           /* states after a literal */
    POS_STATES_MAX = 16,
    MATCH_LEN_MIN = 2,
    LEN_LOW = 8,
    LEN_MID = 8,
    LEN_HIGH = 256,
    DIST_STATES = 4,
    DIST_SLOTS = 64,
    DIST_MODEL_START = 4,
    DIST_MODEL_END = 14,
    FULL_DISTANCES = 128,
    ALIGN_BITS = 4,
    LITERAL_CODERS_MAX = 16,  /* lc + lp <= 4 in LZMA2 */
    LITERAL_SIZE = 0x300
};

typedef struct LenProbs {
    Prob choice;
    Prob choice2;
    Prob low[POS_STATES_MAX][LEN_LOW];
    Prob mid[POS_STATES_MAX][LEN_MID];
    Prob high[LEN_HIGH];
} LenProbs;

/* Only Prob members, so it can be reset as one array. */
typedef struct LzmaProbs {
    Prob     is_match[STATES][POS_STATES_MAX];
    Prob     is_rep[STATES];
    Prob     is_rep0[STATES];
    Prob     is_rep1[STATES];
    Prob     is_rep2[STATES];
    Prob     is_rep0_long[STATES][POS_STATES_MAX];
    Prob     dist_slot[DIST_STATES][DIST_SLOTS];
    Prob     dist_special[FULL_DISTANCES - DIST_MODEL_END];
    Prob     dist_align[1 << ALIGN_BITS];
    LenProbs match_len;
    LenProbs rep_len;
    Prob     literal[LITERAL_CODERS_MAX][LITERAL_SIZE];
} LzmaProbs;

/* What changes symbol by symbol, kept in locals while a chunk is decoded. */
typedef struct LzmaRegs {
    uint32_t state;
    uint32_t rep0, rep1, rep2, rep3;
    uint32_t len;               /* of a match still to copy */
} LzmaRegs;

typedef struct Lzma {
    LzmaRegs  r;
    uint32_t  lc;
    uint32_t  lp_mask;
    uint32_t  pb_mask;
    LzmaProbs p;
} Lzma;

static void lzma_reset(Lzma *s)
{
    Prob *p = (Prob *)&s->p;
    size_t i, n = sizeof s->p / sizeof(Prob);
    for (i = 0; i < n; i++) {
        p[i] = RC_MODEL_TOTAL / 2;
    }
    memset(&s->r, 0, sizeof s->r);
}

CORE_FORCE_INLINE uint32_t lzma_len(Rc *rc, LenProbs *l, uint32_t pos_state)
{
    if (!rc_bit(rc, &l->choice)) {
        return rc_bittree(rc, l->low[pos_state], LEN_LOW) + MATCH_LEN_MIN;
    }
    if (!rc_bit(rc, &l->choice2)) {
        return rc_bittree(rc, l->mid[pos_state], LEN_MID) + MATCH_LEN_MIN + LEN_LOW;
    }
    return rc_bittree(rc, l->high, LEN_HIGH) + MATCH_LEN_MIN + LEN_LOW + LEN_MID;
}

CORE_FORCE_INLINE void lzma_literal(Lzma *s, LzmaRegs *r, Rc *rc, Dict *d)
{
    uint32_t prev = dict_get(d, 0);
    Prob *probs = s->p.literal[(((uint32_t)d->pos & s->lp_mask) << s->lc) + (prev >> (8 - s->lc))];
    uint32_t symbol;
    if (r->state < LIT_STATES) {
        symbol = rc_bittree(rc, probs, 0x100);
    } else {
        /* the byte at rep0 steers the probabilities while they agree */
        uint32_t match_byte = dict_get(d, r->rep0) << 1;
        uint32_t offset = 0x100;
        symbol = 1;
        do {
            uint32_t match_bit = match_byte & offset;
            match_byte <<= 1;
            if (rc_bit(rc, &probs[offset + match_bit + symbol])) {
                symbol = (symbol << 1) + 1;
                offset = match_bit;
            } else {
                symbol <<= 1;
                offset ^= match_bit;
            }
        } while (symbol < 0x100);
        symbol -= 0x100;
    }
    dict_put(d, (uint8_t)symbol);
    r->state = r->state <= 3 ? 0 : r->state <= 9 ? r->state - 3 : r->state - 6;
}

CORE_FORCE_INLINE void lzma_match(Lzma *s, LzmaRegs *r, Rc *rc, uint32_t pos_state)
{
    uint32_t slot, len;
    r->state = r->state < LIT_STATES ? 7 : 10;
    r->rep3 = r->rep2;
    r->rep2 = r->rep1;
    r->rep1 = r->rep0;
    len = lzma_len(rc, &s->p.match_len, pos_state);
    r->len = len;
    slot = rc_bittree(rc, s->p.dist_slot[len < DIST_STATES + MATCH_LEN_MIN
                                             ? len - MATCH_LEN_MIN
                                             : DIST_STATES - 1],
                      DIST_SLOTS);
    if (slot < DIST_MODEL_START) {
        r->rep0 = slot;
    } else {
        uint32_t bits = (slot >> 1) - 1;
        r->rep0 = 2 + (slot & 1u);
        if (slot < DIST_MODEL_END) {
            r->rep0 <<= bits;
            rc_bittree_reverse(rc, s->p.dist_special + r->rep0 - slot - 1, &r->rep0, bits);
        } else {
            rc_direct(rc, &r->rep0, bits - ALIGN_BITS);
            r->rep0 <<= ALIGN_BITS;
            rc_bittree_reverse(rc, s->p.dist_align, &r->rep0, ALIGN_BITS);
        }
    }
}

CORE_FORCE_INLINE void lzma_rep_match(Lzma *s, LzmaRegs *r, Rc *rc, uint32_t pos_state)
{
    if (!rc_bit(rc, &s->p.is_rep0[r->state])) {
        if (!rc_bit(rc, &s->p.is_rep0_long[r->state][pos_state])) {
            r->state = r->state < LIT_STATES ? 9 : 11;  /* a short rep: one byte */
            r->len = 1;
            return;
        }
    } else {
        uint32_t dist;
        if (!rc_bit(rc, &s->p.is_rep1[r->state])) {
            dist = r->rep1;
        } else {
            if (!rc_bit(rc, &s->p.is_rep2[r->state])) {
                dist = r->rep2;
            } else {
                dist = r->rep3;
                r->rep3 = r->rep2;
            }
            r->rep2 = r->rep1;
        }
        r->rep1 = r->rep0;
        r->rep0 = dist;
    }
    r->state = r->state < LIT_STATES ? 8 : 11;
    r->len = lzma_len(rc, &s->p.rep_len, pos_state);
}

/* Decodes until the dictionary's limit or the chunk's input is gone.
 * False on a distance past the data or input read past the chunk. */
static bool lzma_run(Lzma *s, Rc *rc_state, Dict *d_state)
{
    /* the range decoder and the dictionary's positions as locals: bytes
     * stored into the dictionary could otherwise alias them, and every
     * store would send them back to memory */
    Rc rc_local = *rc_state;
    Dict d_local = *d_state;
    LzmaRegs r_local = s->r;
    Rc *rc = &rc_local;
    Dict *d = &d_local;
    LzmaRegs *r = &r_local;
    bool ok = true;
    if (r->len > 0 && d->pos < d->limit && !dict_repeat(d, &r->len, r->rep0)) {
        return false;
    }
    while (d->pos < d->limit && rc->pos <= rc->size) {
        uint32_t pos_state = (uint32_t)d->pos & s->pb_mask;
        if (!rc_bit(rc, &s->p.is_match[r->state][pos_state])) {
            lzma_literal(s, r, rc, d);
            continue;
        }
        if (rc_bit(rc, &s->p.is_rep[r->state])) {
            lzma_rep_match(s, r, rc, pos_state);
        } else {
            lzma_match(s, r, rc, pos_state);
        }
        if (!dict_repeat(d, &r->len, r->rep0)) {
            ok = false;
            break;
        }
    }
    rc_normalize(rc);
    *rc_state = rc_local;
    *d_state = d_local;
    s->r = r_local;
    return ok && rc->pos <= rc->size;
}

/* ---- The decoder's state ------------------------------------------------------------- */

typedef enum Seq {
    SEQ_STREAM_HEADER,
    SEQ_BLOCK_START,
    SEQ_BLOCK_HEADER,
    SEQ_LZMA2_CONTROL,
    SEQ_LZMA2_HEADER,
    SEQ_LZMA2_COPY,
    SEQ_LZMA2_GATHER,
    SEQ_LZMA2_RUN,
    SEQ_BLOCK_PADDING,
    SEQ_BLOCK_CHECK,
    SEQ_INDEX_COUNT,
    SEQ_INDEX_UNPADDED,
    SEQ_INDEX_UNCOMPRESSED,
    SEQ_INDEX_PADDING,
    SEQ_INDEX_CRC,
    SEQ_STREAM_FOOTER,
    SEQ_STREAM_PADDING,
    SEQ_ERROR
} Seq;

enum {
    CHECK_NONE = 0,
    CHECK_CRC32 = 1,
    CHECK_CRC64 = 4,
    CHECK_SHA256 = 10,
    CHUNK_MAX = 1 << 16,
    HEADER_MAX = 1024
};

/* What the blocks say and what the index says, compared at its end. */
typedef struct Tally {
    uint64_t count;
    uint64_t unpadded;
    uint64_t uncompressed;
    uint32_t crc;               /* of every (unpadded, uncompressed) pair */
} Tally;

struct CoreXz {
    Seq      seq;
    size_t   dict_max;
    CoreError error;            /* repeated after the first */

    uint8_t  tmp[HEADER_MAX];   /* headers gathered here */
    size_t   tmp_len;
    size_t   tmp_need;

    /* the stream */
    uint8_t  flags[2];          /* its stream flags */
    uint32_t check;             /* check type */
    size_t   check_size;
    bool     seen_stream;
    uint64_t padding;           /* stream padding so far */
    Tally    blocks;
    Tally    index;
    uint64_t index_size;        /* bytes of the index so far */
    uint32_t index_crc;
    uint64_t vli;               /* a number of the index being read */
    unsigned vli_shift;
    uint64_t records;           /* records of the index still to come */
    uint64_t record_unpadded;   /* of the record being read */

    /* the block */
    uint32_t header_size;
    uint64_t want_compressed;   /* UINT64_MAX when not said */
    uint64_t want_uncompressed;
    uint64_t compressed;        /* bytes of LZMA2 data so far */
    uint64_t uncompressed;
    uint32_t dict_size;
    union {
        uint32_t   crc32;
        uint64_t   crc64;
        CoreSha256 sha;
    } sum;

    /* LZMA2 */
    bool     need_dict_reset;
    bool     need_props;
    uint32_t chunk_uncompressed;  /* still to come out of this chunk */
    uint32_t chunk_compressed;
    uint8_t  control;
    uint8_t *chunk;             /* CHUNK_MAX + RC_PADDING */
    size_t   chunk_len;

    Dict     dict;
    Rc       rc;
    Lzma     lzma;
};

static CoreStatus fail(CoreXz *x, CoreError *err, CoreStatus code, const char *what)
{
    x->seq = SEQ_ERROR;
    core_error_set(&x->error, code, "xz: %s", what);
    if (err) {
        *err = x->error;
    }
    return code;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static size_t check_size_of(uint32_t type)
{
    static const uint8_t SIZES[16] = { 0, 4, 4, 4, 8, 8, 8, 16, 16, 16, 32, 32, 32, 64, 64, 64 };
    return SIZES[type & 15u];
}

static void tally_add(Tally *t, uint64_t unpadded, uint64_t uncompressed)
{
    uint8_t pair[16];
    unsigned i;
    for (i = 0; i < 8; i++) {
        pair[i] = (uint8_t)(unpadded >> (8 * i));
        pair[8 + i] = (uint8_t)(uncompressed >> (8 * i));
    }
    t->count++;
    t->unpadded += unpadded;
    t->uncompressed += uncompressed;
    t->crc = core_crc32(t->crc, pair, sizeof pair);
}

/* Gathers bytes into tmp until it holds tmp_need; true when it does. */
static bool gather(CoreXz *x, const uint8_t *in, size_t in_size, size_t *in_pos)
{
    size_t take = x->tmp_need - x->tmp_len;
    if (take > in_size - *in_pos) {
        take = in_size - *in_pos;
    }
    memcpy(x->tmp + x->tmp_len, in + *in_pos, take);
    x->tmp_len += take;
    *in_pos += take;
    return x->tmp_len == x->tmp_need;
}

static void expect(CoreXz *x, Seq seq, size_t need)
{
    x->seq = seq;
    x->tmp_len = 0;
    x->tmp_need = need;
}

/* A variable-length number of a header: false if it is broken. */
static bool vli_read(const uint8_t *p, size_t size, size_t *pos, uint64_t *out)
{
    unsigned shift = 0;
    *out = 0;
    while (*pos < size && shift < 63) {
        uint8_t b = p[(*pos)++];
        *out |= (uint64_t)(b & 0x7Fu) << shift;
        if (!(b & 0x80u)) {
            return b != 0 || shift == 0;
        }
        shift += 7;
    }
    return false;
}

/* The block's check, updated with output made. */
static void sum_update(CoreXz *x, const uint8_t *data, size_t size)
{
    if (x->check == CHECK_CRC32) {
        x->sum.crc32 = core_crc32(x->sum.crc32, data, size);
    } else if (x->check == CHECK_CRC64) {
        x->sum.crc64 = core_crc64(x->sum.crc64, data, size);
    } else if (x->check == CHECK_SHA256) {
        core_sha256_update(&x->sum.sha, data, size);
    }
}

static bool sum_matches(CoreXz *x, const uint8_t *stored)
{
    uint8_t digest[CORE_SHA256_SIZE];
    unsigned i;
    switch (x->check) {
    case CHECK_CRC32:
        return le32(stored) == x->sum.crc32;
    case CHECK_CRC64:
        for (i = 0; i < 8; i++) {
            if (stored[i] != (uint8_t)(x->sum.crc64 >> (8 * i))) {
                return false;
            }
        }
        return true;
    case CHECK_SHA256:
        core_sha256_final(&x->sum.sha, digest);
        return memcmp(stored, digest, CORE_SHA256_SIZE) == 0;
    default:
        return true;
    }
}

/* Copies what the dictionary made into the output. */
static void flush(CoreXz *x, uint8_t *out, size_t *out_pos)
{
    Dict *d = &x->dict;
    size_t n = d->pos - d->start;
    memcpy(out + *out_pos, d->buf + d->start, n);
    sum_update(x, d->buf + d->start, n);
    *out_pos += n;
    x->uncompressed += n;
    if (d->pos == d->size) {
        d->pos = 0;
    }
    d->start = d->pos;
}

/* ---- Headers ----------------------------------------------------------------------------- */

static CoreStatus stream_header(CoreXz *x, CoreError *err)
{
    static const uint8_t MAGIC[6] = { 0xFD, '7', 'z', 'X', 'Z', 0x00 };
    const uint8_t *h = x->tmp;
    if (memcmp(h, MAGIC, 6) != 0) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "not an xz stream");
    }
    if (core_crc32(0, h + 6, 2) != le32(h + 8)) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged stream header");
    }
    if (h[6] != 0 || (h[7] & 0xF0u) != 0) {
        return fail(x, err, CORE_STATUS_UNSUPPORTED, "unknown stream flags");
    }
    x->check = h[7];
    if (x->check != CHECK_NONE && x->check != CHECK_CRC32 && x->check != CHECK_CRC64 &&
        x->check != CHECK_SHA256) {
        return fail(x, err, CORE_STATUS_UNSUPPORTED, "unknown check type");
    }
    x->flags[0] = h[6];
    x->flags[1] = h[7];
    x->check_size = check_size_of(x->check);
    x->seen_stream = true;
    memset(&x->blocks, 0, sizeof x->blocks);
    memset(&x->index, 0, sizeof x->index);
    x->seq = SEQ_BLOCK_START;
    return CORE_STATUS_OK;
}

static CoreStatus block_header(CoreXz *x, CoreError *err)
{
    const uint8_t *h = x->tmp;
    size_t size = x->header_size, pos = 2;
    uint64_t id, props_size;
    uint8_t flags = h[1];
    uint32_t bits;
    if (core_crc32(0, h, size - 4) != le32(h + size - 4)) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged block header");
    }
    if (flags & 0x3Cu) {
        return fail(x, err, CORE_STATUS_UNSUPPORTED, "unknown block flags");
    }
    x->want_compressed = UINT64_MAX;
    x->want_uncompressed = UINT64_MAX;
    if ((flags & 0x40u) &&
        (!vli_read(h, size - 4, &pos, &x->want_compressed) || x->want_compressed == 0)) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged block header");
    }
    if ((flags & 0x80u) && !vli_read(h, size - 4, &pos, &x->want_uncompressed)) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged block header");
    }
    if ((flags & 3u) != 0) {
        return fail(x, err, CORE_STATUS_UNSUPPORTED, "filters other than LZMA2 alone");
    }
    if (!vli_read(h, size - 4, &pos, &id) || !vli_read(h, size - 4, &pos, &props_size)) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged block header");
    }
    if (id != 0x21) {
        return fail(x, err, CORE_STATUS_UNSUPPORTED, "filters other than LZMA2 alone");
    }
    if (props_size != 1 || pos >= size - 4) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA2 properties");
    }
    bits = h[pos++];
    if (bits > 40) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA2 properties");
    }
    for (; pos < size - 4; pos++) {
        if (h[pos] != 0) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged block header");
        }
    }
    x->dict_size = bits == 40 ? 0xFFFFFFFFu : (2u | (bits & 1u)) << (bits / 2 + 11);
    if (x->dict_size > x->dict_max) {
        return fail(x, err, CORE_STATUS_LIMIT_EXCEEDED, "dictionary larger than allowed");
    }
    if (x->dict.alloc < x->dict_size) {
        core_free(x->dict.buf);
        x->dict.alloc = 0;
        x->dict.buf = (uint8_t *)core_try_alloc(x->dict_size);
        if (x->dict.buf == NULL) {
            return fail(x, err, CORE_STATUS_OUT_OF_MEMORY, "no memory for the dictionary");
        }
        x->dict.alloc = x->dict_size;
    }
    x->dict.size = x->dict_size;
    dict_reset(&x->dict);
    x->compressed = 0;
    x->uncompressed = 0;
    x->need_dict_reset = true;
    x->need_props = true;
    if (x->check == CHECK_CRC32) {
        x->sum.crc32 = 0;
    } else if (x->check == CHECK_CRC64) {
        x->sum.crc64 = 0;
    } else if (x->check == CHECK_SHA256) {
        core_sha256_init(&x->sum.sha);
    }
    x->seq = SEQ_LZMA2_CONTROL;
    return CORE_STATUS_OK;
}

/* A chunk's control byte: which header follows, what it resets. */
static CoreStatus lzma2_control(CoreXz *x, uint8_t c, CoreError *err)
{
    x->control = c;
    if (c == 0x00) {
        /* the end of the block's data */
        if ((x->want_compressed != UINT64_MAX && x->want_compressed != x->compressed) ||
            (x->want_uncompressed != UINT64_MAX && x->want_uncompressed != x->uncompressed)) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "block sizes differ from its header");
        }
        tally_add(&x->blocks, x->header_size + x->compressed + x->check_size, x->uncompressed);
        x->seq = SEQ_BLOCK_PADDING;
        return CORE_STATUS_OK;
    }
    if (c >= 0xE0 || c == 0x01) {
        x->need_props = true;
        x->need_dict_reset = false;
        dict_reset(&x->dict);
    } else if (x->need_dict_reset) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "LZMA2 data without a dictionary reset");
    }
    if (c >= 0x80) {
        if (c < 0xC0 && x->need_props) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "LZMA2 chunk without properties");
        }
        expect(x, SEQ_LZMA2_HEADER, c >= 0xC0 ? 5 : 4);
        return CORE_STATUS_OK;
    }
    if (c > 0x02) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA2 chunk");
    }
    expect(x, SEQ_LZMA2_HEADER, 2);
    return CORE_STATUS_OK;
}

static CoreStatus lzma2_header(CoreXz *x, CoreError *err)
{
    const uint8_t *h = x->tmp;
    uint8_t c = x->control;
    if (c < 0x80) {
        x->chunk_uncompressed = ((uint32_t)h[0] << 8 | h[1]) + 1u;
        x->seq = SEQ_LZMA2_COPY;
        return CORE_STATUS_OK;
    }
    x->chunk_uncompressed = ((uint32_t)(c & 0x1Fu) << 16 | (uint32_t)h[0] << 8 | h[1]) + 1u;
    x->chunk_compressed = ((uint32_t)h[2] << 8 | h[3]) + 1u;
    if (c >= 0xC0) {
        uint32_t props = h[4], lc, lp, pb;
        if (props >= 9 * 5 * 5) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA properties");
        }
        pb = props / 45;
        lp = props / 9 % 5;
        lc = props % 9;
        if (lc + lp > 4) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA properties");
        }
        x->lzma.lc = lc;
        x->lzma.lp_mask = (1u << lp) - 1;
        x->lzma.pb_mask = (1u << pb) - 1;
        x->need_props = false;
    }
    if (c >= 0xA0) {
        lzma_reset(&x->lzma);
    }
    if (x->chunk_compressed < RC_INIT_BYTES) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA2 chunk");
    }
    x->chunk_len = 0;
    x->seq = SEQ_LZMA2_GATHER;
    return CORE_STATUS_OK;
}

static CoreStatus lzma2_start(CoreXz *x, CoreError *err)
{
    const uint8_t *p = x->chunk;
    memset(x->chunk + x->chunk_compressed, 0, RC_PADDING);
    if (p[0] != 0) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA chunk");
    }
    x->rc.range = 0xFFFFFFFFu;
    x->rc.code = (uint32_t)p[1] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 8 | p[4];
    x->rc.in = p;
    x->rc.pos = RC_INIT_BYTES;
    x->rc.size = x->chunk_compressed;
    x->seq = SEQ_LZMA2_RUN;
    return CORE_STATUS_OK;
}

static CoreStatus index_end(CoreXz *x, CoreError *err)
{
    if (x->blocks.count != x->index.count || x->blocks.unpadded != x->index.unpadded ||
        x->blocks.uncompressed != x->index.uncompressed || x->blocks.crc != x->index.crc) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "the index differs from the blocks");
    }
    return CORE_STATUS_OK;
}

static CoreStatus stream_footer(CoreXz *x, CoreError *err)
{
    const uint8_t *f = x->tmp;
    if (f[10] != 'Y' || f[11] != 'Z' || core_crc32(0, f + 4, 6) != le32(f)) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged stream footer");
    }
    if (((uint64_t)le32(f + 4) + 1) * 4 != x->index_size || f[8] != x->flags[0] ||
        f[9] != x->flags[1]) {
        return fail(x, err, CORE_STATUS_PARSE_ERROR, "stream footer differs from the stream");
    }
    x->padding = 0;
    x->seq = SEQ_STREAM_PADDING;
    return CORE_STATUS_OK;
}

/* A byte of the index: counted and summed. */
static uint8_t index_byte(CoreXz *x, const uint8_t *in, size_t *in_pos)
{
    uint8_t b = in[(*in_pos)++];
    x->index_size++;
    x->index_crc = core_crc32(x->index_crc, &b, 1);
    return b;
}

/* A number of the index, a byte at a time: true when it is whole. */
static bool index_vli(CoreXz *x, uint8_t b, bool *broken)
{
    if (x->vli_shift >= 63 || (b == 0 && x->vli_shift > 0)) {
        *broken = true;
        return false;
    }
    x->vli |= (uint64_t)(b & 0x7Fu) << x->vli_shift;
    if (b & 0x80u) {
        x->vli_shift += 7;
        return false;
    }
    return true;
}

/* ---- The machine ------------------------------------------------------------------------- */

static CoreStatus step(CoreXz *x, const uint8_t *in, size_t in_size, size_t *in_pos,
                       uint8_t *out, size_t out_size, size_t *out_pos, CoreError *err)
{
    switch (x->seq) {
    case SEQ_STREAM_HEADER:
        return gather(x, in, in_size, in_pos) ? stream_header(x, err) : CORE_STATUS_OK;
    case SEQ_BLOCK_START:
        if (in[*in_pos] == 0) {
            /* the index */
            x->index_size = 0;
            x->index_crc = 0;
            index_byte(x, in, in_pos);
            x->vli = 0;
            x->vli_shift = 0;
            x->seq = SEQ_INDEX_COUNT;
            return CORE_STATUS_OK;
        }
        x->header_size = ((uint32_t)in[*in_pos] + 1u) * 4u;
        expect(x, SEQ_BLOCK_HEADER, x->header_size);
        return CORE_STATUS_OK;
    case SEQ_BLOCK_HEADER:
        return gather(x, in, in_size, in_pos) ? block_header(x, err) : CORE_STATUS_OK;
    case SEQ_LZMA2_CONTROL:
        x->compressed++;
        return lzma2_control(x, in[(*in_pos)++], err);
    case SEQ_LZMA2_HEADER: {
        size_t before = *in_pos;
        bool whole = gather(x, in, in_size, in_pos);
        x->compressed += *in_pos - before;
        return whole ? lzma2_header(x, err) : CORE_STATUS_OK;
    }
    case SEQ_LZMA2_COPY: {
        Dict *d = &x->dict;
        size_t n = in_size - *in_pos;
        if (n > out_size - *out_pos) {
            n = out_size - *out_pos;
        }
        if (n > d->size - d->pos) {
            n = d->size - d->pos;
        }
        if (n > x->chunk_uncompressed) {
            n = x->chunk_uncompressed;
        }
        memcpy(d->buf + d->pos, in + *in_pos, n);
        d->pos += n;
        if (d->full < d->pos) {
            d->full = d->pos;
        }
        flush(x, out, out_pos);
        *in_pos += n;
        x->compressed += n;
        x->chunk_uncompressed -= (uint32_t)n;
        if (x->chunk_uncompressed == 0) {
            x->seq = SEQ_LZMA2_CONTROL;
        }
        return CORE_STATUS_OK;
    }
    case SEQ_LZMA2_GATHER: {
        size_t n = x->chunk_compressed - x->chunk_len;
        if (n > in_size - *in_pos) {
            n = in_size - *in_pos;
        }
        memcpy(x->chunk + x->chunk_len, in + *in_pos, n);
        x->chunk_len += n;
        *in_pos += n;
        x->compressed += n;
        return x->chunk_len == x->chunk_compressed ? lzma2_start(x, err) : CORE_STATUS_OK;
    }
    case SEQ_LZMA2_RUN: {
        size_t room = out_size - *out_pos;
        dict_limit(&x->dict, room < x->chunk_uncompressed ? room : x->chunk_uncompressed);
        if (!lzma_run(&x->lzma, &x->rc, &x->dict)) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA data");
        }
        x->chunk_uncompressed -= (uint32_t)(x->dict.pos - x->dict.start);
        flush(x, out, out_pos);
        if (x->chunk_uncompressed == 0) {
            if (x->lzma.r.len > 0 || x->rc.pos != x->rc.size || x->rc.code != 0) {
                return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged LZMA data");
            }
            x->seq = SEQ_LZMA2_CONTROL;
        }
        return CORE_STATUS_OK;
    }
    case SEQ_BLOCK_PADDING:
        if ((x->compressed & 3u) == 0) {
            expect(x, SEQ_BLOCK_CHECK, x->check_size);
            return CORE_STATUS_OK;
        }
        if (in[(*in_pos)++] != 0) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged block padding");
        }
        x->compressed++;
        return CORE_STATUS_OK;
    case SEQ_BLOCK_CHECK:
        if (!gather(x, in, in_size, in_pos)) {
            return CORE_STATUS_OK;
        }
        if (!sum_matches(x, x->tmp)) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged data (its check differs)");
        }
        x->seq = SEQ_BLOCK_START;
        return CORE_STATUS_OK;
    case SEQ_INDEX_COUNT:
    case SEQ_INDEX_UNPADDED:
    case SEQ_INDEX_UNCOMPRESSED: {
        bool broken = false;
        if (!index_vli(x, index_byte(x, in, in_pos), &broken)) {
            return broken ? fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged index")
                          : CORE_STATUS_OK;
        }
        if (x->seq == SEQ_INDEX_COUNT) {
            if (x->vli != x->blocks.count) {
                return fail(x, err, CORE_STATUS_PARSE_ERROR, "the index differs from the blocks");
            }
            x->records = x->vli;
            x->seq = x->records > 0 ? SEQ_INDEX_UNPADDED : SEQ_INDEX_PADDING;
        } else if (x->seq == SEQ_INDEX_UNPADDED) {
            x->record_unpadded = x->vli;
            x->seq = SEQ_INDEX_UNCOMPRESSED;
        } else {
            tally_add(&x->index, x->record_unpadded, x->vli);
            x->seq = --x->records > 0 ? SEQ_INDEX_UNPADDED : SEQ_INDEX_PADDING;
        }
        x->vli = 0;
        x->vli_shift = 0;
        return CORE_STATUS_OK;
    }
    case SEQ_INDEX_PADDING:
        if ((x->index_size & 3u) == 0) {
            CoreStatus status = index_end(x, err);
            if (status == CORE_STATUS_OK) {
                x->index_size += 4; /* its CRC-32, which the footer counts */
                expect(x, SEQ_INDEX_CRC, 4);
            }
            return status;
        }
        if (index_byte(x, in, in_pos) != 0) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged index");
        }
        return CORE_STATUS_OK;
    case SEQ_INDEX_CRC:
        if (!gather(x, in, in_size, in_pos)) {
            return CORE_STATUS_OK;
        }
        if (le32(x->tmp) != x->index_crc) {
            return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged index");
        }
        expect(x, SEQ_STREAM_FOOTER, 12);
        return CORE_STATUS_OK;
    case SEQ_STREAM_FOOTER:
        return gather(x, in, in_size, in_pos) ? stream_footer(x, err) : CORE_STATUS_OK;
    case SEQ_STREAM_PADDING:
        if (in[*in_pos] != 0) {
            /* another stream follows */
            if (x->padding & 3u) {
                return fail(x, err, CORE_STATUS_PARSE_ERROR, "damaged stream padding");
            }
            expect(x, SEQ_STREAM_HEADER, 12);
            return CORE_STATUS_OK;
        }
        (*in_pos)++;
        x->padding++;
        return CORE_STATUS_OK;
    case SEQ_ERROR:
        break;
    }
    return CORE_STATUS_INTERNAL;
}

/* ---- Public -------------------------------------------------------------------------------- */

bool core_xz_is_xz(const uint8_t *data, size_t size)
{
    return size >= 6 && memcmp(data, "\xFD" "7zXZ\0", 6) == 0;
}

CoreXz *core_xz_create(size_t dict_max)
{
    CoreXz *x = (CoreXz *)core_alloc(sizeof *x);
    memset(x, 0, sizeof *x);
    x->dict_max = dict_max;
    x->chunk = (uint8_t *)core_alloc(CHUNK_MAX + RC_PADDING);
    expect(x, SEQ_STREAM_HEADER, 12);
    return x;
}

void core_xz_destroy(CoreXz *x)
{
    if (x) {
        core_free(x->dict.buf);
        core_free(x->chunk);
        core_free(x);
    }
}

CoreStatus core_xz_decode(CoreXz *x, const uint8_t *in, size_t in_size, size_t *in_used,
                          uint8_t *out, size_t out_size, size_t *out_written, CoreError *err)
{
    size_t in_pos = 0, out_pos = 0;
    CoreStatus status = CORE_STATUS_OK;
    *in_used = 0;
    *out_written = 0;
    if (x->seq == SEQ_ERROR) {
        if (err) {
            *err = x->error;
        }
        return x->error.code;
    }
    for (;;) {
        bool needs_input = x->seq != SEQ_LZMA2_RUN && x->seq != SEQ_BLOCK_PADDING &&
                           x->seq != SEQ_INDEX_PADDING && x->seq != SEQ_BLOCK_CHECK;
        bool needs_room = x->seq == SEQ_LZMA2_RUN || x->seq == SEQ_LZMA2_COPY;
        size_t before_in = in_pos, before_out = out_pos;
        Seq before = x->seq;
        if ((needs_input && in_pos == in_size) || (needs_room && out_pos == out_size)) {
            break;
        }
        if (x->seq == SEQ_BLOCK_PADDING && (x->compressed & 3u) != 0 && in_pos == in_size) {
            break;
        }
        if (x->seq == SEQ_INDEX_PADDING && (x->index_size & 3u) != 0 && in_pos == in_size) {
            break;
        }
        if (x->seq == SEQ_BLOCK_CHECK && x->tmp_len < x->tmp_need && in_pos == in_size) {
            break;
        }
        status = step(x, in, in_size, &in_pos, out, out_size, &out_pos, err);
        if (status != CORE_STATUS_OK) {
            break;
        }
        if (in_pos == before_in && out_pos == before_out && x->seq == before) {
            break; /* nothing more to do with what was given */
        }
    }
    *in_used = in_pos;
    *out_written = out_pos;
    return status;
}

CoreStatus core_xz_finish(CoreXz *x, CoreError *err)
{
    if (x->seq == SEQ_ERROR) {
        if (err) {
            *err = x->error;
        }
        return x->error.code;
    }
    if (x->seq == SEQ_STREAM_PADDING && (x->padding & 3u) == 0) {
        return CORE_STATUS_OK;
    }
    return fail(x, err, CORE_STATUS_PARSE_ERROR,
                x->seen_stream ? "cut short" : "empty, not an xz stream");
}
