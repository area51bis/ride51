/*
 * emu/tape/tape.c - Tapes (see tape.h).
 *
 * The player is a generator of segments: each one changes the signal (a
 * toggle, a forced level, or nothing) and holds it for a duration. Every
 * block is a short list of stages that make segments; control blocks move
 * the cursor. tape_level runs the generator up to the time asked for.
 */
#include "emu/tape/tape.h"

#include "emu/tape/tape_c64.h"

#include "core/alloc.h"
#include "core/inflate.h"

#include <stdio.h>
#include <string.h>

#define TZX_HEADER 10u
#define PILOT      2168u
#define SYNC1      667u
#define SYNC2      735u
#define ZERO       855u
#define ONE        1710u
#define HEADER_PILOTS 8063u
#define DATA_PILOTS   3223u
#define TAP_PAUSE_MS  1000u
#define MS         (TAPE_HZ / 1000u)

typedef enum Action { TOGGLE, KEEP, LOW, HIGH } Action;

typedef struct Segment {
    uint32_t duration;     /* tape T-states */
    Action   action;
} Segment;

/* Stages of the blocks that make sound. */
enum {
    STAGE_START, STAGE_PILOT, STAGE_SYNC1, STAGE_SYNC2, STAGE_DATA, STAGE_PAUSE, STAGE_DONE
};

/* ---- Reading the file -------------------------------------------------------- */

static uint32_t u16(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t u24(const uint8_t *p)
{
    return u16(p) | ((uint32_t)p[2] << 16);
}

static uint32_t u32(const uint8_t *p)
{
    return u24(p) | ((uint32_t)p[3] << 24);
}

/* The body size of TZX block `id` whose body starts at `p` (`avail` bytes);
 * false if it does not fit. */
static bool tzx_body_size(uint8_t id, const uint8_t *p, size_t avail, size_t *size)
{
    size_t fixed, need;
    switch (id) {
    case 0x10: fixed = 4; need = fixed; break;
    case 0x11: fixed = 0x12; need = fixed; break;
    case 0x12: fixed = 4; need = fixed; break;
    case 0x13: fixed = 1; need = fixed; break;
    case 0x14: fixed = 0x0A; need = fixed; break;
    case 0x15: fixed = 8; need = fixed; break;
    case 0x20: case 0x23: case 0x24: fixed = 2; need = fixed; break;
    case 0x21: case 0x30: fixed = 1; need = fixed; break;
    case 0x22: case 0x25: case 0x27: fixed = 0; need = 0; break;
    case 0x26: case 0x28: case 0x32: fixed = 2; need = fixed; break;
    case 0x31: fixed = 2; need = fixed; break;
    case 0x33: fixed = 1; need = fixed; break;
    case 0x34: fixed = 8; need = fixed; break;
    case 0x35: fixed = 0x14; need = fixed; break;
    case 0x40: fixed = 4; need = fixed; break;
    case 0x5A: fixed = 9; need = fixed; break;
    default: fixed = 4; need = fixed; break;   /* 16h-19h, 2Ah, 2Bh and later: a DWORD */
    }
    if (avail < need) {
        return false;
    }
    switch (id) {
    case 0x10: *size = fixed + u16(p + 2); break;
    case 0x11: *size = fixed + u24(p + 0x0F); break;
    case 0x13: *size = fixed + 2u * p[0]; break;
    case 0x14: *size = fixed + u24(p + 7); break;
    case 0x15: *size = fixed + u24(p + 5); break;
    case 0x21: case 0x30: *size = fixed + p[0]; break;
    case 0x26: *size = fixed + 2u * u16(p); break;
    case 0x28: case 0x32: *size = fixed + u16(p); break;
    case 0x31: *size = fixed + p[1]; break;
    case 0x33: *size = fixed + 3u * p[0]; break;
    case 0x35: *size = fixed + u32(p + 0x10); break;
    case 0x40: *size = fixed + u24(p + 1); break;
    case 0x12: case 0x20: case 0x22: case 0x23: case 0x24: case 0x25: case 0x27:
    case 0x34: case 0x5A:
        *size = fixed;
        break;
    default: *size = fixed + u32(p); break;
    }
    return *size <= avail;
}

static CoreStatus add_block(Tape *t, size_t *capacity, uint8_t id, size_t offset, size_t size)
{
    if (t->block_count == *capacity) {
        *capacity = *capacity ? *capacity * 2 : 64;
        t->blocks = (TapeBlock *)core_realloc(t->blocks, *capacity * sizeof *t->blocks);
    }
    t->blocks[t->block_count].id = id;
    t->blocks[t->block_count].offset = offset;
    t->blocks[t->block_count].size = size;
    t->block_count++;
    return CORE_STATUS_OK;
}

static CoreStatus index_tap(Tape *t, CoreError *error)
{
    size_t at = 0, capacity = 0;
    while (at < t->size) {
        size_t length;
        if (t->size - at < 2) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: a block's length is cut at byte %zu", at);
        }
        length = u16(t->data + at);
        if (t->size - at - 2 < length) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TAP: the block at byte %zu needs %zu bytes, %zu left", at,
                                  length, t->size - at - 2);
        }
        add_block(t, &capacity, 0x10, at + 2, length);
        at += 2 + length;
    }
    return CORE_STATUS_OK;
}

static bool tzx_body_valid(uint8_t id, const uint8_t *p, size_t size);

/* Block 18h's body: its length, the pause, the sample rate, the
 * compression, the pulses after decompression, then the pulses. */
#define CSW_COMPRESSION 9u
#define CSW_PULSES      0x0Eu
#define CSW_RLE         1u
#define CSW_Z_RLE       2u

static CoreStatus index_tzx(Tape *t, CoreError *error)
{
    size_t at = TZX_HEADER, capacity = 0;
    while (at < t->size) {
        uint8_t id = t->data[at];
        size_t size;
        if (!tzx_body_size(id, t->data + at + 1, t->size - at - 1, &size)) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TZX: block %02Xh at byte %zu is cut", id, at);
        }
        if (!tzx_body_valid(id, t->data + at + 1, size)) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "TZX: block %02Xh at byte %zu is inconsistent", id, at);
        }
        if (id == 0x18 && t->data[at + 1 + CSW_COMPRESSION] != CSW_RLE &&
            t->data[at + 1 + CSW_COMPRESSION] != CSW_Z_RLE) {
            return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                  "TZX: block 18h at byte %zu has an unknown compression %u", at,
                                  t->data[at + 1 + CSW_COMPRESSION]);
        }
        add_block(t, &capacity, id, at + 1, size);
        at += 1 + size;
    }
    return CORE_STATUS_OK;
}

/* The pulses of a Z-RLE CSW block (a zlib stream) into a buffer of their
 * own, grown as they need: never more than 5 bytes a pulse (a 0 and a
 * DWORD), whatever the block says. */
static CoreStatus csw_unpack(const uint8_t *p, size_t size, uint8_t **out, size_t *out_size,
                             CoreError *error)
{
    uint64_t most = (uint64_t)u32(p + 10) * 5u;
    size_t capacity = (size - CSW_PULSES) * 4u + 64u;
    CoreStatus status;
    for (;;) {
        if (most < capacity) {
            capacity = most > 0 ? (size_t)most : 1u;
        }
        *out = (uint8_t *)core_realloc(*out, capacity);
        status = core_zlib_inflate(p + CSW_PULSES, size - CSW_PULSES, *out, capacity, out_size,
                                   NULL);
        if (status != CORE_STATUS_LIMIT_EXCEEDED || capacity >= most) {
            break;
        }
        capacity *= 2u;
    }
    if (status != CORE_STATUS_OK) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "TZX: a Z-RLE CSW block does not unpack into its pulses");
    }
    return CORE_STATUS_OK;
}

/* The tape's copy of the file with every Z-RLE CSW block made an RLE
 * one, so the player reads one kind; then indexed again. */
static CoreStatus unpack_tzx(Tape *t, CoreError *error)
{
    uint8_t *data, *pulses = NULL;
    size_t i, size = TZX_HEADER, capacity = t->size, pulse_size = 0, old_count = t->block_count;
    CoreStatus status = CORE_STATUS_OK;
    for (i = 0; i < old_count; i++) {
        const TapeBlock *b = &t->blocks[i];
        if (b->id == 0x18 && t->data[b->offset + CSW_COMPRESSION] == CSW_Z_RLE) {
            break;
        }
    }
    if (i == old_count) {
        return CORE_STATUS_OK;               /* nothing to unpack */
    }
    data = (uint8_t *)core_alloc(capacity);
    memcpy(data, t->data, TZX_HEADER);
    for (i = 0; i < old_count && status == CORE_STATUS_OK; i++) {
        const TapeBlock *b = &t->blocks[i];
        const uint8_t *body = t->data + b->offset;
        const uint8_t *tail = body;
        size_t head = b->size, tail_size = 0;
        if (b->id == 0x18 && body[CSW_COMPRESSION] == CSW_Z_RLE) {
            status = csw_unpack(body, b->size, &pulses, &pulse_size, error);
            head = CSW_PULSES;
            tail = pulses;
            tail_size = pulse_size;
        }
        while (size + 1u + head + tail_size > capacity) {
            capacity *= 2u;
        }
        data = (uint8_t *)core_realloc(data, capacity);
        data[size] = b->id;
        memcpy(data + size + 1u, body, head);
        if (tail != body) {
            uint32_t length = (uint32_t)(CSW_PULSES - 4u + tail_size);
            uint8_t *h = data + size + 1u;
            h[0] = (uint8_t)length;
            h[1] = (uint8_t)(length >> 8);
            h[2] = (uint8_t)(length >> 16);
            h[3] = (uint8_t)(length >> 24);
            h[CSW_COMPRESSION] = CSW_RLE;
            memcpy(h + head, tail, tail_size);
        }
        size += 1u + head + tail_size;
    }
    core_free(pulses);
    if (status != CORE_STATUS_OK) {
        core_free(data);
        return status;
    }
    core_free(t->data);
    core_free(t->blocks);
    t->data = data;
    t->size = size;
    t->blocks = NULL;
    t->block_count = 0;
    return index_tzx(t, error);
}

/* ---- Blocks as parameters ------------------------------------------------------ */

/* The parameters of a block made of pilot, syncs, data and pause. */
typedef struct DataBlock {
    uint32_t pilot, pilots, sync1, sync2, zero, one, pause_ms;
    const uint8_t *data;
    size_t   length;
    unsigned last_bits;
} DataBlock;

static bool data_block(const Tape *t, const TapeBlock *b, DataBlock *d)
{
    const uint8_t *p = t->data + b->offset;
    memset(d, 0, sizeof *d);
    d->last_bits = 8;
    switch (b->id) {
    case 0x10:
        d->data = t->format == TAPE_TZX ? p + 4 : p;
        d->length = t->format == TAPE_TZX ? b->size - 4 : b->size;
        d->pause_ms = t->format == TAPE_TZX ? u16(p) : TAP_PAUSE_MS;
        d->pilot = PILOT;
        d->pilots = d->length > 0 && d->data[0] < 0x80 ? HEADER_PILOTS : DATA_PILOTS;
        d->sync1 = SYNC1;
        d->sync2 = SYNC2;
        d->zero = ZERO;
        d->one = ONE;
        return true;
    case 0x11:
        d->pilot = u16(p);
        d->sync1 = u16(p + 2);
        d->sync2 = u16(p + 4);
        d->zero = u16(p + 6);
        d->one = u16(p + 8);
        d->pilots = u16(p + 10);
        d->last_bits = p[12];
        d->pause_ms = u16(p + 13);
        d->data = p + 0x12;
        d->length = b->size - 0x12;
        return true;
    case 0x14:
        d->zero = u16(p);
        d->one = u16(p + 2);
        d->last_bits = p[4];
        d->pause_ms = u16(p + 5);
        d->data = p + 0x0A;
        d->length = b->size - 0x0A;
        return true;
    default:
        return false;
    }
}

/* The bit at `index` of `data` (most significant first). */
static unsigned bit_at(const uint8_t *data, size_t index)
{
    return (data[index >> 3] >> (7u - (index & 7u))) & 1u;
}

static size_t data_bits(const DataBlock *d)
{
    unsigned last = d->last_bits >= 1 && d->last_bits <= 8 ? d->last_bits : 8u;
    return d->length ? (d->length - 1) * 8u + last : 0;
}

/* ---- The generator -------------------------------------------------------------- */

static void enter_block(Tape *t, size_t block)
{
    t->cursor.block = block;
    t->cursor.stage = STAGE_START;
    t->cursor.count = 0;
    t->cursor.position = 0;
}

static void next_block(Tape *t)
{
    enter_block(t, t->cursor.block + 1);
}

/* The pause at the end of a block: the signal low for `ms` (none if 0). */
static bool pause_segment(Tape *t, uint32_t ms, Segment *s)
{
    next_block(t);
    if (ms == 0) {
        return false;
    }
    s->duration = ms * MS;
    s->action = LOW;
    return true;
}

static bool data_segment(Tape *t, const DataBlock *d, Segment *s)
{
    TapeCursor *c = &t->cursor;
    for (;;) {
        switch (c->stage) {
        case STAGE_START:
            c->stage = STAGE_PILOT;
            c->count = d->pilots;
            break;
        case STAGE_PILOT:
            if (c->count > 0) {
                c->count--;
                s->duration = d->pilot;
                s->action = TOGGLE;
                return true;
            }
            c->stage = d->sync1 ? STAGE_SYNC1 : STAGE_DATA;
            break;
        case STAGE_SYNC1:
            c->stage = STAGE_SYNC2;
            s->duration = d->sync1;
            s->action = TOGGLE;
            return true;
        case STAGE_SYNC2:
            c->stage = STAGE_DATA;
            c->position = 0;
            c->count = 0;
            s->duration = d->sync2;
            s->action = TOGGLE;
            return true;
        case STAGE_DATA:
            if (c->position < data_bits(d)) {
                s->duration = bit_at(d->data, c->position) ? d->one : d->zero;
                s->action = TOGGLE;
                if (++c->count == 2) {
                    c->count = 0;
                    c->position++;
                }
                return true;
            }
            c->stage = STAGE_PAUSE;
            break;
        default:
            return pause_segment(t, d->pause_ms, s);
        }
    }
}

/* 18h: CSW pulses (RLE), each a toggle, lengths in samples of its rate. */
static bool csw_segment(Tape *t, const uint8_t *p, size_t size, Segment *s)
{
    TapeCursor *c = &t->cursor;
    uint32_t rate = u24(p + 6), samples;
    size_t at;
    if (c->stage == STAGE_START) {
        c->stage = STAGE_DATA;
        c->position = CSW_PULSES;
        c->count = 0;                       /* samples played so far (low 32 bits) */
    }
    at = c->position;
    if (c->stage == STAGE_DATA && at < size && rate != 0) {
        samples = p[at];
        at++;
        if (samples == 0 && at + 4 <= size) {
            samples = u32(p + at);
            at += 4;
        }
        c->position = at;
        s->duration = (uint32_t)emu_muldiv((uint64_t)c->count + samples, TAPE_HZ, rate,
                                           false) -
                      (uint32_t)emu_muldiv(c->count, TAPE_HZ, rate, false);
        c->count += samples;
        s->action = TOGGLE;
        return true;
    }
    return pause_segment(t, u16(p + 4), s);
}

/* 15h: one level per bit, `tstates` per sample. */
static bool direct_segment(Tape *t, const uint8_t *p, size_t size, Segment *s)
{
    TapeCursor *c = &t->cursor;
    unsigned last = p[4] >= 1 && p[4] <= 8 ? p[4] : 8u;
    size_t bytes = size - 8, bits = bytes ? (bytes - 1) * 8u + last : 0;
    if (c->position < bits) {
        s->duration = u16(p);
        s->action = bit_at(p + 8, c->position) ? HIGH : LOW;
        c->position++;
        return true;
    }
    return pause_segment(t, u16(p + 2), s);
}

/* A C64 TAP's pulses, read from the whole stream (the blocks only name its parts): a half
 * cycle each (version 2), or a whole one: low for its first half (the fall the C64 counts as
 * it begins), high for the rest. */
static bool c64_segment(Tape *t, Segment *s)
{
    TapeCursor *c = &t->cursor;
    size_t at;
    uint32_t cycles;
    if (c->stage == STAGE_START) {
        c->position = tape_c64_block_start(t, c->block);
        c->stage = STAGE_SYNC2;
    }
    at = c->position;
    if (!tape_c64_pulse(t, &at, &cycles)) {
        c->block = t->block_count;
        return false;
    }
    if (t->c64_version != 2 && c->stage != STAGE_DATA) {
        c->stage = STAGE_DATA;              /* the low half */
        s->duration = cycles / 2u;
        s->action = LOW;
        return true;
    }
    if (t->c64_version == 2) {
        s->duration = cycles;
        s->action = TOGGLE;
    } else {
        c->stage = STAGE_SYNC2;             /* the high half, then the next pulse */
        s->duration = cycles - cycles / 2u;
        s->action = HIGH;
    }
    c->position = at;
    while (c->block + 1u < t->block_count && at >= tape_c64_block_start(t, c->block + 1u)) {
        c->block++;
    }
    return true;
}

/* ---- 19h: generalized data -------------------------------------------------------- */

typedef struct Generalized {
    uint32_t pause_ms, pilots, data_symbols;
    unsigned pilot_pulses, pilot_alphabet, data_pulses, data_alphabet;
    const uint8_t *pilot_table, *pilot_stream, *data_table, *data_stream;
} Generalized;

static void generalized(const uint8_t *p, Generalized *g)
{
    g->pause_ms = u16(p + 4);
    g->pilots = u32(p + 6);
    g->pilot_pulses = p[10];
    g->pilot_alphabet = p[11] ? p[11] : 256u;
    g->data_symbols = u32(p + 12);
    g->data_pulses = p[16];
    g->data_alphabet = p[17] ? p[17] : 256u;
    g->pilot_table = p + 18;
    g->pilot_stream = g->pilot_table +
                      (g->pilots ? g->pilot_alphabet * (1u + 2u * g->pilot_pulses) : 0u);
    g->data_table = g->pilot_stream + g->pilots * 3u;
    g->data_stream = g->data_table +
                     (g->data_symbols ? g->data_alphabet * (1u + 2u * g->data_pulses) : 0u);
}

static unsigned bits_per_symbol(unsigned alphabet)
{
    unsigned bits = 0;
    while ((1u << bits) < alphabet) {
        bits++;
    }
    return bits ? bits : 1u;
}

/* Pulse `pulse` of symbol `symbol` (a table of `pulses` per symbol): false
 * if the symbol has ended (a zero length after its first pulse). */
static bool symbol_pulse(const uint8_t *table, unsigned pulses, unsigned symbol, unsigned pulse,
                         Segment *s)
{
    const uint8_t *def = table + symbol * (1u + 2u * pulses);
    static const Action FIRST[4] = { TOGGLE, KEEP, LOW, HIGH };
    if (pulse >= pulses) {
        return false;
    }
    s->duration = u16(def + 1 + 2u * pulse);
    if (pulse > 0 && s->duration == 0) {
        return false;
    }
    s->action = pulse == 0 ? FIRST[def[0] & 3u] : TOGGLE;
    return true;
}

/* Cursor: stage PILOT walks the pilot stream (position: entry, count:
 * repeats left, the low byte of `count`'s partner kept in `sub`). */
static bool generalized_segment(Tape *t, const uint8_t *p, Segment *s)
{
    TapeCursor *c = &t->cursor;
    Generalized g;
    generalized(p, &g);
    for (;;) {
        unsigned symbol, pulse = (unsigned)(c->count & 0xFFu);
        switch (c->stage) {
        case STAGE_START:
            c->stage = STAGE_PILOT;
            c->position = 0;
            c->count = 0;                    /* bits 0-7 pulse, 8-31 repeats done */
            break;
        case STAGE_PILOT:
            if (c->position >= g.pilots) {
                c->stage = STAGE_DATA;
                c->position = 0;
                c->count = 0;
                break;
            }
            symbol = g.pilot_stream[c->position * 3u];
            if (symbol < g.pilot_alphabet &&
                symbol_pulse(g.pilot_table, g.pilot_pulses, symbol, pulse, s)) {
                c->count++;
                return true;
            }
            c->count = (c->count & ~0xFFu) + 0x100u;
            if ((c->count >> 8) >= u16(g.pilot_stream + c->position * 3u + 1)) {
                c->position++;
                c->count = 0;
            }
            break;
        case STAGE_DATA: {
            unsigned bits = bits_per_symbol(g.data_alphabet), i;
            if (c->position >= g.data_symbols) {
                c->stage = STAGE_PAUSE;
                break;
            }
            symbol = 0;
            for (i = 0; i < bits; i++) {
                symbol = (symbol << 1) | bit_at(g.data_stream, c->position * bits + i);
            }
            if (symbol < g.data_alphabet &&
                symbol_pulse(g.data_table, g.data_pulses, symbol, pulse, s)) {
                c->count++;
                return true;
            }
            c->position++;
            c->count = 0;
            break;
        }
        default:
            return pause_segment(t, g.pause_ms, s);
        }
    }
}

/* ---- 4Bh: Kansas City Standard (TZX 1.20; the MSX's TSX files) ------------------------ */

#define KCS_DATA 0x10u

/* The bit at `index` of a 4Bh block's stream, each byte framed by its
 * leading and trailing bits. */
static unsigned kcs_bit(const uint8_t *p, size_t index)
{
    unsigned frame = p[0x0F], lead = frame >> 6, trail = (frame >> 3) & 3u;
    unsigned per_byte = lead + 8u + trail;
    size_t byte = index / per_byte;
    unsigned at = (unsigned)(index % per_byte);
    if (at < lead) {
        return (frame >> 5) & 1u;
    }
    if (at >= lead + 8u) {
        return (frame >> 2) & 1u;
    }
    at -= lead;
    return (p[KCS_DATA + byte] >> ((frame & 1u) ? 7u - at : at)) & 1u;
}

/* A pilot tone, then each bit as pulses of its length (a zero's and a
 * one's counts in the high and low nibbles of 0Eh, 0: 16). Cursor: in
 * DATA, `position` the bit, `count` its pulses played. */
static bool kcs_segment(Tape *t, const uint8_t *p, size_t size, Segment *s)
{
    TapeCursor *c = &t->cursor;
    unsigned frame = p[0x0F];
    size_t bits = (size - KCS_DATA) * ((frame >> 6) + 8u + ((frame >> 3) & 3u));
    for (;;) {
        switch (c->stage) {
        case STAGE_START:
            c->stage = STAGE_PILOT;
            c->count = u16(p + 8);
            break;
        case STAGE_PILOT:
            if (c->count > 0) {
                c->count--;
                s->duration = u16(p + 6);
                s->action = TOGGLE;
                return true;
            }
            c->stage = STAGE_DATA;
            c->position = 0;
            break;
        case STAGE_DATA:
            if (c->position < bits) {
                unsigned one = kcs_bit(p, c->position);
                unsigned pulses = one ? p[0x0E] & 0x0Fu : p[0x0E] >> 4;
                s->duration = one ? u16(p + 0x0C) : u16(p + 0x0A);
                s->action = TOGGLE;
                if (++c->count >= (pulses ? pulses : 16u)) {
                    c->count = 0;
                    c->position++;
                }
                return true;
            }
            c->stage = STAGE_PAUSE;
            break;
        default:
            return pause_segment(t, u16(p + 4), s);
        }
    }
}

/* The tables and streams of blocks 18h and 19h fit in their bodies. */
static bool tzx_body_valid(uint8_t id, const uint8_t *p, size_t size)
{
    if (id == 0x18) {
        return size >= CSW_PULSES;
    }
    if (id == 0x2B) {
        return size >= 5;
    }
    if (id == 0x4B) {
        return size >= KCS_DATA;
    }
    if (id == 0x19) {
        uint64_t pilot_alphabet, data_alphabet, pilots, symbols, end;
        if (size < 18) {
            return false;
        }
        pilots = u32(p + 6);
        symbols = u32(p + 12);
        pilot_alphabet = p[11] ? p[11] : 256u;
        data_alphabet = p[17] ? p[17] : 256u;
        end = 18;
        end += pilots ? pilot_alphabet * (1u + 2u * p[10]) : 0u;
        end += pilots * 3u;
        end += symbols ? data_alphabet * (1u + 2u * p[16]) : 0u;
        end += (symbols * bits_per_symbol((unsigned)data_alphabet) + 7u) / 8u;
        return end <= size;
    }
    return true;
}

/* ---- Control blocks ----------------------------------------------------------------- */

static void jump(Tape *t, int relative)
{
    long target = (long)t->cursor.block + relative;
    enter_block(t, target < 0 ? 0u : (size_t)target);
}

static void call_sequence(Tape *t, const uint8_t *p)
{
    size_t i, count = u16(p);
    t->call_count = 0;
    for (i = 0; i < count && i < TAPE_MAX_CALLS; i++) {
        long target = (long)t->cursor.block + (int16_t)u16(p + 2 + 2 * i);
        t->calls[t->call_count++] = target < 0 ? 0u : (size_t)target;
    }
    t->call_return = t->cursor.block + 1;
    t->call_next = 0;
    if (t->call_count == 0) {
        next_block(t);
    } else {
        enter_block(t, t->calls[0]);
    }
}

static void call_return(Tape *t)
{
    if (t->call_count == 0) {
        next_block(t);
        return;
    }
    t->call_next++;
    if (t->call_next < t->call_count) {
        enter_block(t, t->calls[t->call_next]);
    } else {
        t->call_count = 0;
        enter_block(t, t->call_return);
    }
}

/* The next segment; false when the tape stops (a stop block or its end). */
static bool next_segment(Tape *t, Segment *s)
{
    unsigned guard = 0;
    while (t->cursor.block < t->block_count) {
        const TapeBlock *b = &t->blocks[t->cursor.block];
        const uint8_t *p = t->data + b->offset;
        DataBlock d;
        if (++guard > 4u * t->block_count + 16u) {
            return false;                    /* jumps in a circle: nothing to play */
        }
        if (t->format == TAPE_C64_TAP) {
            return c64_segment(t, s);
        }
        switch (b->id) {
        case 0x10: case 0x11: case 0x14:
            data_block(t, b, &d);
            if (data_segment(t, &d, s)) {
                return true;
            }
            break;
        case 0x12:
            if (t->cursor.stage == STAGE_START) {
                t->cursor.stage = STAGE_PILOT;
                t->cursor.count = u16(p + 2);
            }
            if (t->cursor.count > 0) {
                t->cursor.count--;
                s->duration = u16(p);
                s->action = TOGGLE;
                return true;
            }
            next_block(t);
            break;
        case 0x13:
            if (t->cursor.position < p[0]) {
                s->duration = u16(p + 1 + 2 * t->cursor.position);
                s->action = TOGGLE;
                t->cursor.position++;
                return true;
            }
            next_block(t);
            break;
        case 0x15:
            if (direct_segment(t, p, b->size, s)) {
                return true;
            }
            break;
        case 0x18:
            if (csw_segment(t, p, b->size, s)) {
                return true;
            }
            break;
        case 0x19:
            if (generalized_segment(t, p, s)) {
                return true;
            }
            break;
        case 0x4B:
            if (kcs_segment(t, p, b->size, s)) {
                return true;
            }
            break;
        case 0x20:
            if (u16(p) == 0) {
                next_block(t);
                return false;                /* stop the tape */
            }
            if (pause_segment(t, u16(p), s)) {
                return true;
            }
            break;
        case 0x2A:
            next_block(t);
            if (t->mode_48k) {
                return false;                /* stop the tape */
            }
            break;
        case 0x2B:
            next_block(t);
            s->duration = 0;
            s->action = p[4] ? HIGH : LOW;
            return true;
        case 0x23: jump(t, (int16_t)u16(p)); break;
        case 0x24:
            t->loop_count = u16(p);
            t->loop_block = t->cursor.block + 1;
            next_block(t);
            break;
        case 0x25:
            if (t->loop_count > 1) {
                t->loop_count--;
                enter_block(t, t->loop_block);
            } else {
                t->loop_count = 0;
                next_block(t);
            }
            break;
        case 0x26: call_sequence(t, p); break;
        case 0x27: call_return(t); break;
        default: next_block(t); break;     /* information, groups, glue */
        }
    }
    return false;
}

/* ---- API ------------------------------------------------------------------------------ */

CoreStatus tape_open(Tape *t, const uint8_t *data, size_t size, uint32_t machine_hz,
                     CoreError *error)
{
    CoreStatus status;
    memset(t, 0, sizeof *t);
    t->format = size >= TZX_HEADER && memcmp(data, "ZXTape!\x1A", 8) == 0 ? TAPE_TZX
                : size >= 12u && memcmp(data, TAPE_C64_SIGNATURE, 12) == 0  ? TAPE_C64_TAP
                                                                       : TAPE_ZX_TAP;
    t->data = (uint8_t *)core_alloc(size ? size : 1);
    memcpy(t->data, data, size);
    t->size = size;
    t->hz = TAPE_HZ;
    t->mode_48k = true;
    status = t->format == TAPE_TZX       ? index_tzx(t, error)
             : t->format == TAPE_C64_TAP ? tape_c64_open(t, error)
                                         : index_tap(t, error);
    emu_clock_init(&t->clock, t->hz, 1, machine_hz);
    if (status == CORE_STATUS_OK && t->format == TAPE_TZX) {
        status = unpack_tzx(t, error);
    }
    if (status != CORE_STATUS_OK) {
        tape_close(t);
    }
    return status;
}

/* The ZX81's signal (the TZX specification's 19h example): a bit is pulses of
 * 150 µs up and 150 µs down, four for a 0 and nine for a 1, then 1300 µs quiet. */
#define ZX81_HALF      525u
#define ZX81_GAP       4550u
#define ZX81_PULSES    18u          /* the most a symbol has (a 1's halves) */
#define ZX81_LEAD_MS   1000u        /* quiet before the program (the ZX80's LOAD waits 0.48 s) */
#define ZX81_PAUSE_MS  1000u

static uint8_t *put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}

static uint8_t *put32(uint8_t *p, uint32_t v)
{
    return put16(put16(p, v & 0xFFFFu), v >> 16);
}

/* A symbol of `halves` pulses' halves, the last one's quiet after it. */
static uint8_t *zx81_symbol(uint8_t *p, unsigned halves)
{
    unsigned i;
    *p++ = 0;                                            /* each half toggles the level */
    for (i = 0; i < ZX81_PULSES; i++) {
        p = put16(p, i + 1u < halves ? ZX81_HALF : i + 1u == halves ? ZX81_HALF + ZX81_GAP : 0u);
    }
    return p;
}

CoreStatus tape_open_zx81(Tape *t, const uint8_t *data, size_t size, const uint8_t *name,
                          size_t name_size, uint32_t machine_hz, CoreError *error)
{
    size_t bytes = name_size + size, body = 18u + 2u * (1u + 2u * ZX81_PULSES) + bytes;
    size_t total = TZX_HEADER + 3u + 1u + 4u + body;
    uint8_t *tzx = (uint8_t *)core_alloc(total), *p = tzx;
    CoreStatus status;
    memcpy(p, "ZXTape!\x1A\x01\x14", TZX_HEADER);
    p += TZX_HEADER;
    *p++ = 0x20;                                         /* quiet first */
    p = put16(p, ZX81_LEAD_MS);
    *p++ = 0x19;
    p = put32(p, (uint32_t)body);
    p = put16(p, ZX81_PAUSE_MS);
    p = put32(p, 0);                                     /* no pilot */
    *p++ = 0;
    *p++ = 0;
    p = put32(p, (uint32_t)(bytes * 8u));
    *p++ = ZX81_PULSES;
    *p++ = 2;
    p = zx81_symbol(p, 8);
    p = zx81_symbol(p, 18);
    memcpy(p, name, name_size);
    memcpy(p + name_size, data, size);
    status = tape_open(t, tzx, total, machine_hz, error);
    core_free(tzx);
    return status;
}

void tape_close(Tape *t)
{
    core_free(t->data);
    core_free(t->blocks);
    memset(t, 0, sizeof *t);
}

static EmuTime machine_time(const Tape *t, uint64_t tape_time)
{
    return t->start + emu_clock_time(&t->clock, tape_time);
}

void tape_play(Tape *t, EmuTime now)
{
    EmuTime elapsed;
    if (t->playing || !tape_loaded(t)) {
        return;
    }
    /* go on from where it stopped: tape time `tape_time` is now */
    elapsed = emu_clock_time(&t->clock, t->tape_time);
    t->start = now >= elapsed ? now - elapsed : 0;
    t->playing = true;
}

void tape_stop(Tape *t, EmuTime now)
{
    if (!t->playing) {
        return;
    }
    tape_level(t, now);
    t->tape_time = emu_clock_ticks(&t->clock, now - t->start);
    if (t->tape_time > t->edge_tape) {
        t->tape_time = t->edge_tape;
    }
    t->playing = false;
    t->level = false;
}

void tape_rewind(Tape *t)
{
    tape_seek(t, 0);
}

void tape_seek(Tape *t, size_t block)
{
    t->playing = false;
    t->level = false;
    t->edge_tape = 0;
    t->tape_time = 0;
    t->loop_count = 0;
    t->call_count = 0;
    enter_block(t, block < t->block_count ? block : t->block_count);
}

bool tape_level(Tape *t, EmuTime now)
{
    while (t->playing && machine_time(t, t->edge_tape) <= now) {
        Segment s;
        if (!next_segment(t, &s)) {
            t->tape_time = t->edge_tape;
            t->playing = false;
            t->level = false;
            break;
        }
        switch (s.action) {
        case TOGGLE: t->level = !t->level; break;
        case LOW: t->level = false; break;
        case HIGH: t->level = true; break;
        default: break;
        }
        t->edge_tape += s.duration;
    }
    return t->level;
}

EmuTime tape_next_edge(const Tape *t)
{
    return t->playing ? machine_time(t, t->edge_tape) : EMU_TIME_NEVER;
}

size_t tape_c64_position(const Tape *t)
{
    return t->cursor.stage == STAGE_START ? tape_c64_block_start(t, t->cursor.block)
                                          : t->cursor.position;
}

void tape_c64_seek(Tape *t, size_t at)
{
    size_t block = 0;
    tape_seek(t, 0);
    while (block + 1u < t->block_count && at >= tape_c64_block_start(t, block + 1u)) {
        block++;
    }
    t->cursor.block = at < t->c64_length ? block : t->block_count;
    t->cursor.position = CORE_MIN(at, t->c64_length);
    t->cursor.stage = STAGE_SYNC2;
}

bool tape_block_unstarted(const Tape *t)
{
    return t->cursor.block < t->block_count &&
           (t->cursor.stage == STAGE_START || t->cursor.stage == STAGE_PILOT ||
            tape_block_quiet(t, t->cursor.block));
}

bool tape_standard_block(const Tape *t, const uint8_t **bytes, size_t *length)
{
    DataBlock d;
    const TapeBlock *b;
    if (!tape_block_unstarted(t)) {
        return false;
    }
    b = &t->blocks[t->cursor.block];
    if (b->id != 0x10 || !data_block(t, b, &d)) {
        return false;
    }
    *bytes = d.data;
    *length = d.length;
    return true;
}

bool tape_block_bytes(const Tape *t, size_t index, const uint8_t **bytes, size_t *length)
{
    DataBlock d;
    if (index < t->block_count && t->blocks[index].id == 0x19) {
        Generalized g;
        generalized(t->data + t->blocks[index].offset, &g);
        if (g.pilots != 0 || g.data_alphabet != 2u || g.data_symbols % 8u != 0) {
            return false;
        }
        *bytes = g.data_stream;
        *length = g.data_symbols / 8u;
        return true;
    }
    if (index < t->block_count && t->blocks[index].id == 0x4B) {
        *bytes = t->data + t->blocks[index].offset + KCS_DATA;
        *length = t->blocks[index].size - KCS_DATA;
        return true;
    }
    if (index >= t->block_count || !data_block(t, &t->blocks[index], &d)) {
        return false;
    }
    *bytes = d.data;
    *length = d.length;
    return true;
}

bool tape_block_quiet(const Tape *t, size_t index)
{
    static const uint8_t QUIET[] = { 0x20, 0x21, 0x22, 0x2B, 0x30, 0x31, 0x32, 0x33, 0x34,
                                     0x35, 0x5A };
    size_t i;
    for (i = 0; index < t->block_count && i < CORE_ARRAY_COUNT(QUIET); i++) {
        if (t->blocks[index].id == QUIET[i]) {
            return true;
        }
    }
    return false;
}

void tape_go_to_block(Tape *t, size_t index, EmuTime now)
{
    enter_block(t, CORE_MIN(index, t->block_count));
    t->level = false;
    t->edge_tape = 0;
    t->tape_time = 0;
    t->start = now;
}

/* ---- Describing blocks ----------------------------------------------------------------- */

typedef enum Detail {
    DETAIL_NONE,
    DETAIL_DATA,      /* a header's file, or the bytes */
    DETAIL_PULSES,    /* 12h: pulses of the tone */
    DETAIL_PAUSE,     /* 20h: ms, or the stop */
    DETAIL_TEXT,      /* a length byte at `text_at`, then the text */
    DETAIL_JUMP,      /* 23h: a relative block */
    DETAIL_TIMES,     /* 24h: repetitions */
    DETAIL_LEVEL      /* 2Bh: the level */
} Detail;

/* The blocks' names as the TZX specification (1.20) gives them. */
static const struct BlockName {
    uint8_t     id;
    const char *name;
    uint8_t     detail;     /* Detail */
    uint8_t     text_at;    /* DETAIL_TEXT: the length byte's offset in the body */
} BLOCK_NAMES[] = {
    { 0x10, "Standard speed data", DETAIL_DATA, 0 },
    { 0x11, "Turbo speed data", DETAIL_DATA, 0 },
    { 0x12, "Pure tone", DETAIL_PULSES, 0 },
    { 0x13, "Pulse sequence", DETAIL_NONE, 0 },
    { 0x14, "Pure data", DETAIL_DATA, 0 },
    { 0x15, "Direct recording", DETAIL_NONE, 0 },
    { 0x16, "C64 ROM type data", DETAIL_NONE, 0 },
    { 0x17, "C64 turbo tape data", DETAIL_NONE, 0 },
    { 0x18, "CSW recording", DETAIL_NONE, 0 },
    { 0x19, "Generalized data", DETAIL_NONE, 0 },
    { 0x20, "Pause", DETAIL_PAUSE, 0 },
    { 0x21, "Group start", DETAIL_TEXT, 0 },
    { 0x22, "Group end", DETAIL_NONE, 0 },
    { 0x23, "Jump to block", DETAIL_JUMP, 0 },
    { 0x24, "Loop start", DETAIL_TIMES, 0 },
    { 0x25, "Loop end", DETAIL_NONE, 0 },
    { 0x26, "Call sequence", DETAIL_NONE, 0 },
    { 0x27, "Return from sequence", DETAIL_NONE, 0 },
    { 0x28, "Select block", DETAIL_NONE, 0 },
    { 0x2A, "Stop the tape if in 48K mode", DETAIL_NONE, 0 },
    { 0x2B, "Set signal level", DETAIL_LEVEL, 0 },
    { 0x30, "Text description", DETAIL_TEXT, 0 },
    { 0x31, "Message", DETAIL_TEXT, 1 },
    { 0x32, "Archive info", DETAIL_NONE, 0 },
    { 0x33, "Hardware type", DETAIL_NONE, 0 },
    { 0x34, "Emulation info", DETAIL_NONE, 0 },
    { 0x35, "Custom info", DETAIL_NONE, 0 },
    { 0x40, "Snapshot", DETAIL_NONE, 0 },
    { 0x4B, "Kansas City Standard data", DETAIL_NONE, 0 },
    { 0x5A, "Glue", DETAIL_NONE, 0 },
};

/* The kinds of file a header block names, as the ROM prints them. */
static const char *const FILE_TYPES[4] = { "Program", "Number array", "Character array",
                                           "Bytes" };

#define HEADER_LENGTH 19u   /* flag, type, 10 name characters, 3 words, checksum */

/* Appends `n` bytes of `text` as printable ASCII ('?' for the others). */
static void append_text(char *out, size_t size, const uint8_t *text, size_t n)
{
    size_t at = strlen(out), i;
    for (i = 0; i < n && at + 1 < size; i++) {
        out[at++] = text[i] >= 0x20 && text[i] < 0x7F ? (char)text[i] : '?';
    }
    out[at] = '\0';
}

static void data_detail(const Tape *t, const TapeBlock *b, char *out, size_t size)
{
    DataBlock d;
    size_t at;
    if (!data_block(t, b, &d)) {
        return;
    }
    if (d.length == HEADER_LENGTH && d.data[0] == 0x00 && d.data[1] < 4) {
        at = strlen(out);
        snprintf(out + at, size - at, ": %s: ", FILE_TYPES[d.data[1]]);
        append_text(out, size, d.data + 2, 10);
        return;
    }
    at = strlen(out);
    snprintf(out + at, size - at, ": %zu bytes", d.length);
}

void tape_describe(const Tape *t, size_t index, char *out, size_t size)
{
    const TapeBlock *b;
    const uint8_t *p;
    const struct BlockName *name = NULL;
    size_t i, at;
    if (size == 0) {
        return;
    }
    out[0] = '\0';
    if (index >= t->block_count) {
        return;
    }
    b = &t->blocks[index];
    p = t->data + b->offset;
    if (t->format == TAPE_C64_TAP) {
        tape_c64_describe(t, index, out, size);
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(BLOCK_NAMES); i++) {
        if (BLOCK_NAMES[i].id == b->id) {
            name = &BLOCK_NAMES[i];
        }
    }
    if (name == NULL) {
        snprintf(out, size, "Block %02Xh", b->id);
        return;
    }
    snprintf(out, size, "%s", name->name);
    at = strlen(out);
    switch ((Detail)name->detail) {
    case DETAIL_DATA: data_detail(t, b, out, size); break;
    case DETAIL_PULSES: snprintf(out + at, size - at, ": %u pulses", (unsigned)u16(p + 2)); break;
    case DETAIL_PAUSE:
        snprintf(out + at, size - at, u16(p) == 0 ? ": stop the tape" : ": %u ms",
                 (unsigned)u16(p));
        break;
    case DETAIL_TEXT:
        if (b->size > name->text_at) {
            size_t n = p[name->text_at];
            snprintf(out + at, size - at, ": ");
            append_text(out, size, p + name->text_at + 1,
                        CORE_MIN(n, b->size - name->text_at - 1u));
        }
        break;
    case DETAIL_JUMP: snprintf(out + at, size - at, ": %+d", (int)(int16_t)u16(p)); break;
    case DETAIL_TIMES: snprintf(out + at, size - at, ": %u times", (unsigned)u16(p)); break;
    case DETAIL_LEVEL: snprintf(out + at, size - at, p[4] ? ": high" : ": low"); break;
    default: break;
    }
}
