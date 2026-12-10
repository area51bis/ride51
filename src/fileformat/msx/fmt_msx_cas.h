/*
 * fileformat/msx/fmt_msx_cas.h - MSX tapes as CAS files, as BASIC saves
 * them (16 §6: Z51's .cas, the tests' tapes).
 *
 * A CAS file is the tape's blocks one after another, each from a multiple
 * of 8 bytes with the 8-byte mark that stands for its leading tone. A
 * file is a header block (10 bytes of its type, D0h binary, EAh ASCII,
 * D3h BASIC, and its 6-character name) and its data: a binary's one
 * block (its first and last addresses, where it starts, its bytes;
 * BLOAD"CAS:",R), an ASCII file's blocks of 256 bytes (1Ah after its
 * end; LOAD"CAS:" or RUN"CAS:").
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_MSX_FMT_MSX_CAS_H
#define FILEFORMAT_MSX_FMT_MSX_CAS_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_MSX_CAS_MARK   8u      /* a block's mark's bytes */
#define FMT_MSX_CAS_ID     10u     /* a header block's bytes of its type */
#define FMT_MSX_CAS_NAME   6u
#define FMT_MSX_CAS_BINARY 0xD0u
#define FMT_MSX_CAS_ASCII  0xEAu
#define FMT_MSX_CAS_BASIC  0xD3u

extern const uint8_t fmt_msx_cas_mark[FMT_MSX_CAS_MARK];

/* A binary file of `length` bytes of `code` from `first`, started at `entry`; `*size` its
 * bytes; core_free the result. */
uint8_t *fmt_msx_cas_binary(const char *name, uint16_t first, uint16_t entry,
                            const uint8_t *code, size_t length, size_t *size);

/* An ASCII file (a BASIC program's text: lines ended by CR LF). */
uint8_t *fmt_msx_cas_ascii(const char *name, const char *text, size_t *size);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_MSX_FMT_MSX_CAS_H */
