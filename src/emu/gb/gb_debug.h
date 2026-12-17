/*
 * emu/gb/gb_debug.h - The Game Boy as a debug target (23 §10 step 7, D-050, D-147).
 *
 * Implements the RIDE51 debug protocol's target over a GbMachine, on the SM83's common part
 * (sm83_debug.h: its registers, disassembly, the goals, execution, memory and interrupt
 * breakpoints): after the SM83's registers, the PPU's line and the dot in it (LIN, DOT:
 * 0 with the LCD off), the ROM's bank at 4000h (ROMB), the cartridge RAM's (RAMB), VRAM's
 * and work RAM's banks (VBK, SVBK: the Color's, 0 and 1 on the others) and the counters
 * (CYCLE: dots since the machine was made, FRAME: the pictures); these read only.
 * Spaces: memory as the CPU sees it (read without effects; written where the CPU writes,
 * the ROM patched), the cartridge's ROM and RAM by their offsets (0 bytes without them),
 * VRAM (8 KB, the Color's 16 KB), the work RAM (8 KB, the Color's 32 KB), OAM, high RAM
 * and the boot ROM while it is mapped (else 0 bytes). Each is translated to and from what
 * the CPU sees as the banks map it now. Breakpoints on the work RAM's bytes meet them
 * wherever the CPU reaches them (C000h-DFFFh and the echo).
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_GB_GB_DEBUG_H
#define EMU_GB_GB_DEBUG_H

#include "emu/gb/gb_machine.h"
#include "emu/sm83debug/sm83_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct GbDebug GbDebug;

GbDebug *gb_debug_create(GbMachine *machine);
/* Clears the breakpoints and watches it set. */
void     gb_debug_destroy(GbDebug *debug);

const RdpTarget *gb_debug_target(GbDebug *debug);

/* Address spaces. */
enum {
    GB_SPACE_MEMORY,   /* what the CPU sees, 0000h-FFFFh */
    GB_SPACE_ROM,      /* the cartridge's ROM by its offset */
    GB_SPACE_SRAM,     /* the cartridge's RAM by its offset */
    GB_SPACE_VRAM,     /* VRAM, its banks one after another */
    GB_SPACE_WRAM,     /* the work RAM, its banks one after another */
    GB_SPACE_OAM,      /* OAM, 00h-9Fh */
    GB_SPACE_HRAM,     /* high RAM, 00h-7Eh (FF80h-FFFEh) */
    GB_SPACE_BOOT      /* the boot ROM while mapped */
};

/* Registers: the SM83's (SM83_DEBUG_REG_*), then the machine's. */
enum {
    GB_REG_LINE = SM83_DEBUG_REG_COUNT,
    GB_REG_DOT,
    GB_REG_ROM_BANK,
    GB_REG_RAM_BANK,
    GB_REG_VBK,
    GB_REG_SVBK,
    GB_REG_CYCLE,
    GB_REG_FRAME,
    GB_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_DEBUG_H */
