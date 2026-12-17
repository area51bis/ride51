/*
 * emu/c64/c64_debug.h - The C64 as a debug target (19 §11 step 6, D-050).
 *
 * Implements the RIDE51 debug protocol's target over a C64Machine, on the 6502's common part
 * (m6502_debug.h: its registers, disassembly, the goals, execution, memory and interrupt
 * breakpoints): after the 6502's registers, the 6510's port (00 and 01, as VICE's monitor
 * names them: written as the CPU writes them), the VIC-II's raster line and the cycle in it
 * (LIN, CYC), the VIC-II's bank (VBANK: its base), the cartridge's bank (BANK; 0 without
 * one) and the counters (CYCLE: CPU cycles since the machine was made, FRAME: the pictures;
 * these read only).
 * Spaces: memory as the CPU sees it (read without effects; written where the CPU writes
 * memory: the RAM, the color RAM, the port), the 64 KB of RAM by its own addresses, the
 * color RAM (1 KB, its nibbles), BASIC, the KERNAL and the characters' ROM by their offsets,
 * and the cartridge's ROM by its offsets (bank b's ROML at b * 16 KB, its ROMH after; its
 * code seen through 8 KB windows, D-110). Each is translated to and from what the CPU sees
 * as the PLA maps it now. Breakpoints on the RAM's bytes meet them where the CPU reaches the
 * RAM itself, not a ROM or I/O over it.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_C64_C64_DEBUG_H
#define EMU_C64_C64_DEBUG_H

#include "emu/c64/c64_machine.h"
#include "emu/m6502debug/m6502_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct C64Debug C64Debug;

C64Debug *c64_debug_create(C64Machine *machine);
/* Clears the breakpoints and watches it set. */
void      c64_debug_destroy(C64Debug *debug);

const RdpTarget *c64_debug_target(C64Debug *debug);

/* Address spaces. */
enum {
    C64_SPACE_MEMORY,    /* what the CPU sees, 0000h-FFFFh */
    C64_SPACE_RAM,       /* the RAM, 0000h-FFFFh */
    C64_SPACE_COLOR,     /* the color RAM, 000h-3FFh */
    C64_SPACE_BASIC,     /* BASIC's ROM, 0000h-1FFFh */
    C64_SPACE_KERNAL,    /* the KERNAL's, 0000h-1FFFh */
    C64_SPACE_CHARGEN,   /* the characters', 0000h-0FFFh */
    C64_SPACE_CART       /* the cartridge's ROM by its offset (0 bytes without one) */
};

/* Registers: the 6502's (M6502_DEBUG_REG_*), then the machine's. */
enum {
    C64_REG_PORT_DIR = M6502_DEBUG_REG_COUNT,
    C64_REG_PORT,
    C64_REG_LINE,
    C64_REG_LINE_CYCLE,
    C64_REG_VBANK,
    C64_REG_BANK,
    C64_REG_CYCLE,
    C64_REG_FRAME,
    C64_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_DEBUG_H */
