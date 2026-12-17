/*
 * emu/tape/tape.h - Tapes: TAP and TZX, played as pulses (06 §1, D-052 step 2b);
 * the C64's TAP files (19 §9).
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
 * The C64's TAP files ("C64-TAPE-RAW"), versions 0-2, are pulses: each
 * byte a pulse of 8 times its cycles (0: an overflow, 256 times 8 in
 * version 0, the next three bytes' cycles in versions 1 and 2), a whole
 * cycle of the signal (versions 0 and 1: the signal falls as each begins
 * and rises half-way) or half of one (version 2). They are indexed as the
 * KERNAL's blocks found in them (a header, with its file's name; data)
 * and the stretches between (another loader's), played as one stream;
 * the KERNAL's blocks are read and written, and pulses recorded, at the
 * tape's end (tape_c64_*).
 *
 * Durations in TZX are T-states of a 3.5 MHz Spectrum, in a C64 TAP the
 * cycles of the C64 its header names (PAL, NTSC, PAL-N); the tape keeps
 * its own time in those units and converts to the machine's clock by
 * exact fractions, so it never drifts on a machine of another clock.
 *
 * Ownership: the tape owns a copy of the file. Thread-safety: none.
 */
#ifndef EMU_TAPE_TAPE_H
#define EMU_TAPE_TAPE_H

#include "core/status.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define TAPE_HZ 3500000u      /* the clock TZX durations count */

/* A tape's file: a Spectrum TAP, a TZX (the CPC's CDT too), a C64 TAP. */
typedef enum TapeFormat { TAPE_ZX_TAP, TAPE_TZX, TAPE_C64_TAP } TapeFormat;

typedef struct TapeBlock {
    uint8_t  id;           /* TZX block id (TAP blocks: 10h; a C64 TAP's pulses: 0) */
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
    TapeFormat   format;
    uint32_t     hz;               /* the clock its durations count (TAPE_HZ; a C64 TAP's) */
    uint8_t      c64_version;      /* a C64 TAP's (0-2) */
    size_t       c64_length;       /* ... its pulses' bytes (after its header) */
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

/* Copies `data` and indexes its blocks: a TZX file ("ZXTape!" header), a C64 TAP
 * ("C64-TAPE-RAW") or a Spectrum TAP. Fails on a broken file or an unsupported block. */
CoreStatus tape_open(Tape *tape, const uint8_t *data, size_t size, uint32_t machine_hz,
                     CoreError *error);
void tape_close(Tape *tape);

/* A ZX81's .p file (the bytes it saves from 4009h, with no name) as a tape
 * (D-146): a TZX of the signal SAVE makes (a 19h block of the TZX
 * specification's ZX81 symbols: a 0 four pulses of 150 µs up and down, a 1
 * nine, each bit then 1300 µs quiet), after a second of quiet, `name`
 * (ZX81 characters, the last one's bit 7 set) before the bytes. A ZX80's
 * .o (from 4000h) the same with no name (`name_size` 0). */
CoreStatus tape_open_zx81(Tape *tape, const uint8_t *data, size_t size, const uint8_t *name,
                          size_t name_size, uint32_t machine_hz, CoreError *error);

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

/* Block `index`'s bytes if it is a block of bytes (10h, 11h, 14h, 4Bh; a 19h of one-bit
 * symbols without pilot, as a ZX81's), for a front end that reads a tape's files itself. */
bool tape_block_bytes(const Tape *tape, size_t index, const uint8_t **bytes, size_t *length);

/* Whether block `index` plays no signal and leaves the blocks' order as it is: a pause,
 * a group, a level, a text, information, glue. */
bool tape_block_quiet(const Tape *tape, size_t index);

/* ---- A C64 TAP (TAPE_C64_TAP): its pulses, the KERNAL's blocks -------------------------- */

#define TAPE_C64_HEADER      0x14u   /* the file's header, before the pulses */
#define TAPE_C64_HEADER_SIZE 192u    /* a KERNAL header block's bytes */

/* Where playing is: the next pulse's offset in the pulses. */
size_t tape_c64_position(const Tape *tape);

/* The pulse at `*at`: its length in cycles of the tape's clock (`hz`), `*at` moved past it;
 * false past the last. */
bool tape_c64_pulse(const Tape *tape, size_t *at, uint32_t *cycles);

/* To the pulse at `at` (stopped), as after those before it were read at once. */
void tape_c64_seek(Tape *tape, size_t at);

/* A block as the KERNAL writes one: pulses of three lengths (short, medium, long: about 384,
 * 528, 688 cycles, the leader's shorts giving the tape's speed); a byte its mark (long,
 * medium), eight bits from the lowest (0: short, medium; 1: medium, short) and odd parity;
 * a leader, a countdown (89h to 81h; 09h to 01h in the repeat), the bytes and their XOR, the
 * end's mark (long, short); written twice, the repeat after a short leader. */
typedef struct TapeC64Block {
    size_t start;          /* its leader's first pulse */
    size_t end;            /* the pulse after the last copy read */
    size_t size;           /* its bytes, without their XOR (past `capacity`: counted) */
    bool   check_ok;       /* their XOR right in a copy */
} TapeC64Block;

/* The next block from pulse `from` on (its first copy, the repeat's bytes if the first's XOR
 * is wrong, the repeat skipped): false if the tape holds none from there or, unless
 * `search` (as the KERNAL looks for a header), if the next is not the KERNAL's. */
bool tape_c64_read_block(const Tape *tape, size_t from, bool search, uint8_t *bytes,
                         size_t capacity, TapeC64Block *block);

/* A block of `size` bytes written at the tape's end as the KERNAL writes it after a leader of
 * `leader` shorts. */
void tape_c64_write_block(Tape *tape, const uint8_t *bytes, size_t size, unsigned leader);

/* A whole cycle of the signal recorded at the tape's end, `cycles` of the machine's long. */
void tape_c64_record(Tape *tape, EmuTime cycles);

/* The blocks found again (after writing), playing kept where it is. */
void tape_c64_index(Tape *tape);

/* A blank tape's file header (version 1) for a C64 of clock `hz`. */
void tape_c64_header(uint8_t out[TAPE_C64_HEADER], uint32_t hz);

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
