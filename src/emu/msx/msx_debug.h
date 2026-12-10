/*
 * emu/msx/msx_debug.h - The MSX as a debug target (16 §9 step 7, D-050).
 *
 * Implements the RIDE51 debug protocol's target over an MsxMachine, on the
 * Z80's common part (z80_debug.h: its registers, disassembly, the goals,
 * execution, memory, port and interrupt breakpoints): after the Z80's
 * registers, the primary slot register (SLOT, port A8h: two bits a page;
 * written, the memory map follows) and the VDP's status (VDPS, read only).
 * Spaces: memory as the CPU sees it (written where the CPU writes: RAM,
 * a cartridge's mapper registers left alone), I/O ports (read without
 * effects, written as an OUT), the RAM by its own addresses whether its
 * slot is selected or not (segment 0; addresses translated to and from
 * what the CPU sees; its code seen through 16 KB windows, D-110), the VDP's
 * 16 KB of VRAM and its 8 registers, the AY's 16 registers, the first
 * cartridge slot's ROM by its offsets (translated to and from where its
 * mapper shows it while the CPU sees that slot; its code seen through 8 KB
 * windows, D-110). Breakpoints on the RAM's bytes meet them wherever its
 * slot is selected.
 *
 * Limitations: an MSX program never ends, so the target never says ENDED.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_MSX_MSX_DEBUG_H
#define EMU_MSX_MSX_DEBUG_H

#include "emu/msx/msx_machine.h"
#include "emu/z80debug/z80_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct MsxDebug MsxDebug;

MsxDebug *msx_debug_create(MsxMachine *machine);
/* Clears the breakpoints and watches it set. */
void      msx_debug_destroy(MsxDebug *debug);

const RdpTarget *msx_debug_target(MsxDebug *debug);

/* Address spaces. */
enum {
    MSX_SPACE_MEMORY,    /* what the CPU sees, 0000h-FFFFh */
    MSX_SPACE_IO,        /* ports: read as an IN would now, without effects; written as OUT */
    MSX_SPACE_RAM,       /* the RAM, 0000h-FFFFh by its own addresses */
    MSX_SPACE_VRAM,      /* the VDP's, 0000h-3FFFh (the V9938's to 1FFFFh) */
    MSX_SPACE_VDP,       /* the VDP's registers 0-7 (the V9938's 0-46) */
    MSX_SPACE_AY,        /* the AY's registers 0-15 */
    MSX_SPACE_ROM        /* the first cartridge slot's ROM by its offsets (0 bytes: none) */
};

/* Registers: the Z80's (Z80_DEBUG_REG_*), then the machine's. */
enum {
    MSX_REG_SLOT = Z80_DEBUG_REG_COUNT,
    MSX_REG_VDPS,
    MSX_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_DEBUG_H */
