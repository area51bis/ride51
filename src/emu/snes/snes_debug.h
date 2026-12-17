/*
 * emu/snes/snes_debug.h - The SNES as a debug target (20 §11 step 7, D-050).
 *
 * Implements the RIDE51 debug protocol's target over a SnesMachine, on the 65816's common
 * part (w65816_debug.h: its registers, disassembly, the goals, execution, memory and
 * interrupt breakpoints): after the 65816's registers, some of the PPU's and the 5A22's
 * (INIDISP, BGMODE, TM, NMITIMEN, HDMAEN: written as the CPU writes them) and the counters
 * (CYCLE: master cycles since the machine was made, FRAME, LINE and DOT: the beam's line
 * and its dot, 0-340; read only).
 * Spaces: memory as the CPU sees it (24 bits; read without effects: the registers as the
 * open bus; written where the CPU writes memory: the work RAM, the cartridge's RAM, and the
 * ROM, which a debugger may patch), the work RAM's 128 KB by its own addresses, the ROM and
 * the cartridge's RAM by their offsets (translated to and from the CPU's addresses as the
 * cartridge maps them now, its coprocessor's banks too; the ROM's code seen through 32 KB
 * windows, D-110), VRAM (64 KB), CGRAM (512 bytes, each color low byte first), OAM (544
 * bytes) and the APU's 64 KB of RAM. Breakpoints on the work RAM's bytes meet them wherever
 * the CPU sees them (00h-3Fh and 80h-BFh's 0000h-1FFFh, 7Eh-7Fh).
 *
 * Limitations: a SNES program never ends, so the target never says ENDED; the coprocessors'
 * CPUs (the SA-1's 65816, the Super FX, ...) are not served, only the 5A22's.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_SNES_SNES_DEBUG_H
#define EMU_SNES_SNES_DEBUG_H

#include "emu/snes/snes_machine.h"
#include "emu/w65816debug/w65816_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct SnesDebug SnesDebug;

SnesDebug *snes_debug_create(SnesMachine *machine);
/* Clears the breakpoints and watches it set. */
void       snes_debug_destroy(SnesDebug *debug);

const RdpTarget *snes_debug_target(SnesDebug *debug);

/* Address spaces. */
enum {
    SNES_SPACE_MEMORY,   /* what the CPU sees, 000000h-FFFFFFh */
    SNES_SPACE_WRAM,     /* the work RAM, 00000h-1FFFFh */
    SNES_SPACE_ROM,      /* the cartridge's ROM by its offset */
    SNES_SPACE_SRAM,     /* the cartridge's RAM (0 bytes without one) */
    SNES_SPACE_VRAM,     /* 0000h-FFFFh */
    SNES_SPACE_CGRAM,    /* 000h-1FFh */
    SNES_SPACE_OAM,      /* 000h-21Fh */
    SNES_SPACE_ARAM      /* the APU's RAM, 0000h-FFFFh */
};

/* Registers: the 65816's (W65816_DEBUG_REG_*), then the machine's. */
enum {
    SNES_REG_INIDISP = W65816_DEBUG_REG_COUNT,
    SNES_REG_BGMODE,
    SNES_REG_TM,
    SNES_REG_NMITIMEN,
    SNES_REG_HDMAEN,
    SNES_REG_CYCLE,
    SNES_REG_FRAME,
    SNES_REG_LINE,
    SNES_REG_DOT,
    SNES_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_DEBUG_H */
