/*
 * emu/nes/nes_debug.h - The NES as a debug target (18 §11 step 6, D-050).
 *
 * Implements the RIDE51 debug protocol's target over a NesMachine, on the 6502's common part
 * (m6502_debug.h: its registers, disassembly, the goals, execution, memory and interrupt
 * breakpoints): after the 6502's registers, the PPU's (PPUCTRL, PPUMASK, OAMADDR: written
 * as the CPU writes them; PPUSTATUS, V, T, its fine X and its write toggle W read only),
 * the banks the mapper shows (PRG0-3: the 8 KB slots at 8000h-FFFFh, CHR0-7: the PPU's 1 KB
 * pages, as bank numbers; read only: each mapper sets them through its own registers), and
 * the counters (CYCLE: CPU cycles since the machine was made, FRAME, LINE and DOT: the PPU's
 * next dot; read only).
 * Spaces: memory as the CPU sees it (read without effects; written where the CPU writes
 * memory: the RAM, the cartridge's RAM), the 2 KB of RAM by its own addresses (translated
 * to and from 0000h-1FFFh), the PRG ROM and the CHR by their offsets (the PRG translated to
 * and from 8000h-FFFFh where it is paged; its code seen through 8 KB windows, D-110), the
 * cartridge's RAM (translated to and from 6000h-7FFFh while it is on), the PPU's memory
 * (0000h-3FFFh: the pattern tables, the nametables, the palette), OAM, and 4000h-4017h as
 * last written (the APU's registers are write only; written as the CPU writes them, 4014h an
 * OAM DMA). Breakpoints on the RAM's bytes meet them at all four of their addresses.
 *
 * Limitations: a NES program never ends, so the target never says ENDED.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_NES_NES_DEBUG_H
#define EMU_NES_NES_DEBUG_H

#include "emu/m6502debug/m6502_debug.h"
#include "emu/nes/nes_machine.h"

CORE_EXTERN_C_BEGIN

typedef struct NesDebug NesDebug;

NesDebug *nes_debug_create(NesMachine *machine);
/* Clears the breakpoints and watches it set. */
void      nes_debug_destroy(NesDebug *debug);

const RdpTarget *nes_debug_target(NesDebug *debug);

/* Address spaces. */
enum {
    NES_SPACE_MEMORY,    /* what the CPU sees, 0000h-FFFFh */
    NES_SPACE_RAM,       /* the RAM, 0000h-07FFh */
    NES_SPACE_PRG,       /* the PRG ROM by its offset */
    NES_SPACE_CHR,       /* the CHR ROM or RAM by its offset */
    NES_SPACE_SRAM,      /* the cartridge's RAM (0 bytes without one) */
    NES_SPACE_VRAM,      /* the PPU's memory, 0000h-3FFFh */
    NES_SPACE_OAM,       /* 00h-FFh */
    NES_SPACE_IO         /* 4000h-4017h as last written, 00h-17h */
};

/* Registers: the 6502's (M6502_DEBUG_REG_*), then the machine's. */
enum {
    NES_REG_PPUCTRL = M6502_DEBUG_REG_COUNT,
    NES_REG_PPUMASK,
    NES_REG_PPUSTATUS,
    NES_REG_OAMADDR,
    NES_REG_V,
    NES_REG_T,
    NES_REG_FX,
    NES_REG_W,
    NES_REG_PRG0,
    NES_REG_CHR0 = NES_REG_PRG0 + 4,
    NES_REG_CYCLE = NES_REG_CHR0 + 8,
    NES_REG_FRAME,
    NES_REG_LINE,
    NES_REG_DOT,
    NES_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_DEBUG_H */
