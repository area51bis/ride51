/*
 * zxformat/zxformat_scl.c - SCL (see zxformat_scl.h).
 */
#include "zxformat/zxformat_scl.h"

#include "core/alloc.h"
#include "zxformat/zxformat_trd.h"

#include <string.h>

#define SIGNATURE      "SINCLAIR"
#define HEADER         9u        /* the signature and the count */
#define CATALOGUE_ENTRY 16u      /* TRD's: the SCL's 14, first sector, first track */
#define INFO_FREE_SECTOR 0xE1u
#define INFO_FREE_TRACK  0xE2u
#define INFO_FILES       0xE4u
#define INFO_FREE        0xE5u
#define ENTRY_SECTORS  13u
#define ENTRY_SECTOR   14u
#define ENTRY_TRACK    15u
#define ENTRY_END      0x00u     /* a name's first byte: no more entries */
#define ENTRY_DELETED  0x01u     /* ... a deleted file */

static uint32_t sum(const uint8_t *bytes, size_t size)
{
    uint32_t total = 0;
    size_t i;
    for (i = 0; i < size; i++) {
        total += bytes[i];
    }
    return total;
}

CoreStatus zxformat_scl_to_trd(const uint8_t *scl, size_t size, uint8_t **trd, size_t *trd_size,
                               CoreError *error)
{
    ZxFormatTrdGeometry g = { 80, 2 };
    unsigned files, i, used = 0, total = (80u * 2u - 1u) * ZXFORMAT_TRD_SECTORS;
    size_t data;
    uint8_t *out, *info;
    if (size < HEADER || memcmp(scl, SIGNATURE, 8) != 0) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "SCL: no \"SINCLAIR\" signature");
    }
    files = scl[8];
    data = HEADER + (size_t)files * ZXFORMAT_SCL_ENTRY;
    if (files == 0 || files > ZXFORMAT_SCL_MOST || size < data) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "SCL: %u files in %zu bytes", files, size);
    }
    for (i = 0; i < files; i++) {
        used += scl[HEADER + i * ZXFORMAT_SCL_ENTRY + ENTRY_SECTORS];
    }
    if (used > total || size < data + (size_t)used * ZXFORMAT_TRD_SECTOR_SIZE) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "SCL: %u sectors of files (a disk holds %u) in %zu bytes", used,
                              total, size);
    }
    *trd_size = zxformat_trd_size(&g);
    out = (uint8_t *)core_alloc(*trd_size);
    zxformat_trd_blank(out, &g, NULL);
    used = 0;
    for (i = 0; i < files; i++) {
        uint8_t *entry = out + i * CATALOGUE_ENTRY;
        unsigned sectors = scl[HEADER + i * ZXFORMAT_SCL_ENTRY + ENTRY_SECTORS];
        unsigned first = ZXFORMAT_TRD_SECTORS + used;           /* from track 1 */
        memcpy(entry, scl + HEADER + i * ZXFORMAT_SCL_ENTRY, ZXFORMAT_SCL_ENTRY);
        entry[ENTRY_SECTOR] = (uint8_t)(first % ZXFORMAT_TRD_SECTORS);
        entry[ENTRY_TRACK] = (uint8_t)(first / ZXFORMAT_TRD_SECTORS);
        memcpy(out + (size_t)first * ZXFORMAT_TRD_SECTOR_SIZE,
               scl + data + (size_t)used * ZXFORMAT_TRD_SECTOR_SIZE,
               (size_t)sectors * ZXFORMAT_TRD_SECTOR_SIZE);
        used += sectors;
    }
    info = out + ZXFORMAT_TRD_INFO;
    info[INFO_FREE_SECTOR] = (uint8_t)((ZXFORMAT_TRD_SECTORS + used) % ZXFORMAT_TRD_SECTORS);
    info[INFO_FREE_TRACK] = (uint8_t)((ZXFORMAT_TRD_SECTORS + used) / ZXFORMAT_TRD_SECTORS);
    info[INFO_FILES] = (uint8_t)files;
    info[INFO_FREE] = (uint8_t)(total - used);
    info[INFO_FREE + 1] = (uint8_t)((total - used) >> 8);
    *trd = out;
    return CORE_STATUS_OK;
}

CoreStatus zxformat_trd_to_scl(const uint8_t *trd, size_t size, uint8_t **scl, size_t *scl_size,
                               CoreError *error)
{
    ZxFormatTrdGeometry g;
    unsigned i, files = 0;
    size_t at, total = HEADER + 4u;
    uint8_t *out;
    uint32_t check;
    if (!zxformat_trd_geometry(trd, size, &g) || size < ZXFORMAT_TRD_TRACK_SIZE ||
        trd[ZXFORMAT_TRD_INFO + 0xE7u] != ZXFORMAT_TRD_ID) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "SCL: the disk is not a TR-DOS disk (no catalogue)");
    }
    for (i = 0; i < ZXFORMAT_SCL_MOST && trd[i * CATALOGUE_ENTRY] != ENTRY_END; i++) {
        const uint8_t *entry = trd + i * CATALOGUE_ENTRY;
        size_t first = (size_t)entry[ENTRY_TRACK] * ZXFORMAT_TRD_SECTORS + entry[ENTRY_SECTOR];
        if (entry[0] == ENTRY_DELETED) {
            continue;
        }
        if ((first + entry[ENTRY_SECTORS]) * ZXFORMAT_TRD_SECTOR_SIZE > size) {
            return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                  "SCL: file %u's sectors lie past the disk", i + 1u);
        }
        total += ZXFORMAT_SCL_ENTRY + (size_t)entry[ENTRY_SECTORS] * ZXFORMAT_TRD_SECTOR_SIZE;
        files++;
    }
    out = (uint8_t *)core_alloc(total);
    memcpy(out, SIGNATURE, 8);
    out[8] = (uint8_t)files;
    at = HEADER;
    for (i = 0; i < ZXFORMAT_SCL_MOST && trd[i * CATALOGUE_ENTRY] != ENTRY_END; i++) {
        if (trd[i * CATALOGUE_ENTRY] != ENTRY_DELETED) {
            memcpy(out + at, trd + i * CATALOGUE_ENTRY, ZXFORMAT_SCL_ENTRY);
            at += ZXFORMAT_SCL_ENTRY;
        }
    }
    for (i = 0; i < ZXFORMAT_SCL_MOST && trd[i * CATALOGUE_ENTRY] != ENTRY_END; i++) {
        const uint8_t *entry = trd + i * CATALOGUE_ENTRY;
        size_t first = (size_t)entry[ENTRY_TRACK] * ZXFORMAT_TRD_SECTORS + entry[ENTRY_SECTOR];
        size_t length = (size_t)entry[ENTRY_SECTORS] * ZXFORMAT_TRD_SECTOR_SIZE;
        if (entry[0] != ENTRY_DELETED) {
            memcpy(out + at, trd + first * ZXFORMAT_TRD_SECTOR_SIZE, length);
            at += length;
        }
    }
    check = sum(out, at);
    out[at] = (uint8_t)check;
    out[at + 1] = (uint8_t)(check >> 8);
    out[at + 2] = (uint8_t)(check >> 16);
    out[at + 3] = (uint8_t)(check >> 24);
    *scl = out;
    *scl_size = total;
    return CORE_STATUS_OK;
}
