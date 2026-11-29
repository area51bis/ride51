/*
 * zxformat/zxformat_plus3dos.h - A +3DOS disk with files, as a DSK image
 * (D-080 step 3).
 *
 * The +3's own format, as +3DOS's FORMAT "a:" makes it: 40 tracks, one
 * side, 9 sectors of 512 bytes numbered 1-9 on each, gap 3 52h, every
 * byte E5h; track 0 reserved (its first sector all E5h: +3DOS takes the
 * standard format then), from track 1 blocks of 1 KB (two sectors), the
 * directory in blocks 0 and 1 (64 entries of 32 bytes, CP/M's: user 0,
 * the name in 8 + 3 capitals, the extent, the records of 128 bytes in the
 * extent's last 16 KB, 16 block numbers), the files from block 2 on, one
 * after another. Each file is a 128-byte +3DOS header ("PLUS3DOS", 1Ah,
 * issue 1, version 0, the file's length with the header, the BASIC
 * header +3 BASIC reads: type, length, two parameters; its checksum in
 * the last byte) and its bytes, as SAVE "name" writes them. The image is
 * a standard DSK (zx_disk_dsk reads it).
 *
 * Thread-safety: pure functions.
 */
#ifndef ZXFORMAT_ZXFORMAT_PLUS3DOS_H
#define ZXFORMAT_ZXFORMAT_PLUS3DOS_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ZXFORMAT_PLUS3DOS_ENTRIES 64u    /* the directory's entries (16 KB of a file each) */
#define ZXFORMAT_PLUS3DOS_NAME    8u     /* a name's characters (no extension here) */

/* A file for the disk: its name (capitals, digits, no blanks), its BASIC
 * header's type (0 a program, 3 CODE), parameters and bytes. */
typedef struct ZxFormatPlus3File {
    char           name[ZXFORMAT_PLUS3DOS_NAME + 1];
    uint8_t        type;
    uint16_t       param1, param2;
    const uint8_t *data;
    size_t         length;
} ZxFormatPlus3File;

/* The disk of `files` as a DSK (`*dsk` allocated with core_alloc); fails
 * when they need more directory entries or blocks than the disk has. */
CoreStatus zxformat_plus3dos_dsk(const ZxFormatPlus3File *files, unsigned count, uint8_t **dsk,
                                 size_t *size, CoreError *error);

CORE_EXTERN_C_END

#endif /* ZXFORMAT_ZXFORMAT_PLUS3DOS_H */
