/*
 * emu/tape/tape_c64.h - The C64's TAP files inside the tape player (tape.c's, not the
 * machines': theirs is tape.h).
 */
#ifndef EMU_TAPE_TAPE_C64_H
#define EMU_TAPE_TAPE_C64_H

#include "emu/tape/tape.h"

CORE_EXTERN_C_BEGIN

#define TAPE_C64_SIGNATURE "C64-TAPE-RAW"

/* The blocks of a C64 TAP (TapeBlock.id): a stretch of pulses that are not the KERNAL's, a
 * KERNAL block whose bytes are a header (192, its type 1, 3, 4 or 5), any other's. */
enum { TAPE_C64_PULSES, TAPE_C64_HEADER_BLOCK, TAPE_C64_DATA_BLOCK };

/* Its header read (the clock, the version) and its pulses indexed (tape_c64_index). */
CoreStatus tape_c64_open(Tape *tape, CoreError *error);

/* Block `index`'s first pulse, as tape_c64_position counts them. */
size_t tape_c64_block_start(const Tape *tape, size_t index);

/* Block `index` in words: "Header: Program: NAME", "Data: 4096 bytes", "Pulses: 900 bytes". */
void tape_c64_describe(const Tape *tape, size_t index, char *out, size_t size);

CORE_EXTERN_C_END

#endif /* EMU_TAPE_TAPE_C64_H */
