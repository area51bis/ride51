/*
 * emu/atari/atari_xex.h - XEX programs (22 §6): DOS's binary load files.
 *
 * A file is segments: FFFFh (required before the first, allowed before any), a start and an
 * end address (little endian, the end included), the bytes between. Loading one as DOS does:
 * INITAD (02E2h) cleared before each segment and called after it if one set it; RUNAD
 * (02E0h) jumped to at the end (atari_machine_load_xex).
 *
 * Thread-safety: none (pure functions over the bytes).
 */
#ifndef EMU_ATARI_ATARI_XEX_H
#define EMU_ATARI_ATARI_XEX_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ATARI_RUNAD  0x02E0u
#define ATARI_INITAD 0x02E2u

typedef struct AtariXexSegment {
    uint16_t       start, end;
    const uint8_t *bytes;        /* its bytes in the file */
    size_t         size;         /* as many as the file has (a cut last segment: fewer) */
} AtariXexSegment;

/* The segment at `*pos` (0: the file's start), `*pos` moved past it; false at the end. */
bool atari_xex_segment(const uint8_t *xex, size_t size, size_t *pos, AtariXexSegment *segment);

/* Whether `xex` is a program: FFFFh, then a segment. False with why in `error`. */
bool atari_xex_check(const uint8_t *xex, size_t size, CoreError *error);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_XEX_H */
