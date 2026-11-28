/*
 * zxformat/zxformat_scl.h - SCL, TR-DOS's files without their disk
 * (D-060's Pentagon step 3), as bytes.
 *
 * An SCL file is "SINCLAIR", the number of files, each file's 14 bytes of
 * a TR-DOS catalogue entry (name 8, type, start 2, length 2, sectors),
 * the files' sectors one after another, and the sum of every byte before
 * it (4 bytes, little-endian). It becomes a TRD (zxformat_trd.h) as
 * TR-DOS would hold the files on a blank 80-track double-sided disk:
 * from track 1, one after another, the catalogue and the information
 * sector filled in; and a TRD becomes an SCL of its files (the deleted
 * left out, the others in the catalogue's order).
 *
 * Thread-safety: pure functions.
 */
#ifndef ZXFORMAT_ZXFORMAT_SCL_H
#define ZXFORMAT_ZXFORMAT_SCL_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ZXFORMAT_SCL_ENTRY 14u      /* a file's bytes of the catalogue entry */
#define ZXFORMAT_SCL_MOST  128u     /* a catalogue's entries */

/* An SCL as a TRD (`*trd` allocated with core_alloc). The sum at the end
 * is not checked (files whose sum is wrong are common and load). Fails
 * when the file is cut, holds no file or more than 128, or more sectors
 * than a disk. */
CoreStatus zxformat_scl_to_trd(const uint8_t *scl, size_t size, uint8_t **trd, size_t *trd_size,
                               CoreError *error);

/* A TRD's files as an SCL (`*scl` allocated with core_alloc). Fails when
 * the TRD is not a TR-DOS disk (its information sector) or a file's
 * sectors lie past its end. */
CoreStatus zxformat_trd_to_scl(const uint8_t *trd, size_t size, uint8_t **scl, size_t *scl_size,
                               CoreError *error);

CORE_EXTERN_C_END

#endif /* ZXFORMAT_ZXFORMAT_SCL_H */
