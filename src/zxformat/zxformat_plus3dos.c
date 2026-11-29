/*
 * zxformat/zxformat_plus3dos.c - A +3DOS disk with files (see
 * zxformat_plus3dos.h).
 */
#include "zxformat/zxformat_plus3dos.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define CYLINDERS     40u
#define SECTORS       9u
#define SECTOR        512u
#define SIZE_CODE     2u
#define GAP3          0x52u
#define FILLER        0xE5u
#define RESERVED      1u                         /* tracks before the blocks */
#define BLOCK         1024u
#define BLOCKS        ((CYLINDERS - RESERVED) * SECTORS * SECTOR / BLOCK)   /* 175 */
#define DIR_BLOCKS    2u
#define ENTRY         32u
#define EXTENT_BLOCKS 16u                        /* a directory entry's */
#define RECORD        128u
#define HEADER        128u                       /* +3DOS's, before a file's bytes */

#define DISK_HEADER   256u
#define TRACK_HEADER  256u
#define TRACK_BYTES   (TRACK_HEADER + SECTORS * SECTOR)

/* The disk's bytes in logical order: track by track, sectors 1-9. */
static uint8_t *block_at(uint8_t *disk, unsigned block)
{
    return disk + ((size_t)RESERVED * SECTORS * SECTOR) + (size_t)block * BLOCK;
}

/* File f's 128-byte header and bytes, `bytes` of them in all. */
static void put_file(const ZxFormatPlus3File *f, uint8_t *out, size_t bytes)
{
    unsigned i, sum = 0;
    memset(out, 0, HEADER);
    memcpy(out, "PLUS3DOS", 8);
    out[8] = 0x1A;
    out[9] = 1;                                                    /* issue */
    out[10] = 0;                                                   /* version */
    core_put_le32(out + 11, (uint32_t)bytes);
    out[15] = f->type;
    core_put_le16(out + 16, (uint16_t)f->length);
    core_put_le16(out + 18, f->param1);
    core_put_le16(out + 20, f->param2);
    for (i = 0; i < HEADER - 1u; i++) {
        sum += out[i];
    }
    out[HEADER - 1u] = (uint8_t)sum;
    memcpy(out + HEADER, f->data, f->length);
}

static unsigned entries_of(size_t bytes);

/* File f's directory entries from `entry` (one an extent of 16 KB), its blocks from
 * `*block`. */
static void put_entries(const ZxFormatPlus3File *f, uint8_t *dir, unsigned entry,
                        unsigned *block, size_t bytes)
{
    unsigned extent, extents = entries_of(bytes);
    for (extent = 0; extent < extents; extent++) {
        uint8_t *e = dir + (size_t)(entry + extent) * ENTRY;
        size_t here = CORE_MIN(bytes - (size_t)extent * EXTENT_BLOCKS * BLOCK,
                               (size_t)EXTENT_BLOCKS * BLOCK);
        unsigned b, blocks = (unsigned)((here + BLOCK - 1u) / BLOCK);
        memset(e, 0, ENTRY);
        memset(e + 1, ' ', 11);
        memcpy(e + 1, f->name, strlen(f->name));
        e[12] = (uint8_t)(extent & 0x1Fu);                         /* EX */
        e[14] = (uint8_t)(extent >> 5);                            /* S2 */
        e[15] = (uint8_t)((here + RECORD - 1u) / RECORD);          /* RC */
        for (b = 0; b < blocks; b++) {
            e[16 + b] = (uint8_t)(*block)++;
        }
    }
}

static size_t file_bytes(const ZxFormatPlus3File *f)
{
    return HEADER + f->length;
}

static unsigned entries_of(size_t bytes)
{
    return (unsigned)CORE_MAX((bytes + EXTENT_BLOCKS * BLOCK - 1u) / (EXTENT_BLOCKS * BLOCK),
                              (size_t)1u);
}

/* The logical disk (tracks' sectors in order) as a standard DSK. */
static uint8_t *make_dsk(const uint8_t *disk, size_t *size)
{
    uint8_t *dsk;
    unsigned c, s;
    *size = DISK_HEADER + (size_t)CYLINDERS * TRACK_BYTES;
    dsk = (uint8_t *)core_alloc_zero(*size);
    memcpy(dsk, "MV - CPCEMU Disk-File\r\nDisk-Info\r\n", 34);
    memcpy(dsk + 0x22, "RIDE51", 6);
    dsk[0x30] = CYLINDERS;
    dsk[0x31] = 1;
    core_put_le16(dsk + 0x32, (uint16_t)TRACK_BYTES);
    for (c = 0; c < CYLINDERS; c++) {
        uint8_t *t = dsk + DISK_HEADER + (size_t)c * TRACK_BYTES;
        memcpy(t, "Track-Info\r\n", 12);
        t[0x10] = (uint8_t)c;
        t[0x14] = SIZE_CODE;
        t[0x15] = SECTORS;
        t[0x16] = GAP3;
        t[0x17] = FILLER;
        for (s = 0; s < SECTORS; s++) {
            uint8_t *info = t + 0x18 + s * 8u;
            info[0] = (uint8_t)c;
            info[2] = (uint8_t)(s + 1u);
            info[3] = SIZE_CODE;
        }
        memcpy(t + TRACK_HEADER, disk + (size_t)c * SECTORS * SECTOR, SECTORS * SECTOR);
    }
    return dsk;
}

CoreStatus zxformat_plus3dos_dsk(const ZxFormatPlus3File *files, unsigned count, uint8_t **dsk,
                                 size_t *size, CoreError *error)
{
    size_t disk_size = (size_t)CYLINDERS * SECTORS * SECTOR;
    unsigned entries = 0, blocks = DIR_BLOCKS, i, entry = 0, block = DIR_BLOCKS;
    uint8_t *disk;
    for (i = 0; i < count; i++) {
        size_t bytes = file_bytes(&files[i]);
        entries += entries_of(bytes);
        blocks += (unsigned)((bytes + BLOCK - 1u) / BLOCK);
    }
    if (entries > ZXFORMAT_PLUS3DOS_ENTRIES) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "+3DOS: the files need %u directory entries (a disk has %u)",
                              entries, ZXFORMAT_PLUS3DOS_ENTRIES);
    }
    if (blocks > BLOCKS) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "+3DOS: the files need %u KB (a disk holds %u)", blocks - DIR_BLOCKS,
                              BLOCKS - DIR_BLOCKS);
    }
    disk = (uint8_t *)core_alloc(disk_size);
    memset(disk, FILLER, disk_size);
    for (i = 0; i < count; i++) {
        const ZxFormatPlus3File *f = &files[i];
        size_t bytes = file_bytes(f);
        put_file(f, block_at(disk, block), bytes);
        put_entries(f, block_at(disk, 0), entry, &block, bytes);
        entry += entries_of(bytes);
    }
    *dsk = make_dsk(disk, size);
    core_free(disk);
    return CORE_STATUS_OK;
}
