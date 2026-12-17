/*
 * emu/atari/atari_xex.c - XEX programs (see atari_xex.h).
 */
#include "emu/atari/atari_xex.h"

static uint16_t word(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

bool atari_xex_segment(const uint8_t *xex, size_t size, size_t *pos, AtariXexSegment *seg)
{
    size_t at = *pos, length;
    if (at + 2u <= size && word(xex + at) == 0xFFFFu) {
        at += 2u;
    }
    if (at + 4u > size || word(xex + at + 2u) < word(xex + at)) {
        return false;
    }
    seg->start = word(xex + at);
    seg->end = word(xex + at + 2u);
    at += 4u;
    length = (size_t)(seg->end - seg->start) + 1u;
    seg->bytes = xex + at;
    seg->size = CORE_MIN(length, size - at);
    *pos = at + seg->size;
    return true;
}

bool atari_xex_check(const uint8_t *xex, size_t size, CoreError *err)
{
    AtariXexSegment seg;
    size_t pos = 0;
    if (size < 6u || word(xex) != 0xFFFFu || !atari_xex_segment(xex, size, &pos, &seg)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "not an Atari program (XEX)");
        return false;
    }
    return true;
}
