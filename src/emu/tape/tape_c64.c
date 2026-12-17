/*
 * emu/tape/tape_c64.c - The C64's TAP files: their header, their pulses, the KERNAL's blocks
 * read from them and written to them (see tape.h).
 */
#include "emu/tape/tape_c64.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

#define HEADER        TAPE_C64_HEADER
#define LEADER_MIN    32u       /* pulses alike in a row that make a leader ... */
#define LEADER_SPREAD 5u        /* ... each within a fifth of the first */
#define REPEAT_NEAR   400u      /* a block's repeat starts within these pulses */
#define STRETCH_MIN   64u       /* fewer pulses between blocks go with the next */
#define SHORT_SPREAD  4u        /* a leader's or trailer's short: within a quarter of 384 */

/* The KERNAL's pulses in TAP units (8 cycles), as it writes them. */
enum { UNIT_SHORT = 0x30, UNIT_MEDIUM = 0x42, UNIT_LONG = 0x56 };

/* The C64's clocks by the header's video standard: PAL, NTSC, the old NTSC, PAL-N. */
static const uint32_t CLOCKS[4] = { 985248u, 1022727u, 1022727u, 1023440u };

static uint32_t u24(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}

static void put32(uint8_t *p, size_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* ---- Pulses ------------------------------------------------------------------------ */

bool tape_c64_pulse(const Tape *t, size_t *at, uint32_t *cycles)
{
    const uint8_t *p = t->data + HEADER;
    if (t->format != TAPE_C64_TAP || *at >= t->c64_length) {
        return false;
    }
    *cycles = p[*at] * 8u;
    (*at)++;
    if (*cycles == 0 && t->c64_version == 0) {
        *cycles = 256u * 8u;
    } else if (*cycles == 0) {
        if (t->c64_length - *at < 3u) {
            *at = t->c64_length;
            return false;
        }
        *cycles = u24(p + *at);
        *at += 3u;
    }
    return true;
}

size_t tape_c64_block_start(const Tape *t, size_t index)
{
    return index < t->block_count ? t->blocks[index].offset - HEADER : t->c64_length;
}

/* ---- The KERNAL's blocks read ------------------------------------------------------ */

enum { SHORT, MEDIUM, LONG, OTHER };

/* Reading pulses: where, and the lengths that part shorts, mediums and longs. */
typedef struct Reader {
    const Tape *tape;
    size_t      at;
    size_t      leader;          /* the last leader's first pulse */
    uint32_t    short_max, medium_max, long_max;
} Reader;

static unsigned next_pulse(Reader *r)
{
    uint32_t cycles;
    if (!tape_c64_pulse(r->tape, &r->at, &cycles)) {
        return OTHER;
    }
    return cycles <= r->short_max    ? SHORT
           : cycles <= r->medium_max ? MEDIUM
           : cycles <= r->long_max   ? LONG
                                     : OTHER;
}

/* To the end of the next leader (LEADER_MIN pulses alike), its pulses giving the lengths:
 * short 1, medium 1.375, long 1.79 of it. */
static bool find_leader(Reader *r)
{
    uint32_t first = 0, cycles;
    uint64_t sum = 0;
    unsigned run = 0;
    for (;;) {
        size_t at = r->at;
        if (!tape_c64_pulse(r->tape, &r->at, &cycles)) {
            return false;
        }
        if (run > 0 && cycles + first / LEADER_SPREAD >= first
            && cycles <= first + first / LEADER_SPREAD) {
            sum += cycles;
            run++;
        } else {
            first = cycles;
            sum = cycles;
            run = 1;
            r->leader = at;
        }
        if (run >= LEADER_MIN) {
            uint32_t s = (uint32_t)(sum / run);
            r->short_max = s * 19u / 16u;
            r->medium_max = s * 25u / 16u;
            r->long_max = s * 36u / 16u;
            return true;
        }
    }
}

/* A byte, its mark's long pulse read: false if it is not one. */
static bool read_bits(Reader *r, uint8_t *value);

static bool read_byte(Reader *r, uint8_t *value)
{
    return next_pulse(r) == MEDIUM && read_bits(r, value);
}

/* A byte's bits and parity, its mark read. */
static bool read_bits(Reader *r, uint8_t *value)
{
    unsigned i, parity = 1, bits = 0;
    for (i = 0; i < 9u; i++) {
        unsigned a = next_pulse(r), b = next_pulse(r), bit;
        if (a == SHORT && b == MEDIUM) {
            bit = 0;
        } else if (a == MEDIUM && b == SHORT) {
            bit = 1;
        } else {
            return false;
        }
        parity ^= bit;
        bits |= bit << i;
    }
    *value = (uint8_t)bits;
    return parity == 0;
}

/* A copy after a leader: none (the shorts end in a gap, not a byte), one, or bytes that are
 * not the KERNAL's. */
typedef enum Copy { COPY_NONE, COPY_OK, COPY_BAD } Copy;

/* A copy after its leader: the countdown (`*repeat`: 09h-01h), the bytes and their XOR up to
 * the end's mark. */
static Copy read_copy(Reader *r, uint8_t *bytes, size_t capacity, size_t *size, bool *check_ok,
                      bool *repeat)
{
    unsigned kind;
    uint8_t value, check = 0, expect;
    size_t n = 0;
    while ((kind = next_pulse(r)) == SHORT) {
    }
    if (kind != LONG) {
        return COPY_NONE;
    }
    if (!read_byte(r, &value) || (value & 0x7Fu) == 0 || (value & 0x7Fu) > 9u) {
        return COPY_BAD;
    }
    *repeat = (value & 0x80u) == 0;
    for (expect = (uint8_t)(value - 1u); (expect & 0x7Fu) != 0; expect--) {
        if (next_pulse(r) != LONG || !read_byte(r, &value) || value != expect) {
            return COPY_BAD;
        }
    }
    /* the end's mark: a long and a short; after the repeat the KERNAL stops the motor at
     * once, so the last byte is followed by what the tape holds next */
    for (;;) {
        Reader mark = *r;
        if (next_pulse(r) != LONG) {
            *r = mark;
            break;
        }
        mark = *r;
        kind = next_pulse(r);
        if (kind != MEDIUM) {
            if (kind != SHORT) {
                *r = mark;
            }
            break;
        }
        if (!read_bits(r, &value)) {
            return COPY_BAD;
        }
        if (n < capacity) {
            bytes[n] = value;
        }
        n++;
        check ^= value;
    }
    if (n == 0) {
        return COPY_BAD;
    }
    *size = n - 1u;                                  /* the XOR's byte, last */
    *check_ok = check == 0;
    return COPY_OK;
}

bool tape_c64_read_block(const Tape *t, size_t from, bool search, uint8_t *bytes,
                         size_t capacity, TapeC64Block *block)
{
    Reader r;
    size_t size = 0;
    bool check_ok = false, repeat = false;
    memset(&r, 0, sizeof r);
    r.tape = t;
    r.at = from;
    for (;;) {
        Copy got;
        if (!find_leader(&r)) {
            return false;
        }
        got = read_copy(&r, bytes, capacity, &size, &check_ok, &repeat);
        if (got == COPY_OK) {
            break;
        }
        if (got == COPY_BAD && !search) {
            return false;                            /* not the KERNAL's */
        }
    }
    block->start = r.leader;
    block->size = size;
    block->check_ok = check_ok;
    block->end = r.at;
    if (!repeat) {                                   /* its repeat, after a short leader */
        Reader copy = r;
        size_t again;
        bool again_ok = false, again_repeat = false;
        uint8_t *spare = check_ok ? NULL : bytes;
        if (find_leader(&copy) && copy.at - r.at < REPEAT_NEAR
            && read_copy(&copy, spare, spare != NULL ? capacity : 0, &again, &again_ok,
                         &again_repeat) == COPY_OK
            && again_repeat && again == size) {
            block->check_ok = check_ok || again_ok;
            block->end = copy.at;
        }
    }
    return true;
}

/* ---- Indexing --------------------------------------------------------------------- */

/* A header's bytes: 192, its type a program's (1, 3), a data file's (4) or the end's (5). */
static bool is_header(const uint8_t *bytes, size_t size)
{
    return size == TAPE_C64_HEADER_SIZE
           && (bytes[0] == 1 || bytes[0] == 3 || bytes[0] == 4 || bytes[0] == 5);
}

/* Whether pulses `from` to `to` are few, or only the KERNAL's shorts (a leader, a trailer). */
static bool goes_with_blocks(const Tape *t, size_t from, size_t to)
{
    const uint32_t nominal = UNIT_SHORT * 8u, spread = nominal / SHORT_SPREAD;
    uint32_t cycles;
    if (to - from < STRETCH_MIN) {
        return true;
    }
    while (from < to && tape_c64_pulse(t, &from, &cycles)) {
        if (cycles + spread < nominal || cycles > nominal + spread) {
            return false;
        }
    }
    return true;
}

static void add_block(Tape *t, size_t *capacity, uint8_t id, size_t start, size_t end)
{
    if (t->block_count == *capacity) {
        *capacity = *capacity ? *capacity * 2u : 16u;
        t->blocks = (TapeBlock *)core_realloc(t->blocks, *capacity * sizeof *t->blocks);
    }
    t->blocks[t->block_count].id = id;
    t->blocks[t->block_count].offset = HEADER + start;
    t->blocks[t->block_count].size = end - start;
    t->block_count++;
}

void tape_c64_index(Tape *t)
{
    size_t at = 0, capacity = 0;
    size_t here = t->block_count > 0 ? tape_c64_position(t) : t->cursor.position;
    uint8_t bytes[TAPE_C64_HEADER_SIZE];
    TapeC64Block b;
    core_free(t->blocks);
    t->blocks = NULL;
    t->block_count = 0;
    while (tape_c64_read_block(t, at, true, bytes, sizeof bytes, &b)) {
        if (!goes_with_blocks(t, at, b.start)) {
            add_block(t, &capacity, TAPE_C64_PULSES, at, b.start);
            at = b.start;
        }
        add_block(t, &capacity,
                  is_header(bytes, b.size) ? TAPE_C64_HEADER_BLOCK : TAPE_C64_DATA_BLOCK, at,
                  b.end);
        at = b.end;
    }
    if (at < t->c64_length) {
        if (t->block_count > 0 && goes_with_blocks(t, at, t->c64_length)) {
            t->blocks[t->block_count - 1].size += t->c64_length - at;
        } else {
            add_block(t, &capacity, TAPE_C64_PULSES, at, t->c64_length);
        }
    }
    tape_c64_seek(t, here);
}

CoreStatus tape_c64_open(Tape *t, CoreError *error)
{
    const uint8_t *p = t->data;
    size_t length;
    if (t->size < HEADER) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "C64 TAP: the header is cut");
    }
    if (p[12] > 2u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED, "C64 TAP: version %u unknown",
                              p[12]);
    }
    if (p[13] != 0) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "C64 TAP: a tape of another machine (%u), not a C64's", p[13]);
    }
    length = u24(p + 16) | (size_t)p[19] << 24;
    if (length > t->size - HEADER) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "C64 TAP: %zu bytes of pulses said, %zu there", length,
                              t->size - HEADER);
    }
    t->c64_version = p[12];
    t->c64_length = length;
    t->size = HEADER + length;                      /* what follows is not the tape's */
    t->hz = CLOCKS[p[14] & 3u];
    tape_c64_index(t);
    return CORE_STATUS_OK;
}

void tape_c64_header(uint8_t out[TAPE_C64_HEADER], uint32_t hz)
{
    unsigned video = 0, i;
    for (i = 0; i < 4u; i++) {
        if (CLOCKS[i] == hz) {
            video = i;
            break;
        }
    }
    memset(out, 0, HEADER);
    memcpy(out, TAPE_C64_SIGNATURE, 12);
    out[12] = 1;
    out[14] = (uint8_t)video;
}

/* ---- Writing ---------------------------------------------------------------------- */

/* `bytes` added after the pulses (the file's length said again). */
static void append(Tape *t, const uint8_t *bytes, size_t n)
{
    t->data = (uint8_t *)core_realloc(t->data, HEADER + t->c64_length + n);
    memcpy(t->data + HEADER + t->c64_length, bytes, n);
    t->c64_length += n;
    t->size = HEADER + t->c64_length;
    put32(t->data + 16, t->c64_length);
    if (t->block_count > 0 && t->blocks[t->block_count - 1].id == TAPE_C64_PULSES) {
        t->blocks[t->block_count - 1].size += n;   /* indexed again when the writing stops */
    } else {
        size_t capacity = t->block_count;
        add_block(t, &capacity, TAPE_C64_PULSES, t->c64_length - n, t->c64_length);
    }
}

/* A whole cycle of the signal of `cycles` (the tape's clock) as the version writes it: a
 * byte of eighths, longer ones as 0 and three bytes (version 0: 0s of 2048 cycles); version
 * 2 two half cycles. */
static void append_cycle(Tape *t, uint32_t cycles)
{
    uint8_t out[8];
    size_t n = 0;
    unsigned half;
    for (half = 0; half < (t->c64_version == 2 ? 2u : 1u); half++) {
        uint32_t c = t->c64_version == 2 ? (half == 0 ? cycles / 2u : cycles - cycles / 2u)
                                         : cycles;
        if (c / 8u >= 1u && c / 8u <= 255u) {
            out[n++] = (uint8_t)(c / 8u);
        } else if (t->c64_version != 0 && c >= 8u) {
            out[n++] = 0;
            out[n++] = (uint8_t)c;
            out[n++] = (uint8_t)(c >> 8);
            out[n++] = (uint8_t)(c >> 16);
        } else if (c >= 8u) {
            while (c >= 2048u) {
                append(t, (const uint8_t *)"\0", 1);
                c -= 2048u;
            }
            if (c >= 8u) {
                out[n++] = (uint8_t)(c / 8u);
            }
        }
    }
    if (n > 0) {
        append(t, out, n);
    }
}

void tape_c64_record(Tape *t, EmuTime cycles)
{
    uint64_t ticks = emu_clock_ticks(&t->clock, cycles);
    append_cycle(t, ticks > 0xFFFFFFu ? 0xFFFFFFu : (uint32_t)ticks);
}

static void write_shorts(Tape *t, unsigned count)
{
    while (count-- > 0) {
        append_cycle(t, UNIT_SHORT * 8u);
    }
}

/* A byte: its mark (long, medium), its bits from the lowest (0: short, medium; 1: medium,
 * short), then odd parity. */
static void write_byte(Tape *t, uint8_t value)
{
    unsigned i, parity = 1;
    append_cycle(t, UNIT_LONG * 8u);
    append_cycle(t, UNIT_MEDIUM * 8u);
    for (i = 0; i < 9u; i++) {
        unsigned bit = i < 8u ? (value >> i) & 1u : parity;
        parity ^= bit;
        append_cycle(t, (bit ? UNIT_MEDIUM : UNIT_SHORT) * 8u);
        append_cycle(t, (bit ? UNIT_SHORT : UNIT_MEDIUM) * 8u);
    }
}

void tape_c64_write_block(Tape *t, const uint8_t *bytes, size_t size, unsigned leader)
{
    unsigned copy, i;
    write_shorts(t, leader);
    for (copy = 0; copy < 2u; copy++) {
        uint8_t check = 0;
        size_t n;
        for (i = 9; i >= 1u; i--) {
            write_byte(t, (uint8_t)((copy == 0 ? 0x80u : 0u) | i));
        }
        for (n = 0; n < size; n++) {
            write_byte(t, bytes[n]);
            check ^= bytes[n];
        }
        write_byte(t, check);
        append_cycle(t, UNIT_LONG * 8u);
        append_cycle(t, UNIT_SHORT * 8u);
        write_shorts(t, 79);
    }
}

/* ---- Describing ------------------------------------------------------------------- */

static const char *const FILE_TYPES[6] = { "", "Program", "", "Program", "Data file",
                                           "End of tape" };

void tape_c64_describe(const Tape *t, size_t index, char *out, size_t size)
{
    const TapeBlock *b = &t->blocks[index];
    uint8_t bytes[TAPE_C64_HEADER_SIZE];
    TapeC64Block read;
    char name[17];
    size_t i;
    switch (b->id) {
    case TAPE_C64_HEADER_BLOCK:
        if (tape_c64_read_block(t, b->offset - HEADER, false, bytes, sizeof bytes, &read)) {
            for (i = 0; i < 16u; i++) {
                uint8_t c = bytes[5 + i];
                name[i] = c >= 0x20 && c < 0x60 ? (char)c : c >= 0xC1 && c <= 0xDA
                                                                ? (char)(c - 0x80) : '?';
            }
            for (i = 16; i > 0 && name[i - 1] == ' '; i--) {
            }
            name[i] = '\0';
            snprintf(out, size, "Header: %s: %s", FILE_TYPES[bytes[0]], name);
            return;
        }
        break;
    case TAPE_C64_DATA_BLOCK:
        if (tape_c64_read_block(t, b->offset - HEADER, false, NULL, 0, &read)) {
            snprintf(out, size, "Data: %zu bytes", read.size);
            return;
        }
        break;
    default:
        break;
    }
    snprintf(out, size, "Pulses: %zu bytes", b->size);
}
