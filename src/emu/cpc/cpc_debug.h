/*
 * emu/cpc/cpc_debug.h - The CPC as a debug target (15 §9 step 6, D-050).
 *
 * Implements the RIDE51 debug protocol's target over a CpcMachine, on the
 * Z80's common part (z80_debug.h: its registers, disassembly, the goals,
 * execution, memory, port and interrupt breakpoints): after the Z80's
 * registers, the Gate Array's mode register (RMR: the mode, bit 2 the
 * lower ROM off, bit 3 the upper ROM off), the PAL's RAM configuration
 * (RAM, 0-7 on the 6128) and the upper ROM selected (ROM); written, the
 * memory map follows. Spaces: memory as the CPU sees it (the ROMs where
 * they are enabled; written: the RAM, as the CPU writes), I/O ports (read
 * without effects, written as an OUT), the RAM banks whether paged or not
 * (segment the bank; addresses translated to and from what the CPU
 * sees), the AY's 16 registers, the CRTC's 18 registers (as written,
 * whether the chip reads them back or not) and the Gate Array's 17 inks
 * (16 the border). Breakpoints on a bank's bytes meet the RAM wherever
 * it is paged (not a read of the ROM over it).
 *
 * Limitations: a CPC program never ends, so the target never says ENDED.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_CPC_CPC_DEBUG_H
#define EMU_CPC_CPC_DEBUG_H

#include "emu/cpc/cpc_machine.h"
#include "emu/z80debug/z80_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct CpcDebug CpcDebug;

CpcDebug *cpc_debug_create(CpcMachine *machine);
/* Clears the breakpoints and watches it set. */
void      cpc_debug_destroy(CpcDebug *debug);

const RdpTarget *cpc_debug_target(CpcDebug *debug);

/* Address spaces. */
enum {
    CPC_SPACE_MEMORY,    /* what the CPU sees, 0000h-FFFFh */
    CPC_SPACE_IO,        /* ports: read as an IN would now, without effects; written as OUT */
    CPC_SPACE_BANK,      /* RAM bank (segment) 0-3 (the 464) or 0-7, offset 0000h-3FFFh */
    CPC_SPACE_AY,        /* the AY's registers 0-15 */
    CPC_SPACE_CRTC,      /* the CRTC's registers 0-17 */
    CPC_SPACE_INK        /* the Gate Array's inks 0-15, 16 the border */
};

/* Registers: the Z80's (Z80_DEBUG_REG_*), then the machine's. */
enum {
    CPC_REG_RMR = Z80_DEBUG_REG_COUNT,
    CPC_REG_RAM,
    CPC_REG_ROM,
    CPC_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_DEBUG_H */
