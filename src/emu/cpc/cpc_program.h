/*
 * emu/cpc/cpc_program.h - The binary program RUN" loads, read from its
 * tape (15 §9 step 6): a front end starts it at once
 * (cpc_machine_start_tape_program) instead of letting the firmware load it at
 * the tape's speed.
 *
 * A tape's file is the firmware's (fmt_cpc_cdt): records of a header
 * (sync 2Ch: the name, the block's number, the last, the type, the
 * block's length and where it loads, the first, the file's length and
 * where it runs) and data (sync 16h), each of 256-byte segments with the
 * firmware's CRC, in TZX standard (10h), turbo (11h) or pure data (14h)
 * blocks; the blocks without data between them (pauses, texts) skipped.
 *
 * Thread-safety: none needed (reads the tape only).
 */
#ifndef EMU_CPC_CPC_PROGRAM_H
#define EMU_CPC_CPC_PROGRAM_H

#include "emu/tape/tape.h"

CORE_EXTERN_C_BEGIN

#define CPC_PROGRAM_MAX 65536u

/* A binary file: where it loads and runs, its `length` bytes in `data`
 * (CPC_PROGRAM_MAX bytes, the caller's). */
typedef struct CpcProgram {
    uint16_t load, exec;
    size_t   length;
    uint8_t *data;
} CpcProgram;

/* The tape's first file from its current block, if it is a binary one whose records all
 * read (their CRCs right, its blocks in order); `*after` the block after its last record.
 * False for BASIC, ASCII, a file of a custom loader (another sync, other blocks of signal:
 * tones, pulses, direct recordings, CSW, generalized data), or a broken one: RUN" is typed
 * for those. */
bool cpc_program_from_tape(const Tape *tape, CpcProgram *program, size_t *after);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_PROGRAM_H */
