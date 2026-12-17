/*
 * emu/w65816debug/w65816_debug.h - What every 65816 machine's debug target has (D-050), on
 * the part every CPU shares (cpu_debug.h): the 65816's registers (A, X, Y, S, D, DB, P, E
 * and PC with its bank), P's flags and E, its disassembly (w65816isa, the immediates' widths
 * as P has them now), the goals' 65816 part (JSR, JSL, BRK and COP stepped over whole; out
 * by RTS, RTL and RTI; WAI waiting), interrupt breakpoints by their vectors' addresses
 * (w65816_watch.h). Code addresses are 24 bits: the bank and PC.
 *
 * A machine's target embeds a W65816Debug as its first member, gives it its operations
 * (CpuDebugOps, addresses of 24 bits) and fills the target's description, registers and
 * memory itself; w65816_debug_init sets the rest of the RdpTarget.
 *
 * Ownership: borrows the CPU and the machine. Thread-safety: none.
 */
#ifndef EMU_W65816DEBUG_W65816_DEBUG_H
#define EMU_W65816DEBUG_W65816_DEBUG_H

#include "emu/cpudebug/cpu_debug.h"
#include "emu/w65816/w65816.h"

CORE_EXTERN_C_BEGIN

/* The registers every 65816 target has first, in this order (PC with its bank: PBR:PC). */
enum {
    W65816_DEBUG_REG_A, W65816_DEBUG_REG_X, W65816_DEBUG_REG_Y, W65816_DEBUG_REG_S,
    W65816_DEBUG_REG_D, W65816_DEBUG_REG_DB, W65816_DEBUG_REG_P, W65816_DEBUG_REG_E,
    W65816_DEBUG_REG_PC, W65816_DEBUG_REG_COUNT
};

/* Their descriptions, for the start of a machine's RdpRegister table. */
#define W65816_DEBUG_REGISTERS                                                             \
    { "A", 16, RDP_REG_GENERAL }, { "X", 16, RDP_REG_GENERAL },                             \
    { "Y", 16, RDP_REG_GENERAL }, { "S", 16, RDP_REG_STACK },                               \
    { "D", 16, RDP_REG_GENERAL }, { "DB", 8, RDP_REG_SEGMENT },                             \
    { "P", 8, RDP_REG_FLAGS },    { "E", 1, RDP_REG_FLAGS },                                \
    { "PC", 24, RDP_REG_POINTER }

/* Their fields, for the start of a machine's RdpField table (one that names fields shows
 * only them: S, P, E and PC show as the pointers and the flags). */
#define W65816_DEBUG_FIELDS                                                                \
    { "A", W65816_DEBUG_REG_A, 0, 16, 1 }, { "X", W65816_DEBUG_REG_X, 0, 16, 1 },           \
    { "Y", W65816_DEBUG_REG_Y, 0, 16, 1 }, { "D", W65816_DEBUG_REG_D, 0, 16, 1 },           \
    { "DB", W65816_DEBUG_REG_DB, 0, 8, 1 }

/* The flags (E last), the view and the pointers into memory space 0 (the CPU's). */
extern const RdpFlag    w65816_debug_flags[9];
extern const RdpView    w65816_debug_views[1];
extern const RdpPointer w65816_debug_pointers[3];

#define W65816_DEBUG_CAN                                                                   \
    (RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |                   \
     RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY |    \
     RDP_CAN_BREAK_INTERRUPT)

typedef struct W65816Debug {
    CpuDebug base;          /* first: the target's user */
    W65816  *c;
} W65816Debug;

/* The target (user: `d`, the machine's target that starts with it): the common part
 * (cpu_debug.h; cpu_debug_fini ends it) over the 65816, with 24-bit addresses; the machine
 * sets describe, the registers' and memory's functions, translate, and the banks. */
void w65816_debug_init(W65816Debug *d, W65816 *c, const CpuDebugOps *ops, void *machine);

/* The 65816's registers (W65816_DEBUG_REG_COUNT values), one written (false if it cannot
 * be: a value too wide; in emulation mode M and X stay set and S's high byte 01h; X set
 * keeps the index registers' high bytes 0). */
void w65816_debug_read_registers(const W65816 *c, RdpValue *values);
bool w65816_debug_write_register(W65816 *c, unsigned index, uint64_t value);

CORE_EXTERN_C_END

#endif /* EMU_W65816DEBUG_W65816_DEBUG_H */
