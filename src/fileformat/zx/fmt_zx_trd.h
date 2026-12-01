/*
 * fileformat/zx/fmt_zx_trd.h - TR-DOS disk images (TRD), as bytes (D-060).
 *
 * A TRD file is a TR-DOS disk's sectors in order: 16 sectors of 256 bytes
 * a track, track 0 side 0, track 0 side 1, track 1 side 0... (a
 * single-sided disk: each track once). Track 0 holds the catalogue
 * (sectors 1-8: 128 entries of 16 bytes) and the disk's information in
 * sector 9: at its offset E1h the first free sector, E2h the first free
 * track, E3h the disk's type (16h 80 tracks two sides, 17h 40 two
 * sides, 18h 80 one side, 19h 40 one side), E4h the files, E5h the free
 * sectors (2 bytes), E7h 10h (TR-DOS's id), F4h the deleted files, F5h
 * the label (8 characters).
 *
 * The geometry is the information sector's when it is TR-DOS's (with
 * more tracks when the file is longer, as some disks are formatted to 83
 * or more), else two sides and as many tracks as the file holds.
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_ZX_FMT_ZX_TRD_H
#define FILEFORMAT_ZX_FMT_ZX_TRD_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_ZX_TRD_SECTOR_SIZE   256u
#define FMT_ZX_TRD_SECTORS       16u      /* a track's, numbered 1-16 */
#define FMT_ZX_TRD_TRACK_SIZE    (FMT_ZX_TRD_SECTORS * FMT_ZX_TRD_SECTOR_SIZE)
#define FMT_ZX_TRD_INFO          0x800u   /* track 0's sector 9 in the file */
#define FMT_ZX_TRD_MAX_CYLINDERS 86u      /* the most a drive steps to */
#define FMT_ZX_TRD_ID            0x10u    /* the information sector's E7h */

typedef struct FmtZxTrdGeometry {
    unsigned cylinders;   /* 1 to FMT_ZX_TRD_MAX_CYLINDERS */
    unsigned sides;       /* 1 or 2 */
} FmtZxTrdGeometry;

/* The geometry of a TRD of `size` bytes; false when it is empty or longer
 * than the most tracks a disk has. */
bool fmt_zx_trd_geometry(const uint8_t *data, size_t size, FmtZxTrdGeometry *geometry);

/* The size of a disk of `geometry`. */
size_t fmt_zx_trd_size(const FmtZxTrdGeometry *geometry);

/* A disk as TR-DOS's FORMAT leaves it, into `out` (fmt_zx_trd_size
 * bytes): every sector zero but the information sector (no files, every
 * sector after track 0 free, the type, the label padded with spaces). The
 * type is 16h-19h, so `geometry` has 40 or 80 cylinders. */
void fmt_zx_trd_blank(uint8_t *out, const FmtZxTrdGeometry *geometry, const char *label);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_ZX_FMT_ZX_TRD_H */
