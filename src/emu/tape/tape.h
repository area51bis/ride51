/*
 * emu/tape/tape.h - Tapes: TAP and TZX, played as pulses (06 §1, D-052 step 2b).
 *
 * A tape is a list of blocks, kept as the file's bytes and an index of
 * where each block starts. TAP files are read as TZX standard-speed blocks
 * (10h), so one player serves both. Playing makes the signal on the EAR
 * socket: a level that changes at edges, computed only when asked for (the
 * port read that samples it), so a playing tape costs nothing per T-state
 * and needs no events.
 *
 * TZX blocks played: 10h standard, 11h turbo, 12h pure tone, 13h pulse
 * sequence, 14h pure data, 15h direct recording, 18h CSW (RLE), 19h
 * generalized data, 20h pause/stop, 23h jump, 24h/25h loop, 26h/27h call
 * sequence and return, 2Ah stop in 48K mode (`mode_48k`, which the machine
 * keeps), 2Bh signal level, 4Bh Kansas City Standard (the MSX's TSX
 * files: bytes framed by start and stop bits, each bit some pulses).
 * Read and skipped: 21h/22h groups, 28h select,
 * 30h-35h texts and information, 5Ah glue, the deprecated 16h, 17h, 34h,
 * 40h, and any later block (by its length). CSW blocks with Z-RLE
 * compression are unpacked when the tape is opened (the tape's copy of the
 * file holds them as RLE blocks).
 *
 * Durations in TZX are T-states of a 3.5 MHz Spectrum; the tape keeps its
 * own time in those units and converts to the machine's clock by exact
 * fractions, so it never drifts on a machine of another clock.
 *
 * Ownership: the tape owns a copy of the file. Thread-safety: none.
 */
#ifndef EMU_TAPE_TAPE_H
#define EMU_TAPE_TAPE_H

#include "core/status.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define TAPE_HZ 3500000u      /* the clock TZX durations count */

typedef struct TapeBlock {
    uint8_t  id;           /* TZX block id (TAP blocks: 10h) */
    size_t   offset;       /* of the block's body (after the id) in the file */
    size_t   size;         /* of the body */
} TapeBlock;

/* Where playing is, inside a block. */
typedef struct TapeCursor {
    size_t   block;        /* index of the block */
    unsigned stage;        /* the block's stage (pilot, sync, data, pause, ...) */
    uint32_t count;        /* pulses or symbols left in the stage */
    size_t   position;     /* bit, byte or table position in the stage */
} TapeCursor;

#define TAPE_MAX_CALLS 16

typedef struct Tape {
    uint8_t     *data;
    size_t       size;
    bool         is_tzx;
    bool         mode_48k;         /* 2Ah stops the tape: a 48K, or a 128K in 48K mode
                                    * (set by the machine; true when opened) */
    TapeBlock   *blocks;
    size_t       block_count;
    /* Playing. */
    bool         playing;
    bool         level;            /* the EAR signal now */
    TapeCursor   cursor;
    uint64_t     edge_tape;        /* tape time (3.5 MHz T-states) of the next change */
    EmuTime      start;            /* machine time at tape time 0 of this play */
    uint64_t     tape_time;        /* tape time of the last change */
    EmuClock     clock;            /* tape time on the machine's clock */
    uint32_t     loop_count;       /* 24h/25h */
    size_t       loop_block;
    size_t       calls[TAPE_MAX_CALLS];      /* 26h: blocks of the sequence */
    size_t       call_count, call_next;
    size_t       call_return;
} Tape;

/* Copies `data` and indexes its blocks: a TZX file ("ZXTape!" header) or a
 * TAP file. Fails on a broken file or an unsupported block. */
CoreStatus tape_open(Tape *tape, const uint8_t *data, size_t size, uint32_t machine_hz,
                     CoreError *error);
void tape_close(Tape *tape);

CORE_INLINE bool tape_loaded(const Tape *tape)
{
    return tape->data != NULL;
}

/* Starts or goes on playing at machine time `now`, from the current block. */
void tape_play(Tape *tape, EmuTime now);
/* Stops at `now` (the signal goes low); playing again goes on from there. */
void tape_stop(Tape *tape, EmuTime now);
/* Back to the first block (stopped). */
void tape_rewind(Tape *tape);
/* To the start of block `block` (stopped; past the last: the end), as a
 * tape browser chooses where it goes on from. */
void tape_seek(Tape *tape, size_t block);

/* Block `index` in words, for a tape browser: its name as the TZX
 * specification gives it, and what it holds ("Standard speed data:
 * Program: hello", "Turbo speed data: 6914 bytes", "Pause: 1000 ms",
 * "Text description: ..."); "" past the last. */
#define TAPE_DESCRIPTION_SIZE 80u
void tape_describe(const Tape *tape, size_t index, char *out, size_t size);

/* The EAR signal at machine time `now` (not before the last call's). The
 * tape may stop by itself (a stop block, its end). */
bool tape_level(Tape *tape, EmuTime now);

/* Machine time of the next change of the signal, or EMU_TIME_NEVER. */
EmuTime tape_next_edge(const Tape *tape);

/* ---- Reading what a tape holds ---------------------------------------------------- */

/* Block `index`'s bytes if it is a block of bytes (10h, 11h, 14h, 4Bh), for a front end
 * that reads a tape's files itself. */
bool tape_block_bytes(const Tape *tape, size_t index, const uint8_t **bytes, size_t *length);

/* Whether block `index` plays no signal and leaves the blocks' order as it is: a pause,
 * a group, a level, a text, information, glue. */
bool tape_block_quiet(const Tape *tape, size_t index);

/* ---- ROM loading (fast load) --------------------------------------------------- */

/* Whether a loader could still read the current block whole: it has not begun, is in its
 * pilot tone, or is a quiet one (tape_block_quiet: a pause playing). */
bool tape_block_unstarted(const Tape *tape);

/* The current block if the Spectrum's ROM loader could still read it whole at normal
 * speed (a standard block, TAP or TZX 10h, tape_block_unstarted): its bytes (flag, data,
 * checksum). */
bool tape_standard_block(const Tape *tape, const uint8_t **bytes, size_t *length);

/* Moves to the start of block `index` (the ones before it were read at once); a playing
 * tape plays it from machine time `now`. */
void tape_go_to_block(Tape *tape, size_t index, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_TAPE_TAPE_H */
