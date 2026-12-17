/*
 * emu/c64/c64_t64.c - T64 files (see c64_t64.h).
 */
#include "emu/c64/c64_t64.h"

#include "core/alloc.h"

#include <string.h>

#define HEADER     0x40u
#define ENTRY      0x20u
#define ENTRIES    0x22u      /* the directory's entries */
#define FILE_ENTRY 1u         /* an entry's kind: a file */

static uint32_t u16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t u32(const uint8_t *p)
{
    return u16(p) | u16(p + 2) << 16;
}

CoreStatus c64_t64_program(const uint8_t *data, size_t size, uint8_t **prg, size_t *prg_size,
                           CoreError *error)
{
    size_t entries, i, offset = 0, limit, length;
    uint32_t start = 0, end = 0;
    bool found = false;
    if (size < HEADER || memcmp(data, "C64", 3) != 0) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "T64: not a tape archive");
    }
    entries = u16(data + ENTRIES);
    entries = CORE_MIN(entries, (size - HEADER) / ENTRY);
    for (i = 0; i < entries && !found; i++) {
        const uint8_t *e = data + HEADER + i * ENTRY;
        if (e[0] == FILE_ENTRY && u32(e + 8) < size) {
            start = u16(e + 2);
            end = u16(e + 4);
            offset = u32(e + 8);
            found = true;
        }
    }
    if (!found) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "T64: no file in it");
    }
    limit = size;                                   /* the next file's bytes, or the end */
    for (i = 0; i < entries; i++) {
        size_t at = u32(data + HEADER + i * ENTRY + 8);
        if (data[HEADER + i * ENTRY] != 0 && at > offset && at < limit) {
            limit = at;
        }
    }
    length = end > start ? end - start : limit - offset;
    length = CORE_MIN(length, limit - offset);
    if (length == 0 || start + length > 0x10000u) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "T64: its file is empty");
    }
    *prg = (uint8_t *)core_alloc(length + 2u);
    (*prg)[0] = (uint8_t)start;
    (*prg)[1] = (uint8_t)(start >> 8);
    memcpy(*prg + 2, data + offset, length);
    *prg_size = length + 2u;
    return CORE_STATUS_OK;
}
