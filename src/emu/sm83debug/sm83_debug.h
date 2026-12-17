/*
 * emu/sm83debug/sm83_debug.h - What every SM83 machine's debug target has (D-050), on the
 * part every CPU shares (cpu_debug.h): the SM83's registers (AF, BC, DE, HL, SP, PC, IME),
 * their halves and F's flags, its disassembly (sm83isa, RGBDS's syntax), the goals' SM83
 * part (step over CALL and RST whole; out by RET and RETI; a HALT stepped by the interrupt
 * that ends it), interrupt breakpoints by their vectors' addresses (sm83_watch.h).
 *
 * A machine's target embeds an Sm83Debug as its first member, gives it its operations
 * (CpuDebugOps) and fills the target's description, registers and memory itself;
 * sm83_debug_init sets the rest of the RdpTarget.
 *
 * Ownership: borrows the CPU and the machine. Thread-safety: none.
 */
#ifndef EMU_SM83DEBUG_SM83_DEBUG_H
#define EMU_SM83DEBUG_SM83_DEBUG_H

#include "emu/cpudebug/cpu_debug.h"
#include "emu/sm83/sm83.h"

CORE_EXTERN_C_BEGIN

/* The registers every SM83 target has first, in this order. */
enum {
    SM83_DEBUG_REG_AF, SM83_DEBUG_REG_BC, SM83_DEBUG_REG_DE, SM83_DEBUG_REG_HL,
    SM83_DEBUG_REG_SP, SM83_DEBUG_REG_PC, SM83_DEBUG_REG_IME, SM83_DEBUG_REG_COUNT
};

/* Their descriptions, for the start of a machine's RdpRegister table. */
#define SM83_DEBUG_REGISTERS                                                               \
    { "AF", 16, RDP_REG_GENERAL }, { "BC", 16, RDP_REG_GENERAL },                           \
    { "DE", 16, RDP_REG_GENERAL }, { "HL", 16, RDP_REG_GENERAL },                           \
    { "SP", 16, RDP_REG_STACK },   { "PC", 16, RDP_REG_POINTER },                           \
    { "IME", 1, RDP_REG_CONTROL }

/* The pairs' halves, for the start of a machine's RdpField table. */
#define SM83_DEBUG_HALVES(hi, lo, reg) { hi, reg, 8, 8, 1 }, { lo, reg, 0, 8, 1 }
#define SM83_DEBUG_FIELDS                                                                  \
    SM83_DEBUG_HALVES("A", "F", SM83_DEBUG_REG_AF),                                         \
    SM83_DEBUG_HALVES("B", "C", SM83_DEBUG_REG_BC),                                         \
    SM83_DEBUG_HALVES("D", "E", SM83_DEBUG_REG_DE),                                         \
    SM83_DEBUG_HALVES("H", "L", SM83_DEBUG_REG_HL)

/* The flags, the view and the pointers into memory space 0 (the CPU's). */
extern const RdpFlag    sm83_debug_flags[4];
extern const RdpView    sm83_debug_views[1];
extern const RdpPointer sm83_debug_pointers[5];

#define SM83_DEBUG_CAN                                                                     \
    (RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |                   \
     RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY |    \
     RDP_CAN_BREAK_INTERRUPT)

typedef struct Sm83Debug {
    CpuDebug base;          /* first: the target's user */
    Sm83    *c;
} Sm83Debug;

/* The target (user: `d`, the machine's target that starts with it): the common part
 * (cpu_debug.h; cpu_debug_fini ends it) over the SM83; the machine sets describe, the
 * registers' and memory's functions, translate, and the banks. */
void sm83_debug_init(Sm83Debug *d, Sm83 *c, const CpuDebugOps *ops, void *machine);

/* The SM83's registers (SM83_DEBUG_REG_COUNT values), one written (false if it cannot be:
 * F's low four bits are always 0). */
void sm83_debug_read_registers(const Sm83 *c, RdpValue *values);
bool sm83_debug_write_register(Sm83 *c, unsigned index, uint64_t value);

CORE_EXTERN_C_END

#endif /* EMU_SM83DEBUG_SM83_DEBUG_H */
