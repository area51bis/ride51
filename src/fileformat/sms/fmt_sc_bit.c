/*
 * fileformat/sms/fmt_sc_bit.c - The SC-3000's BIT tapes (see fmt_sc_bit.h).
 */
#include "fileformat/sms/fmt_sc_bit.h"

#include "core/alloc.h"
#include "core/str.h"

#include <string.h>

#define TZX_HZ      3500000u                     /* the T-states TZX durations count */
#define PULSE_0     (TZX_HZ / (2u * FMT_SC_BIT_HZ))          /* a 0's half cycle */
#define PULSE_1     (TZX_HZ / (4u * FMT_SC_BIT_HZ))          /* a 1's: twice as fast */
#define SYMBOL_PULSES 4u
#define BLOCK_FIELDS  14u     /* 19h's after its length: pause, pilot, data's counts */

static const uint8_t TZX_HEADER[10] = { 'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1A, 1, 20 };

static void put16(CoreStrBuf *b, unsigned v)
{
    char bytes[2];
    bytes[0] = (char)(uint8_t)v;
    bytes[1] = (char)(uint8_t)(v >> 8);
    core_strbuf_append(b, bytes, 2);
}

static void put32(CoreStrBuf *b, uint32_t v)
{
    put16(b, v & 0xFFFFu);
    put16(b, v >> 16);
}

static void put8(CoreStrBuf *b, unsigned v)
{
    char byte = (char)(uint8_t)v;
    core_strbuf_append(b, &byte, 1);
}

/* A symbol: its edge (0: the level turns) and its pulses, `count` of `length` (the rest 0). */
static void put_symbol(CoreStrBuf *b, unsigned count, unsigned length)
{
    unsigned i;
    put8(b, 0);
    for (i = 0; i < SYMBOL_PULSES; i++) {
        put16(b, i < count ? length : 0u);
    }
}

/* The spaces' silence in milliseconds (at least 1: a pause of 0 would stop the tape). */
static unsigned pause_ms(size_t spaces)
{
    size_t ms = (spaces * 1000u + FMT_SC_BIT_HZ / 2u) / FMT_SC_BIT_HZ;
    return spaces == 0 ? 0u : ms == 0 ? 1u : ms > 0xFFFFu ? 0xFFFFu : (unsigned)ms;
}

/* The generalized data block of `count` bits from data[at...] (spaces and others skipped up
 * to `end`), then `spaces` of silence. */
static void put_block(CoreStrBuf *b, const uint8_t *data, size_t at, size_t end, size_t count,
                      size_t spaces)
{
    size_t bytes = (count + 7u) / 8u, i, n = 0;
    uint8_t packed = 0;
    put8(b, 0x19);
    put32(b, (uint32_t)(BLOCK_FIELDS + 2u * (1u + 2u * SYMBOL_PULSES) + bytes));
    put16(b, pause_ms(spaces));
    put32(b, 0);                       /* no pilot */
    put8(b, 0);
    put8(b, 0);
    put32(b, (uint32_t)count);
    put8(b, SYMBOL_PULSES);
    put8(b, 2);
    put_symbol(b, 2, PULSE_0);
    put_symbol(b, 4, PULSE_1);
    for (i = at; i < end; i++) {
        if (data[i] != '0' && data[i] != '1') {
            continue;
        }
        packed = (uint8_t)(packed | ((data[i] == '1') << (7u - n % 8u)));
        if (++n % 8u == 0) {
            put8(b, packed);
            packed = 0;
        }
    }
    if (n % 8u != 0) {
        put8(b, packed);
    }
}

CoreStatus fmt_sc_bit_to_tzx(const uint8_t *data, size_t size, uint8_t **tzx,
                             size_t *tzx_size, CoreError *error)
{
    CoreStrBuf b;
    size_t at = 0, blocks = 0;
    core_strbuf_init(&b);
    core_strbuf_append(&b, (const char *)TZX_HEADER, sizeof TZX_HEADER);
    while (at < size) {
        size_t start = at, bits = 0, spaces = 0;
        while (at < size && data[at] != ' ') {      /* the bits, then the spaces after them */
            bits += data[at] == '0' || data[at] == '1';
            at++;
        }
        while (at < size && (data[at] == ' ' || (data[at] != '0' && data[at] != '1'))) {
            spaces += data[at] == ' ';
            at++;
        }
        if (bits > 0) {
            put_block(&b, data, start, at, bits, spaces);
            blocks++;
        } else if (spaces > 0) {
            put8(&b, 0x20);
            put16(&b, pause_ms(spaces));
        }
    }
    if (blocks == 0) {
        core_strbuf_fini(&b);
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "not a BIT tape: no bits");
    }
    *tzx_size = b.len;
    *tzx = (uint8_t *)core_strbuf_detach(&b);
    return CORE_STATUS_OK;
}
