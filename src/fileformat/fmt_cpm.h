/*
 * fileformat/fmt_cpm.h - A CP/M disk with files, as a DSK image: what
 * +3DOS and AMSDOS (both CP/M 2.2's file system) write.
 *
 * 40 tracks, one side, 9 sectors of 512 bytes on each, gap 3 52h, every
 * byte E5h; the DOS's reserved tracks first, then blocks of 1 KB (two
 * sectors), the directory in blocks 0 and 1 (64 entries of 32 bytes:
 * user 0, the name in 8 + 3 capitals, the extent, the records of 128
 * bytes in the extent's last 16 KB, 16 block numbers), the files from
 * block 2 on, one after another. Each file is its DOS's 128-byte header
 * and its bytes. The image is a standard DSK (disk_dsk reads it).
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_FMT_CPM_H
#define FILEFORMAT_FMT_CPM_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define FMT_CPM_ENTRIES 64u    /* the directory's entries (16 KB of a file each) */
#define FMT_CPM_NAME    8u
#define FMT_CPM_EXT     3u
#define FMT_CPM_HEADER  128u   /* the DOS's header before a file's bytes */

/* A DOS's format. */
typedef struct FmtCpmFormat {
    const char *dos;             /* "+3DOS", "AMSDOS": in errors */
    unsigned    reserved;        /* tracks before the blocks */
    uint8_t     first_sector;    /* the sectors' first number (1, C1h) */
} FmtCpmFormat;

/* A file: its name and extension (capitals, digits; blanks after), its
 * DOS's header and its bytes. */
typedef struct FmtCpmFile {
    char           name[FMT_CPM_NAME + 1];
    char           ext[FMT_CPM_EXT + 1];
    uint8_t        header[FMT_CPM_HEADER];
    const uint8_t *data;
    size_t         length;
} FmtCpmFile;

/* The disk of `files` as a DSK (`*dsk` allocated with core_alloc); fails
 * when they need more directory entries or blocks than the disk has. */
CoreStatus fmt_cpm_dsk(const FmtCpmFormat *format, const FmtCpmFile *files,
                       unsigned count, uint8_t **dsk, size_t *size, CoreError *error);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_FMT_CPM_H */
