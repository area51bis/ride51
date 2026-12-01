/*
 * emu/z80debug/z80_debug.h - What every Z80 machine's debug target has
 * (D-050): the Z80's registers (main and alternate, I, R, IM, IFF1/2,
 * MEMPTR) and the T-state, its flags and halves, disassembly from the
 * memory the CPU sees, the goals' Z80 part (step over CALL, RST and the
 * repeating block instructions whole; a HALT stepped by the interrupt
 * that ends it), execution breakpoints as the machine's, and memory, port
 * and interrupt breakpoints as its watches (z80_watch.h).
 *
 * A machine's target embeds a Z80Debug as its first member, gives it its
 * operations (Z80DebugOps) and fills the target's description, registers
 * and memory itself; z80_debug_init sets the rest of the RdpTarget.
 *
 * Ownership: borrows the CPU and the machine. Thread-safety: none.
 */
#ifndef EMU_Z80DEBUG_Z80_DEBUG_H
#define EMU_Z80DEBUG_Z80_DEBUG_H

#include "emu/z80/z80.h"
#include "emu/z80/z80_watch.h"
#include "rdp/rdp.h"
#include "rdp/rdp_goals.h"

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

/* The register pairs' halves, for the start of a machine's RdpField table. */
#define Z80_DEBUG_HALVES(hi, lo, reg) { hi, reg, 8, 8, 1 }, { lo, reg, 0, 8, 1 }
#define Z80_DEBUG_FIELDS                                                                   \
    Z80_DEBUG_HALVES("A", "F", Z80_DEBUG_REG_AF),                                           \
    Z80_DEBUG_HALVES("B", "C", Z80_DEBUG_REG_BC),                                           \
    Z80_DEBUG_HALVES("D", "E", Z80_DEBUG_REG_DE),                                           \
    Z80_DEBUG_HALVES("H", "L", Z80_DEBUG_REG_HL),                                           \
    Z80_DEBUG_HALVES("IXH", "IXL", Z80_DEBUG_REG_IX),                                       \
    Z80_DEBUG_HALVES("IYH", "IYL", Z80_DEBUG_REG_IY)
#define Z80_DEBUG_FIELD_COUNT 12u

/* The flags, the view and the pointers into memory space 0 (the CPU's). */
extern const RdpFlag    z80_debug_flags[8];
extern const RdpView    z80_debug_views[1];
extern const RdpPointer z80_debug_pointers[6];

#define Z80_DEBUG_CAN                                                                      \
    (RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |                   \
     RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY |    \
     RDP_CAN_BREAK_IO | RDP_CAN_BREAK_INTERRUPT)

/* What the machine does for its target (`machine` its own pointer). */
typedef struct Z80DebugOps {
    /* A byte as the CPU reads it now, without effects. */
    uint8_t (*peek)(void *machine, uint16_t address);
    void    (*set_breakpoint)(void *machine, uint16_t address, bool on);
    void    (*set_watches)(void *machine, const Z80Watch *list, unsigned count);
    /* Runs one instruction or about a millisecond; RDP_STOP_BREAK with
     * info->breakpoint the watch met (-1: an execution breakpoint). */
    RdpStop (*execute)(void *machine, bool one, RdpStopInfo *info);
    /* RST `address`: whether it comes back, and where (`length` past PC,
     * 1 to begin with). NULL: every one does, as a call. */
    bool    (*restart)(void *machine, uint8_t address, unsigned *length);
} Z80DebugOps;

/* RAM breakpoints by a bank's bytes (space `space`, segment the bank). */
typedef struct Z80DebugBanks {
    unsigned space;              /* 0: none */
    unsigned count;
    uint32_t size;
} Z80DebugBanks;

typedef struct Z80Debug {
    Z80               *z;
    const Z80DebugOps *ops;
    void              *machine;
    Z80DebugBanks      banks;
    RdpTarget          target;
    RdpGoals           goals;
    uint16_t          *breaks;       /* the machine's breakpoints this target set */
    unsigned           break_count;
} Z80Debug;

/* The target (user: `d`, the machine's target that starts with it):
 * disassembly, position and the goals set; the machine sets describe,
 * the registers' and memory's functions, translate. */
void z80_debug_init(Z80Debug *d, Z80 *z, const Z80DebugOps *ops, void *machine);
/* Clears its breakpoints and watches. */
void z80_debug_fini(Z80Debug *d);

/* The Z80's registers (Z80_DEBUG_REG_COUNT values), one written (false if
 * it cannot be: the T-state is time, not a register). */
void z80_debug_read_registers(const Z80 *z, RdpValue *values);
bool z80_debug_write_register(Z80 *z, unsigned index, uint64_t value);

CORE_EXTERN_C_END

#endif /* EMU_Z80DEBUG_Z80_DEBUG_H */
