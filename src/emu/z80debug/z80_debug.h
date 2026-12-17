/*
 * emu/z80debug/z80_debug.h - What every Z80 machine's debug target has
 * (D-050), on the part every CPU shares (cpu_debug.h): the Z80's registers
 * (main and alternate, I, R, IM, IFF1/2, MEMPTR) and the T-state, its flags
 * and halves, its disassembly, the goals' Z80 part (step over CALL, RST and
 * the repeating block instructions whole; a HALT stepped by the interrupt
 * that ends it), port breakpoints and interrupt ones by the Z80's vectors
 * (z80_watch.h).
 *
 * A machine's target embeds a Z80Debug as its first member, gives it its
 * operations (Z80DebugOps) and fills the target's description, registers
 * and memory itself; z80_debug_init sets the rest of the RdpTarget.
 *
 * Ownership: borrows the CPU and the machine. Thread-safety: none.
 */
#ifndef EMU_Z80DEBUG_Z80_DEBUG_H
#define EMU_Z80DEBUG_Z80_DEBUG_H

#include "emu/cpudebug/cpu_debug.h"
#include "emu/z80/z80.h"

CORE_EXTERN_C_BEGIN

/* The registers every Z80 target has first, in this order. */
enum {
    Z80_DEBUG_REG_AF, Z80_DEBUG_REG_BC, Z80_DEBUG_REG_DE, Z80_DEBUG_REG_HL,
    Z80_DEBUG_REG_IX, Z80_DEBUG_REG_IY, Z80_DEBUG_REG_SP, Z80_DEBUG_REG_PC,
    Z80_DEBUG_REG_AF2, Z80_DEBUG_REG_BC2, Z80_DEBUG_REG_DE2, Z80_DEBUG_REG_HL2,
    Z80_DEBUG_REG_I, Z80_DEBUG_REG_R, Z80_DEBUG_REG_IM, Z80_DEBUG_REG_IFF1,
    Z80_DEBUG_REG_IFF2, Z80_DEBUG_REG_WZ, Z80_DEBUG_REG_T, Z80_DEBUG_REG_COUNT
};

/* Their descriptions, for the start of a machine's RdpRegister table. */
#define Z80_DEBUG_REGISTERS                                                                \
    { "AF", 16, RDP_REG_GENERAL },  { "BC", 16, RDP_REG_GENERAL },                          \
    { "DE", 16, RDP_REG_GENERAL },  { "HL", 16, RDP_REG_GENERAL },                          \
    { "IX", 16, RDP_REG_GENERAL },  { "IY", 16, RDP_REG_GENERAL },                          \
    { "SP", 16, RDP_REG_STACK },    { "PC", 16, RDP_REG_POINTER },                          \
    { "AF'", 16, RDP_REG_GENERAL }, { "BC'", 16, RDP_REG_GENERAL },                         \
    { "DE'", 16, RDP_REG_GENERAL }, { "HL'", 16, RDP_REG_GENERAL },                         \
    { "I", 8, RDP_REG_CONTROL },    { "R", 8, RDP_REG_CONTROL },                            \
    { "IM", 8, RDP_REG_CONTROL },   { "IFF1", 1, RDP_REG_CONTROL },                         \
    { "IFF2", 1, RDP_REG_CONTROL }, { "MEMPTR", 16, RDP_REG_CONTROL },                      \
    { "T", 32, RDP_REG_CONTROL }

/* The register pairs' halves, for the start of a machine's RdpField table: a Z80 whose
 * registers start at `base`, in the views `views` (a machine of several CPUs, rdp.h). */
#define Z80_DEBUG_HALVES(hi, lo, reg, views) { hi, reg, 8, 8, views }, { lo, reg, 0, 8, views }
#define Z80_DEBUG_FIELDS_IN(base, views)                                                   \
    Z80_DEBUG_HALVES("A", "F", (base) + Z80_DEBUG_REG_AF, views),                           \
    Z80_DEBUG_HALVES("B", "C", (base) + Z80_DEBUG_REG_BC, views),                           \
    Z80_DEBUG_HALVES("D", "E", (base) + Z80_DEBUG_REG_DE, views),                           \
    Z80_DEBUG_HALVES("H", "L", (base) + Z80_DEBUG_REG_HL, views),                           \
    Z80_DEBUG_HALVES("IXH", "IXL", (base) + Z80_DEBUG_REG_IX, views),                       \
    Z80_DEBUG_HALVES("IYH", "IYL", (base) + Z80_DEBUG_REG_IY, views)
#define Z80_DEBUG_FIELDS Z80_DEBUG_FIELDS_IN(0, 1)
#define Z80_DEBUG_FIELD_COUNT 12u

/* The flags and the pointers (into space `space`) of such a Z80. */
#define Z80_DEBUG_FLAGS_IN(base, views)                                                    \
    { "S", (base) + Z80_DEBUG_REG_AF, 7, 1, views },                                        \
    { "Z", (base) + Z80_DEBUG_REG_AF, 6, 1, views },                                        \
    { "Y", (base) + Z80_DEBUG_REG_AF, 5, 1, views },                                        \
    { "H", (base) + Z80_DEBUG_REG_AF, 4, 1, views },                                        \
    { "X", (base) + Z80_DEBUG_REG_AF, 3, 1, views },                                        \
    { "P/V", (base) + Z80_DEBUG_REG_AF, 2, 1, views },                                      \
    { "N", (base) + Z80_DEBUG_REG_AF, 1, 1, views },                                        \
    { "C", (base) + Z80_DEBUG_REG_AF, 0, 1, views }
#define Z80_DEBUG_POINTER(name, base, reg, kind, space, views)                             \
    { name, space, RDP_NO_REGISTER, (base) + (reg), kind, views, 0 }
#define Z80_DEBUG_POINTERS_IN(base, space, views)                                          \
    Z80_DEBUG_POINTER("PC", base, Z80_DEBUG_REG_PC, RDP_POINT_CODE, space, views),          \
    Z80_DEBUG_POINTER("SP", base, Z80_DEBUG_REG_SP, RDP_POINT_STACK, space, views),         \
    Z80_DEBUG_POINTER("HL", base, Z80_DEBUG_REG_HL, RDP_POINT_DATA, space, views),          \
    Z80_DEBUG_POINTER("DE", base, Z80_DEBUG_REG_DE, RDP_POINT_DATA, space, views),          \
    Z80_DEBUG_POINTER("IX", base, Z80_DEBUG_REG_IX, RDP_POINT_DATA, space, views),          \
    Z80_DEBUG_POINTER("IY", base, Z80_DEBUG_REG_IY, RDP_POINT_DATA, space, views)

/* The flags, the view and the pointers into memory space 0 (the CPU's). */
extern const RdpFlag    z80_debug_flags[8];
extern const RdpView    z80_debug_views[1];
extern const RdpPointer z80_debug_pointers[6];

#define Z80_DEBUG_CAN                                                                      \
    (RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |                   \
     RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY |    \
     RDP_CAN_BREAK_IO | RDP_CAN_BREAK_INTERRUPT)

/* What the machine does for its target: the common operations and, for RST `address`,
 * whether it comes back, and where (`length` past PC, 1 to begin with); NULL: every one does,
 * as a call. `waiting`: whether the CPU does not run now (the Mega Drive's Z80 held in reset
 * or without its bus), stepped as a HALT is, resuming where it stands; NULL: it always runs. */
typedef struct Z80DebugOps {
    CpuDebugOps machine;
    bool      (*restart)(void *machine, uint8_t address, unsigned *length);
    bool      (*waiting)(void *machine);
} Z80DebugOps;

typedef struct Z80Debug {
    CpuDebug           base;         /* first: the target's user */
    Z80               *z;
    const Z80DebugOps *ops;
} Z80Debug;

/* The target (user: `d`, the machine's target that starts with it): the common part
 * (cpu_debug.h; cpu_debug_fini ends it) over the Z80; the machine sets describe, the
 * registers' and memory's functions, translate, and the banks. */
void z80_debug_init(Z80Debug *d, Z80 *z, const Z80DebugOps *ops, void *machine);

/* The Z80's registers (Z80_DEBUG_REG_COUNT values), one written (false if
 * it cannot be: the T-state is time, not a register). */
void z80_debug_read_registers(const Z80 *z, RdpValue *values);
bool z80_debug_write_register(Z80 *z, unsigned index, uint64_t value);

CORE_EXTERN_C_END

#endif /* EMU_Z80DEBUG_Z80_DEBUG_H */
