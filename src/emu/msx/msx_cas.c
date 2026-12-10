/*
 * emu/msx/msx_cas.c - CAS files and the MSX's tape files (see msx_cas.h).
 */
#include "emu/msx/msx_cas.h"

#include "core/alloc.h"

#include <string.h>

static const uint8_t TZX_HEADER[10] = { 'Z', 'X', 'T', 'a', 'p', 'e', '!', 0x1A, 1, 20 };

/* The 4Bh block's fields (TZX 1.20), in 3.5 MHz T-states. */
#define KCS_FIELDS      0x0Cu       /* the bytes after the length, before the data */
#define PULSE_1200      1458u       /* half a cycle at 1200 Hz */
#define PULSE_2400      729u        /* half a cycle at 2400 Hz */
#define LONG_TONE       16000u      /* pulses */
#define SHORT_TONE      4000u
#define PAUSE_MS        1000u
#define BIT_PULSES      0x24u       /* a 0 two pulses, a 1 four */
#define BYTE_FRAME      0x54u       /* one start bit 0, two stop bits 1, the lowest bit first */

static const struct {
    uint8_t     id;
    MsxTapeFile kind;
} FILE_IDS[] = {
    { FMT_MSX_CAS_BASIC, MSX_TAPE_BASIC },
    { FMT_MSX_CAS_ASCII, MSX_TAPE_ASCII },
    { FMT_MSX_CAS_BINARY, MSX_TAPE_BINARY },
};

static bool header_at(const uint8_t *data, size_t size, size_t at)
{
    return at + FMT_MSX_CAS_MARK <= size &&
           memcmp(data + at, fmt_msx_cas_mark, FMT_MSX_CAS_MARK) == 0;
}

bool msx_cas_is(const uint8_t *data, size_t size)
{
    return header_at(data, size, 0);
}

MsxTapeFile msx_tape_file(const uint8_t *block, size_t length, char *name)
{
    unsigned i, j;
    if (length < FMT_MSX_CAS_ID + FMT_MSX_CAS_NAME) {
        return MSX_TAPE_NONE;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(FILE_IDS); i++) {
        for (j = 0; j < FMT_MSX_CAS_ID && block[j] == FILE_IDS[i].id; j++) {
        }
        if (j == FMT_MSX_CAS_ID) {
            if (name != NULL) {
                memcpy(name, block + FMT_MSX_CAS_ID, FMT_MSX_CAS_NAME);
                name[FMT_MSX_CAS_NAME] = 0;
            }
            return FILE_IDS[i].kind;
        }
    }
    return MSX_TAPE_NONE;
}

static uint8_t *put16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}

/* The next block's start after `at` (the file's end if none). */
static size_t next_header(const uint8_t *data, size_t size, size_t at)
{
    for (at = (at + 7u) & ~(size_t)7u; at < size; at += 8u) {
        if (header_at(data, size, at)) {
            return at;
        }
    }
    return size;
}

CoreStatus msx_cas_to_tzx(const uint8_t *data, size_t size, uint8_t **tzx, size_t *tzx_size,
                          CoreError *error)
{
    size_t at, blocks = 0, total = sizeof TZX_HEADER;
    uint8_t *out, *p;
    for (at = 0; header_at(data, size, at); at = next_header(data, size, at + 1u)) {
        size_t end = next_header(data, size, at + 1u);
        blocks++;
        total += 1u + 4u + KCS_FIELDS + (end - at - FMT_MSX_CAS_MARK);
    }
    if (blocks == 0) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "not a CAS file");
    }
    out = p = (uint8_t *)core_alloc(total);
    memcpy(p, TZX_HEADER, sizeof TZX_HEADER);
    p += sizeof TZX_HEADER;
    for (at = 0; header_at(data, size, at); at = next_header(data, size, at + 1u)) {
        size_t start = at + FMT_MSX_CAS_MARK, end = next_header(data, size, at + 1u);
        size_t length = end - start, body = KCS_FIELDS + length;
        bool header = msx_tape_file(data + start, length, NULL) != MSX_TAPE_NONE;
        *p++ = 0x4B;
        *p++ = (uint8_t)body;
        *p++ = (uint8_t)(body >> 8);
        *p++ = (uint8_t)(body >> 16);
        *p++ = (uint8_t)(body >> 24);
        p = put16(p, PAUSE_MS);
        p = put16(p, PULSE_2400);
        p = put16(p, header ? LONG_TONE : SHORT_TONE);
        p = put16(p, PULSE_1200);
        p = put16(p, PULSE_2400);
        *p++ = BIT_PULSES;
        *p++ = BYTE_FRAME;
        memcpy(p, data + start, length);
        p += length;
    }
    *tzx = out;
    *tzx_size = total;
    return CORE_STATUS_OK;
}
