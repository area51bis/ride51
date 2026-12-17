/*
 * emu/m68kdebug/m68k_debug.h - What every 68000 machine's debug target has (D-050, D-149),
 * on the part every CPU shares (cpu_debug.h): the 68000's registers (D0-D7, A0-A7, USP,
 * SSP, PC, SR), SR's flags, its disassembly (m68kisa, GNU as's syntax), the goals' 68000 part
 * (BSR, JSR and TRAP stepped over whole; out by RTS, RTR and RTE; STOP waiting), exception
 * breakpoints by their vector numbers (m68k_watch.h). Code addresses are 24 bits.
 *
 * Stopped by STOP, the CPU stands at the instruction after it (where the interrupt
 * returns): PC reads so.
 *
 * A machine's target embeds an M68kDebug as its first member, gives it its operations
 * (CpuDebugOps, addresses of 24 bits) and fills the target's description, registers and
 * memory itself; m68k_debug_init sets the rest of the RdpTarget.
 *
 * Ownership: borrows the CPU and the machine. Thread-safety: none.
 */
#ifndef EMU_M68KDEBUG_M68K_DEBUG_H
#define EMU_M68KDEBUG_M68K_DEBUG_H

#include "emu/cpudebug/cpu_debug.h"
#include "emu/m68k/m68k.h"

CORE_EXTERN_C_BEGIN

/* The registers every 68000 target has first, in this order (A7 the active stack
 * pointer, USP and SSP both whichever is). */
enum {
    M68K_DEBUG_REG_D0, M68K_DEBUG_REG_A0 = 8, M68K_DEBUG_REG_A7 = 15, M68K_DEBUG_REG_USP,
    M68K_DEBUG_REG_SSP, M68K_DEBUG_REG_PC, M68K_DEBUG_REG_SR, M68K_DEBUG_REG_COUNT
};

/* Their descriptions, for the start of a machine's RdpRegister table. */
#define M68K_DEBUG_REGISTERS                                                               \
    { "D0", 32, RDP_REG_GENERAL }, { "D1", 32, RDP_REG_GENERAL },                           \
    { "D2", 32, RDP_REG_GENERAL }, { "D3", 32, RDP_REG_GENERAL },                           \
    { "D4", 32, RDP_REG_GENERAL }, { "D5", 32, RDP_REG_GENERAL },                           \
    { "D6", 32, RDP_REG_GENERAL }, { "D7", 32, RDP_REG_GENERAL },                           \
    { "A0", 32, RDP_REG_GENERAL }, { "A1", 32, RDP_REG_GENERAL },                           \
    { "A2", 32, RDP_REG_GENERAL }, { "A3", 32, RDP_REG_GENERAL },                           \
    { "A4", 32, RDP_REG_GENERAL }, { "A5", 32, RDP_REG_GENERAL },                           \
    { "A6", 32, RDP_REG_GENERAL }, { "A7", 32, RDP_REG_STACK },                             \
    { "USP", 32, RDP_REG_GENERAL }, { "SSP", 32, RDP_REG_GENERAL },                         \
    { "PC", 24, RDP_REG_POINTER }, { "SR", 16, RDP_REG_FLAGS }

/* Their fields, for the start of a machine's RdpField table (one that names fields shows
 * only them: A7, PC and SR show as the pointers and the flags), in view 0. */
#define M68K_DEBUG_FIELDS                                                                  \
    { "D0", 0, 0, 32, 1 },  { "D1", 1, 0, 32, 1 },  { "D2", 2, 0, 32, 1 },                  \
    { "D3", 3, 0, 32, 1 },  { "D4", 4, 0, 32, 1 },  { "D5", 5, 0, 32, 1 },                  \
    { "D6", 6, 0, 32, 1 },  { "D7", 7, 0, 32, 1 },  { "A0", 8, 0, 32, 1 },                  \
    { "A1", 9, 0, 32, 1 },  { "A2", 10, 0, 32, 1 }, { "A3", 11, 0, 32, 1 },                 \
    { "A4", 12, 0, 32, 1 }, { "A5", 13, 0, 32, 1 }, { "A6", 14, 0, 32, 1 },                 \
    { "USP", M68K_DEBUG_REG_USP, 0, 32, 1 }, { "SSP", M68K_DEBUG_REG_SSP, 0, 32, 1 }

/* The flags (T, S, the interrupt mask, X, N, Z, V, C) and the pointers into memory space 0
 * (the CPU's), in the views `views` (0, RDP_ALWAYS: all); the view. */
#define M68K_DEBUG_FLAGS_IN(views)                                                         \
    { "T", M68K_DEBUG_REG_SR, 15, 1, views }, { "S", M68K_DEBUG_REG_SR, 13, 1, views },     \
    { "I", M68K_DEBUG_REG_SR, 8, 3, views },  { "X", M68K_DEBUG_REG_SR, 4, 1, views },      \
    { "N", M68K_DEBUG_REG_SR, 3, 1, views },  { "Z", M68K_DEBUG_REG_SR, 2, 1, views },      \
    { "V", M68K_DEBUG_REG_SR, 1, 1, views },  { "C", M68K_DEBUG_REG_SR, 0, 1, views }
#define M68K_DEBUG_POINTERS_IN(views)                                                      \
    { "PC", 0, RDP_NO_REGISTER, M68K_DEBUG_REG_PC, RDP_POINT_CODE, views, 0 },              \
    { "SP", 0, RDP_NO_REGISTER, M68K_DEBUG_REG_A7, RDP_POINT_STACK, views, 0 }
extern const RdpView m68k_debug_view;   /* "68000" */

#define M68K_DEBUG_CAN                                                                     \
    (RDP_CAN_WRITE_REGISTERS | RDP_CAN_WRITE_MEMORY | RDP_CAN_STEP_OVER |                   \
     RDP_CAN_STEP_OUT | RDP_CAN_STEP_RANGE | RDP_CAN_BREAK_EXEC | RDP_CAN_BREAK_MEMORY |    \
     RDP_CAN_BREAK_INTERRUPT)

typedef struct M68kDebug {
    CpuDebug base;          /* first: the target's user */
    M68k    *c;
} M68kDebug;

/* The target (user: `d`, the machine's target that starts with it): the common part
 * (cpu_debug.h; cpu_debug_fini ends it) over the 68000, with 24-bit addresses; the machine
 * sets describe, the registers' and memory's functions, translate, and the banks. */
void m68k_debug_init(M68kDebug *d, M68k *c, const CpuDebugOps *ops, void *machine);

/* The 68000's registers (M68K_DEBUG_REG_COUNT values), one written (false if it cannot
 * be: a value too wide, SR's bits the 68000 has not; PC written as a jump there). */
void m68k_debug_read_registers(const M68k *c, RdpValue *values);
bool m68k_debug_write_register(M68k *c, unsigned index, uint64_t value);

CORE_EXTERN_C_END

#endif /* EMU_M68KDEBUG_M68K_DEBUG_H */
