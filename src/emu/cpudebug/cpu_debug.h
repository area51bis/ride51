/*
 * emu/cpudebug/cpu_debug.h - What every machine's debug target has, whatever its CPU (D-050):
 * disassembly from the memory the CPU sees, the position, the goals (rdp_goals) over the
 * CPU's part, execution breakpoints as the machine's and memory, port and interrupt
 * breakpoints as its watches (emu_watch.h).
 *
 * A CPU's part (z80_debug.h, m6502_debug.h) embeds an CpuDebug as its first member, and a
 * machine's target that part as its own first: the target's user is the CpuDebug. The CPU's
 * part gives its goal operations (with cpu_debug's code_address, set_breakpoints,
 * set_watches and execute) and its decoder; the machine gives its operations (CpuDebugOps)
 * and fills the target's description, registers and memory itself.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_CPUDEBUG_CPU_DEBUG_H
#define EMU_CPUDEBUG_CPU_DEBUG_H

#include "emu/common/emu_watch.h"
#include "rdp/rdp.h"
#include "rdp/rdp_goals.h"

CORE_EXTERN_C_BEGIN

/* What the machine does for its target (`machine` its own pointer). */
typedef struct CpuDebugOps {
    /* A byte as the CPU reads it now, without effects. */
    uint8_t (*peek)(void *machine, uint16_t address);
    void    (*set_breakpoint)(void *machine, uint16_t address, bool on);
    void    (*set_watches)(void *machine, const EmuWatch *list, unsigned count);
    /* Runs one instruction or about a millisecond; RDP_STOP_BREAK with info->breakpoint the
     * watch met (-1: an execution breakpoint). */
    RdpStop (*execute)(void *machine, bool one, RdpStopInfo *info);
} CpuDebugOps;

/* The CPU's instruction at `address` (`user` the target): its length, flow and text. */
typedef void (*CpuDebugDecode)(void *user, uint16_t address, RdpInsn *out);

/* RAM breakpoints by a bank's bytes (space `space`, segment the bank). */
typedef struct CpuDebugBanks {
    unsigned space;              /* 0: none */
    unsigned count;
    uint32_t size;
} CpuDebugBanks;

typedef struct CpuDebug {
    const CpuDebugOps *ops;
    void              *machine;
    const RdpGoalOps  *cpu;          /* the CPU part's goal operations */
    CpuDebugDecode     decode;
    CpuDebugBanks      banks;
    uint32_t           vectors;      /* interrupt breakpoints on vectors below this */
    bool               ports;        /* port breakpoints */
    RdpTarget          target;
    RdpGoals           goals;
    uint16_t          *breaks;       /* the machine's breakpoints this target set */
    unsigned           break_count;
} CpuDebug;

/* The target: disassembly, position and the goals set (`cpu` and `decode` the CPU part's;
 * interrupts watched by vectors below `vectors`, ports if `ports`). */
void cpu_debug_init(CpuDebug *d, const RdpGoalOps *cpu, CpuDebugDecode decode,
                    uint32_t vectors, bool ports, const CpuDebugOps *ops, void *machine);
/* Clears its breakpoints and watches. */
void cpu_debug_fini(CpuDebug *d);

/* The goal operations every CPU's part takes from here (`user` the CpuDebug). */
bool    cpu_debug_code_address(void *user, const RdpAddress *at, uint64_t *out);
void    cpu_debug_set_breakpoints(void *user, const uint64_t *at, unsigned count);
bool    cpu_debug_set_watches(void *user, const RdpBreak *list, unsigned count);
RdpStop cpu_debug_execute(void *user, bool one, RdpStopInfo *info);

/* A byte as the CPU reads it now, without effects. */
CORE_INLINE uint8_t cpu_debug_peek(const CpuDebug *d, uint16_t address)
{
    return d->ops->peek(d->machine, address);
}

CORE_EXTERN_C_END

#endif /* EMU_CPUDEBUG_CPU_DEBUG_H */
