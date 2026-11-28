/*
 * emu/pc/pc_debug.h - The PC as a debug target (08, D-048 step 4, D-050).
 *
 * Implements the RIDE51 debug protocol's target over a PcMachine: the
 * 386's and the 387's registers and flags described (ST0-ST7 as ST(i),
 * from TOP), memory by segment:offset (real and V86 mode), by
 * selector:offset (protected mode, from the descriptor tables), linear or
 * physical (through the page tables), disassembly, execution breakpoints (the CPU's,
 * free while running), memory (by physical address, as the address maps
 * when they are set), I/O and interrupt breakpoints (the CPU's watches),
 * conditions and hit counts, and the goals (rdp_goals.h). Step over runs CALL,
 * INT, INTO and repeated string instructions whole; code addresses are
 * physical.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_PC_PC_DEBUG_H
#define EMU_PC_PC_DEBUG_H

#include "emu/pc/pc_machine.h"
#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

typedef struct PcDebug PcDebug;

/* The machine stopped by a trap: `ended` says whether the program ended
 * (and its exit code), else it is a fault. */
typedef bool (*PcDebugEnded)(void *user, int *exit_code);

PcDebug *pc_debug_create(PcMachine *machine, PcDebugEnded ended, void *user);
void     pc_debug_destroy(PcDebug *debug);

const RdpTarget *pc_debug_target(PcDebug *debug);

/* Address spaces. */
enum {
    PC_SPACE_MEMORY,     /* segment:offset, as real mode addresses it */
    PC_SPACE_LINEAR,     /* linear addresses (A20 applied) */
    PC_SPACE_PHYSICAL,   /* physical addresses */
    PC_SPACE_IO,         /* I/O ports: read without changing anything (pc_machine_peek),
                          * written as an OUT does */
    PC_SPACE_PROTECTED   /* selector:offset (32 bits), as protected mode addresses it */
};

/* Registers, in the description's order. */
enum {
    PC_REG_EAX, PC_REG_ECX, PC_REG_EDX, PC_REG_EBX, PC_REG_ESP, PC_REG_EBP, PC_REG_ESI,
    PC_REG_EDI, PC_REG_EIP, PC_REG_EFLAGS, PC_REG_ES, PC_REG_CS, PC_REG_SS, PC_REG_DS,
    PC_REG_FS, PC_REG_GS, PC_REG_CR0, PC_REG_ST0, PC_REG_FCW = PC_REG_ST0 + 8, PC_REG_FSW,
    PC_REG_FTW, PC_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_DEBUG_H */
