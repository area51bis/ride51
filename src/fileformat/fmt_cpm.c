/*
 * fileformat/fmt_cpm.c - A CP/M disk with files (see fmt_cpm.h).
 */
#include "fileformat/fmt_cpm.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define CYLINDERS     40u
#define SECTORS       9u
#define SECTOR        512u
#define SIZE_CODE     2u
#define GAP3          0x52u
#define FILLER        0xE5u
#define BLOCK         1024u
#define DIR_BLOCKS    2u
#define ENTRY         32u
#define EXTENT_BLOCKS 16u                        /* a directory entry's */
#define RECORD        128u

#define DISK_HEADER   256u
#define TRACK_HEADER  256u
#define TRACK_BYTES   (TRACK_HEADER + SECTORS * SECTOR)

static unsigned blocks_of(const FmtCpmFormat *format)
{
    return (CYLINDERS - format->reserved) * SECTORS * SECTOR / BLOCK;
}

/* The disk's bytes in logical order: track by track, its sectors in order. */
static uint8_t *block_at(const FmtCpmFormat *format, uint8_t *disk, unsigned block)
{
    return disk + (size_t)format->reserved * SECTORS * SECTOR + (size_t)block * BLOCK;
}

static size_t file_bytes(const FmtCpmFile *f)
{
    return FMT_CPM_HEADER + f->length;
}

static unsigned entries_of(size_t bytes)
{
    return (unsigned)CORE_MAX((bytes + EXTENT_BLOCKS * BLOCK - 1u) / (EXTENT_BLOCKS * BLOCK),
                              (size_t)1u);
}

/* File f's directory entries from `entry` (one an extent of 16 KB), its blocks from
 * `*block`. */
static void put_entries(const FmtCpmFile *f, uint8_t *dir, unsigned entry,
                        unsigned *block, size_t bytes)
{
    unsigned extent, extents = entries_of(bytes);
    for (extent = 0; extent < extents; extent++) {
        uint8_t *e = dir + (size_t)(entry + extent) * ENTRY;
        size_t here = CORE_MIN(bytes - (size_t)extent * EXTENT_BLOCKS * BLOCK,
                               (size_t)EXTENT_BLOCKS * BLOCK);
        unsigned b, blocks = (unsigned)((here + BLOCK - 1u) / BLOCK);
        memset(e, 0, ENTRY);
        memset(e + 1, ' ', FMT_CPM_NAME + FMT_CPM_EXT);
        memcpy(e + 1, f->name, strlen(f->name));
        memcpy(e + 1 + FMT_CPM_NAME, f->ext, strlen(f->ext));
        e[12] = (uint8_t)(extent & 0x1Fu);                         /* EX */
        e[14] = (uint8_t)(extent >> 5);                            /* S2 */
        e[15] = (uint8_t)((here + RECORD - 1u) / RECORD);          /* RC */
        for (b = 0; b < blocks; b++) {
            e[16 + b] = (uint8_t)(*block)++;
        }
    }
}

/* The logical disk (tracks' sectors in order) as a standard DSK. */
static uint8_t *make_dsk(const FmtCpmFormat *format, const uint8_t *disk, size_t *size)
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
            info[2] = (uint8_t)(format->first_sector + s);
            info[3] = SIZE_CODE;
        }
        memcpy(t + TRACK_HEADER, disk + (size_t)c * SECTORS * SECTOR, SECTORS * SECTOR);
    }
    return dsk;
}

CoreStatus fmt_cpm_dsk(const FmtCpmFormat *format, const FmtCpmFile *files,
                       unsigned count, uint8_t **dsk, size_t *size, CoreError *error)
{
    size_t disk_size = (size_t)CYLINDERS * SECTORS * SECTOR;
    unsigned entries = 0, blocks = DIR_BLOCKS, i, entry = 0, block = DIR_BLOCKS;
    uint8_t *disk;
    for (i = 0; i < count; i++) {
        size_t bytes = file_bytes(&files[i]);
        entries += entries_of(bytes);
        blocks += (unsigned)((bytes + BLOCK - 1u) / BLOCK);
    }
    if (entries > FMT_CPM_ENTRIES) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "%s: the files need %u directory entries (a disk has %u)",
                              format->dos, entries, FMT_CPM_ENTRIES);
    }
    if (blocks > blocks_of(format)) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "%s: the files need %u KB (a disk holds %u)", format->dos,
                              blocks - DIR_BLOCKS, blocks_of(format) - DIR_BLOCKS);
    }
    disk = (uint8_t *)core_alloc(disk_size);
    memset(disk, FILLER, disk_size);
    for (i = 0; i < count; i++) {
        const FmtCpmFile *f = &files[i];
        size_t bytes = file_bytes(f);
        uint8_t *at = block_at(format, disk, block);
        memcpy(at, f->header, FMT_CPM_HEADER);
        memcpy(at + FMT_CPM_HEADER, f->data, f->length);
        put_entries(f, block_at(format, disk, 0), entry, &block, bytes);
        entry += entries_of(bytes);
    }
    *dsk = make_dsk(format, disk, size);
    core_free(disk);
    return CORE_STATUS_OK;
}
