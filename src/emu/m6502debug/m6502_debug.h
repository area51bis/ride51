/*
 * emu/m6502debug/m6502_debug.h - What every 6502 machine's debug target has (D-050), on the
 * part every CPU shares (cpu_debug.h): the 6502's registers (A, X, Y, S, P, PC), P's flags,
 * its disassembly (m6502isa), the goals' 6502 part (step over JSR and BRK whole; out by
 * RTS and RTI), interrupt breakpoints by their vectors' addresses (m6502_watch.h).
 *
 * A machine's target embeds an M6502Debug as its first member, gives it its operations
 * (CpuDebugOps) and fills the target's description, registers and memory itself;
 * m6502_debug_init sets the rest of the RdpTarget.
 *
 * Ownership: borrows the CPU and the machine. Thread-safety: none.
 */
#ifndef EMU_M6502DEBUG_M6502_DEBUG_H
#define EMU_M6502DEBUG_M6502_DEBUG_H

#include "emu/cpudebug/cpu_debug.h"
#include "emu/m6502/m6502.h"

CORE_EXTERN_C_BEGIN

/* The registers every 6502 target has first, in this order. */
enum {
    M6502_DEBUG_REG_A, M6502_DEBUG_REG_X, M6502_DEBUG_REG_Y, M6502_DEBUG_REG_S,
    M6502_DEBUG_REG_P, M6502_DEBUG_REG_PC, M6502_DEBUG_REG_COUNT
};

/* Their descriptions, for the start of a machine's RdpRegister table. */
#define M6502_DEBUG_REGISTERS                                                              \
    { "A", 8, RDP_REG_GENERAL }, { "X", 8, RDP_REG_GENERAL },                               \
    { "Y", 8, RDP_REG_GENERAL }, { "S", 8, RDP_REG_STACK },                                 \
    { "P", 8, RDP_REG_FLAGS },   { "PC", 16, RDP_REG_POINTER }

/* Their fields, for the start of a machine's RdpField table (one that names fields shows
 * only them: S, P and PC show as the pointers and the flags). */
#define M6502_DEBUG_FIELDS                                                                 \
    { "A", M6502_DEBUG_REG_A, 0, 8, 1 }, { "X", M6502_DEBUG_REG_X, 0, 8, 1 },               \
    { "Y", M6502_DEBUG_REG_Y, 0, 8, 1 }

/* The flags, the view and the pointers into memory space 0 (the CPU's). */
extern const RdpFlag    m6502_debug_flags[8];
extern const RdpView    m6502_debug_views[1];
extern const RdpPointer m6502_debug_pointers[2];

#define M6502_DEBUG_CAN                                                                    \
    (RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |                   \
     RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY |    \
     RDP_CAN_BREAK_INTERRUPT)

typedef struct M6502Debug {
    CpuDebug base;          /* first: the target's user */
    M6502   *c;
} M6502Debug;

/* The target (user: `d`, the machine's target that starts with it): the common part
 * (cpu_debug.h; cpu_debug_fini ends it) over the 6502; the machine sets describe, the
 * registers' and memory's functions, translate, and the banks. */
void m6502_debug_init(M6502Debug *d, M6502 *c, const CpuDebugOps *ops, void *machine);

/* The 6502's registers (M6502_DEBUG_REG_COUNT values), one written (false if it cannot be:
 * P's bit 5 is always 1, B no flip-flop). */
void m6502_debug_read_registers(const M6502 *c, RdpValue *values);
bool m6502_debug_write_register(M6502 *c, unsigned index, uint64_t value);

CORE_EXTERN_C_END

#endif /* EMU_M6502DEBUG_M6502_DEBUG_H */
