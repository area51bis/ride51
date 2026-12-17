/*
 * emu/atari/atari_debug.h - The Atari 8-bit computers as a debug target (22 §12 step 5, D-050).
 *
 * Implements the RIDE51 debug protocol's target over an AtariMachine, on the 6502's common
 * part (m6502_debug.h: its registers, disassembly, the goals, execution, memory and interrupt
 * breakpoints): after the 6502's registers, PORTB (the XL/XE's memory control, as the PIA
 * drives it; written as the CPU writes D301h), ANTIC's line and the cycle in it (LIN, CYC),
 * the cartridge's bank (BANK; 0 without one) and the counters (CYCLE: CPU cycles since the
 * machine was made, FRAME: the pictures; these read only).
 * Spaces: memory as the CPU sees it (read without effects; written where the CPU writes),
 * the 64 KB of RAM by its own addresses, the 130XE's extended banks (bank b at b * 16 KB; 0
 * bytes on the others), the OS, BASIC and the XEGS's game by their offsets (0 bytes where the
 * model has none), and the cartridge's ROM by its offset (its code seen through 8 KB windows,
 * D-110). Each is translated to and from what the CPU sees as PORTB and the cartridge map it
 * now. Breakpoints on the RAM's bytes meet them where the CPU reaches the RAM itself, not a
 * ROM, I/O or a bank over it.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_ATARI_ATARI_DEBUG_H
#define EMU_ATARI_ATARI_DEBUG_H

#include "emu/atari/atari_machine.h"
#include "emu/m6502debug/m6502_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct AtariDebug AtariDebug;

AtariDebug *atari_debug_create(AtariMachine *machine);
/* Clears the breakpoints and watches it set. */
void        atari_debug_destroy(AtariDebug *debug);

const RdpTarget *atari_debug_target(AtariDebug *debug);

/* Address spaces. */
enum {
    ATARI_SPACE_MEMORY,   /* what the CPU sees, 0000h-FFFFh */
    ATARI_SPACE_RAM,      /* the RAM, 0000h-FFFFh */
    ATARI_SPACE_EXT,      /* the 130XE's banks, 0000h-FFFFh (none: 0 bytes) */
    ATARI_SPACE_OS,       /* the OS ROM, 0000h-3FFFh (the 400/800's in its last 10 KB) */
    ATARI_SPACE_BASIC,    /* BASIC's, 0000h-1FFFh (the XL/XE's) */
    ATARI_SPACE_GAME,     /* the XEGS's game, 0000h-1FFFh */
    ATARI_SPACE_CART      /* the cartridge's ROM by its offset (0 bytes without one) */
};

/* Registers: the 6502's (M6502_DEBUG_REG_*), then the machine's. */
enum {
    ATARI_REG_PORTB = M6502_DEBUG_REG_COUNT,
    ATARI_REG_LINE,
    ATARI_REG_LINE_CYCLE,
    ATARI_REG_BANK,
    ATARI_REG_CYCLE,
    ATARI_REG_FRAME,
    ATARI_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_DEBUG_H */
