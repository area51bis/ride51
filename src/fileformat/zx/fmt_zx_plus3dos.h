/*
 * fileformat/zx/fmt_zx_plus3dos.h - A +3DOS disk with files, as a DSK image
 * (D-080 step 3).
 *
 * The +3's own format, as +3DOS's FORMAT "a:" makes it (a CP/M disk,
 * fmt_cpm): sectors numbered 1-9; track 0 reserved (its first
 * sector all E5h: +3DOS takes the standard format then). Each file is a
 * 128-byte +3DOS header ("PLUS3DOS", 1Ah,
 * issue 1, version 0, the file's length with the header, the BASIC
 * header +3 BASIC reads: type, length, two parameters; its checksum in
 * the last byte) and its bytes, as SAVE "name" writes them. The image is
 * a standard DSK (disk_dsk reads it).
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_ZX_FMT_ZX_PLUS3DOS_H
#define FILEFORMAT_ZX_FMT_ZX_PLUS3DOS_H

#include "core/status.h"
#include "fileformat/fmt_cpm.h"

CORE_EXTERN_C_BEGIN

#define FMT_ZX_PLUS3DOS_ENTRIES FMT_CPM_ENTRIES
#define FMT_ZX_PLUS3DOS_NAME    FMT_CPM_NAME   /* a name's characters (no extension) */

/* A file for the disk: its name (capitals, digits, no blanks), its BASIC
 * header's type (0 a program, 3 CODE), parameters and bytes. */
typedef struct FmtZxPlus3File {
    char           name[FMT_ZX_PLUS3DOS_NAME + 1];
    uint8_t        type;
    uint16_t       param1, param2;
    const uint8_t *data;
    size_t         length;
} FmtZxPlus3File;

/* The disk of `files` as a DSK (`*dsk` allocated with core_alloc); fails
 * when they need more directory entries or blocks than the disk has. */
CoreStatus fmt_zx_plus3dos_dsk(const FmtZxPlus3File *files, unsigned count, uint8_t **dsk,
                               size_t *size, CoreError *error);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_ZX_FMT_ZX_PLUS3DOS_H */
