/*
 * emu/zx/zx_debug.h - The Spectrum as a debug target (08, D-050, D-052
 * step 3).
 *
 * Implements the RIDE51 debug protocol's target over a ZxMachine: the
 * Z80's registers (main and alternate, I, R, IM, IFF1/2, MEMPTR) and the
 * T-state of the frame, its flags, memory as the CPU sees it, I/O ports
 * (read without effects, written as an OUT); on the 128K also port 7FFDh
 * as a register (written: the paging changes, lock and all; the +2A's
 * 1FFDh too), every RAM
 * bank whether paged or not (space "bank": the bank as the segment, and
 * addresses translated to and from what the CPU sees) and the AY's 16
 * registers (space "ay"; Turbo Sound's second chip's at 10h-1Fh);
 * disassembly from the opcode map, execution breakpoints (the machine's,
 * free while running), memory breakpoints by the CPU's addresses or a
 * bank's bytes (space "bank"),
 * port breakpoints (a port below 100h by its low byte) and interrupt
 * breakpoints (vectors as ZX_VECTOR_* says: RST n and IM 0/1 by their
 * address, IM 2 at 100h + the bus's byte), the machine's watches, and the
 * goals (rdp_goals.h). Step over runs CALL, RST and the repeating block
 * instructions (LDIR, OTIR...) whole; the ROM's restarts as they come
 * back (ZxModel.rom_kinds): the 48K BASIC's RST 28h after its
 * calculator's literals (up to end-calc), the 128K editor's after the
 * word that follows; their RST 08h (an error report) never does, so a
 * step over it steps into it. A HALT is stepped by waiting for the
 * interrupt that ends it, which runs whole too.
 *
 * Limitations: a calculator's literals are looked through up to their
 * first end-calc (a stream whose jumps reach a later one comes back
 * elsewhere: the step runs on until a breakpoint or a pause). A Spectrum
 * program never ends, so the target never says ENDED.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_ZX_ZX_DEBUG_H
#define EMU_ZX_ZX_DEBUG_H

#include "emu/zx/zx_machine.h"
#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

typedef struct ZxDebug ZxDebug;

ZxDebug *zx_debug_create(ZxMachine *machine);
/* Clears the breakpoints it set. */
void     zx_debug_destroy(ZxDebug *debug);

const RdpTarget *zx_debug_target(ZxDebug *debug);

/* Address spaces. */
enum {
    ZX_SPACE_MEMORY,     /* what the CPU sees, 0000h-FFFFh */
    ZX_SPACE_IO,         /* ports: read as an IN would now, without effects; written as OUT */
    ZX_SPACE_BANK,       /* 128K: RAM bank (segment) 0-7, offset 0000h-3FFFh */
    ZX_SPACE_AY          /* 128K: the AY's registers 0-15 (Turbo Sound's second: 10h-1Fh) */
};

/* Registers, in the description's order (the 48K's ZX_REG_COUNT, the
 * 128K's ZX_REG_COUNT_128K: port 7FFDh after them; the +2A's
 * ZX_REG_COUNT_PLUS2A: 1FFDh after that). */
enum {
    ZX_REG_AF, ZX_REG_BC, ZX_REG_DE, ZX_REG_HL, ZX_REG_IX, ZX_REG_IY, ZX_REG_SP, ZX_REG_PC,
    ZX_REG_AF2, ZX_REG_BC2, ZX_REG_DE2, ZX_REG_HL2, ZX_REG_I, ZX_REG_R, ZX_REG_IM,
    ZX_REG_IFF1, ZX_REG_IFF2, ZX_REG_WZ, ZX_REG_T, ZX_REG_COUNT,
    ZX_REG_7FFD = ZX_REG_COUNT, ZX_REG_COUNT_128K,
    ZX_REG_1FFD = ZX_REG_COUNT_128K, ZX_REG_COUNT_PLUS2A
};

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_DEBUG_H */
