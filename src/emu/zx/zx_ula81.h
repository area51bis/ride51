/*
 * emu/zx/zx_ula81.h - The ZX81's ULA, and the ZX80's logic (06 §6, D-146).
 *
 * The ZX81 has no video memory of its own: the CPU makes the picture. The
 * ROM jumps into the display file at D_FILE + 8000h; each opcode fetched
 * at 8000h-FFFFh with bit 6 clear reaches the CPU as a NOP and is a
 * character to the ULA, whose pattern it reads in the M1's refresh (I's
 * bits 1-7 as A9-A15, the code's 6 bits, the line counter) and shifts out
 * in the next 4 T-states, inverted when the code's bit 7 is set. An
 * opcode with bit 6 set runs (HALT ends a line). /INT is the refresh's
 * A6: the CPU's R counts the line's characters.
 *
 * HSYNC: a pulse every 207 T-states (from 192 to 207 of the counter,
 * which a VSYNC's end restarts) counts the line counter (0-7) and, with
 * the NMI generator on, is an NMI; a CPU halted with the generator on is
 * held (WAIT) until the pulse ends, so the NMI is taken at the same
 * T-state each time. VSYNC: an IN from an even port with the generator
 * off starts it (the picture black, the line counter held at 0); any OUT
 * ends it. OUT to an even port turns the generator on, to a port with
 * A1 low off. The ZX80 is the same without the NMI generator (as MAME):
 * its ROM makes every line with /INT.
 *
 * The picture is a TV's: a line starts as an HSYNC pulse ends, a frame as
 * a VSYNC of a frame's length ends (ZX81_VSYNC_FRAME T-states or longer,
 * ZX81_FRAME_MIN after the last frame's start); without one the TV runs
 * free and starts a frame after ZX81_TV_LINES lines. It is drawn into the
 * Spectrum's picture (ZX_PICTURE_WIDTH x ZX_PICTURE_HEIGHT color indices),
 * the ROM's display where the Spectrum's screen is: white paper where
 * nothing is drawn, black ink, VSYNC black, the lines a frame does not
 * reach black (the TV's retrace).
 *
 * Times are T-states of the machine's frame (`ZxMachine.frame_start`),
 * signed: the machine moves them back when a frame ends.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_ZX_ZX_ULA81_H
#define EMU_ZX_ZX_ULA81_H

#include "emu/zx/zx_ula.h"

CORE_EXTERN_C_BEGIN

#define ZX81_LINE_TSTATES 207    /* 64 µs at 3.25 MHz */
#define ZX81_HSYNC_START  192    /* the counter's T-state an HSYNC pulse starts at */
#define ZX81_VSYNC_FRAME  1000   /* a shorter VSYNC is not a frame's (the tape, a key read) */
#define ZX81_FRAME_MIN    52000  /* T-states a TV frame lasts at least (251 lines) */
#define ZX81_TV_LINES     330    /* a TV without VSYNC starts a frame after these */

/* The picture's colors (zx_ula_palette's indices). */
#define ZX81_PAPER 15u
#define ZX81_INK   0u

typedef struct ZxUla81 {
    uint8_t (*pixels)[ZX_PICTURE_WIDTH];   /* the picture (the machine's) */
    const uint8_t *keys;     /* by half row, bit n set: key n pressed (the machine's) */
    bool     pal;            /* the 50/60 Hz link: 50 Hz (port FEh's bit 6 set) */
    bool     nmi_generator;  /* it has one (the ZX81; not the ZX80) */
    bool     nmi_on;         /* the NMI generator */
    bool     vsync;          /* VSYNC: black, the line counter held at 0 */
    bool     ear_in;         /* the EAR socket's level (a tape) */
    uint8_t  line;           /* the line counter (0-7) */
    int32_t  next_hsync;     /* the next HSYNC pulse's start */
    int32_t  line_start;     /* where the TV's line has x = 0 */
    int32_t  vsync_start;
    int32_t  frame_start;    /* the TV frame's start */
    unsigned tv_line;        /* the TV's line in its frame */
    bool     frame_done;     /* a TV frame has ended, at frame_end */
    int32_t  frame_end;
} ZxUla81;

void zx_ula81_init(ZxUla81 *ula, uint8_t (*pixels)[ZX_PICTURE_WIDTH], const uint8_t *keys,
                   bool nmi_generator);

/* A reset (the ULA's state; the picture is kept). */
void zx_ula81_reset(ZxUla81 *ula, int32_t t);

/* The HSYNC pulses up to `t` (lines counted, the TV's lines started).
 * True if a pulse started with the NMI generator on (an NMI: the last
 * pulse at or before `t`, which started at next_hsync - 207). */
bool zx_ula81_advance(ZxUla81 *ula, int32_t t);

/* An opcode fetched at `t` (the M1's start) from `address` with I (the
 * pattern's source: `pattern_at` reads the CPU's memory). Returns what
 * the CPU executes: a NOP for a character, drawn in the M1's refresh. */
uint8_t zx_ula81_fetch(ZxUla81 *ula, int32_t t, uint16_t address, uint8_t opcode, uint8_t i,
                       const uint8_t *rom);

/* Port reads and writes at `t` (the cycle's T-state the ULA sees). An
 * even port reads the keyboard rows `high` selects, the 50/60 Hz link
 * and EAR, and starts VSYNC with the generator off. */
uint8_t zx_ula81_read(ZxUla81 *ula, int32_t t, uint16_t port);
/* What an even port reads, with nothing started (a debugger's look). */
uint8_t zx_ula81_keys(const ZxUla81 *ula, uint16_t port);
void    zx_ula81_write(ZxUla81 *ula, int32_t t, uint16_t port);

/* Every time `delta` T-states back (the machine's frame moved on). */
void zx_ula81_rebase(ZxUla81 *ula, int32_t delta);

/* The end of a WAIT: a CPU halted with the generator on, held from the
 * pulse at `pulse` until it ends, finishes its M1 two T-states later. */
CORE_INLINE int32_t zx_ula81_wait_end(int32_t pulse)
{
    return pulse + (ZX81_LINE_TSTATES - ZX81_HSYNC_START) + 2;
}

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_ULA81_H */
