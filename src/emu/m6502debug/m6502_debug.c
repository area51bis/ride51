/*
 * emu/m6502debug/m6502_debug.c - A 6502 machine's debug target, the 6502's part (see
 * m6502_debug.h).
 */
#include "emu/m6502debug/m6502_debug.h"

#include "emu/m6502/m6502_watch.h"
#include "m6502isa/m6502isa.h"

#include <stddef.h>

#define STACK_PAGE 0x100u

const RdpFlag m6502_debug_flags[8] = {
    { "N", M6502_DEBUG_REG_P, 7, 1 }, { "V", M6502_DEBUG_REG_P, 6, 1 },
    { "U", M6502_DEBUG_REG_P, 5, 1 }, { "B", M6502_DEBUG_REG_P, 4, 1 },
    { "D", M6502_DEBUG_REG_P, 3, 1 }, { "I", M6502_DEBUG_REG_P, 2, 1 },
    { "Z", M6502_DEBUG_REG_P, 1, 1 }, { "C", M6502_DEBUG_REG_P, 0, 1 },
};

const RdpView m6502_debug_views[1] = {
    { "6502", RDP_ALWAYS, 0 },
};

const RdpPointer m6502_debug_pointers[2] = {
    { "PC", 0, RDP_NO_REGISTER, M6502_DEBUG_REG_PC, RDP_POINT_CODE, RDP_ALWAYS, 0 },
    { "S", 0, RDP_NO_REGISTER, M6502_DEBUG_REG_S, RDP_POINT_STACK, RDP_ALWAYS, STACK_PAGE },
};

/* Each 8-bit register's place in M6502Regs (PC is the 16-bit one). */
static const size_t BYTES[M6502_DEBUG_REG_PC] = {
    offsetof(M6502Regs, a), offsetof(M6502Regs, x), offsetof(M6502Regs, y),
    offsetof(M6502Regs, s), offsetof(M6502Regs, p),
};

/* ---- Registers -------------------------------------------------------------- */

void m6502_debug_read_registers(const M6502 *c, RdpValue *values)
{
    const uint8_t *regs = (const uint8_t *)&c->r;
    unsigned i;
    for (i = 0; i < M6502_DEBUG_REG_PC; i++) {
        values[i] = rdp_value_of(regs[BYTES[i]]);
    }
    values[M6502_DEBUG_REG_PC] = rdp_value_of(c->r.pc);
}

bool m6502_debug_write_register(M6502 *c, unsigned index, uint64_t value)
{
    uint8_t *regs = (uint8_t *)&c->r;
    if (index == M6502_DEBUG_REG_PC) {
        if (value > 0xFFFFu) {
            return false;
        }
        c->r.pc = (uint16_t)value;
        return true;
    }
    if (index >= M6502_DEBUG_REG_PC || value > 0xFFu ||
        (index == M6502_DEBUG_REG_P &&
         (value & (M6502_FLAG_U | M6502_FLAG_B)) != M6502_FLAG_U)) {
        return false;
    }
    regs[BYTES[index]] = (uint8_t)value;
    return true;
}

/* ---- Disassembly ---------------------------------------------------------------- */

/* The instruction at `address`, from the memory the CPU sees. */
static void decode_at(const M6502Debug *d, uint16_t address, M6502IsaInsn *insn)
{
    uint8_t code[M6502ISA_MAX_LENGTH];
    unsigned i;
    for (i = 0; i < M6502ISA_MAX_LENGTH; i++) {
        code[i] = cpu_debug_peek(&d->base, (uint16_t)(address + i));
    }
    m6502isa_decode(code, M6502ISA_MAX_LENGTH, address, insn);
}

/* An instruction's flow as the protocol's: JSR and BRK come back after them. */
static RdpFlow flow_of(const M6502IsaInsn *insn)
{
    switch (insn->flow) {
    case M6502ISA_FLOW_CALL:   return RDP_FLOW_CALL;
    case M6502ISA_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:                   return RDP_FLOW_NEXT;
    }
}

static void decode(void *user, uint32_t address, RdpInsn *out)
{
    M6502IsaInsn insn;
    decode_at((const M6502Debug *)user, (uint16_t)address, &insn);
    out->length = insn.length;
    out->flow = (uint8_t)flow_of(&insn);
    m6502isa_format(&insn, out->text, sizeof out->text);
}

/* ---- Goals (rdp_goals): the 6502's part ---------------------------------------- */

static uint64_t op_here(void *user)
{
    return ((M6502Debug *)user)->c->r.pc;
}

static void op_stack(void *user, RdpStackMark *out)
{
    out->segment = 0;
    out->pointer = STACK_PAGE | ((M6502Debug *)user)->c->r.s;
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    M6502Debug *d = (M6502Debug *)user;
    M6502IsaInsn insn;
    decode_at(d, d->c->r.pc, &insn);
    *length = insn.length;
    return flow_of(&insn);
}

static uint64_t op_after(void *user, unsigned length)
{
    return (uint16_t)(((M6502Debug *)user)->c->r.pc + length);
}

/* The 6502 has no wait for an interrupt (a jammed one waits for a reset). */
static bool op_halted(void *user, uint64_t *resume)
{
    CORE_UNUSED(user);
    *resume = 0;
    return false;
}

static uint64_t op_interrupts(void *user)
{
    return ((M6502Debug *)user)->c->interrupts;
}

static void op_skip_breakpoint(void *user)
{
    m6502_skip_mark(((M6502Debug *)user)->c);
}

static const RdpGoalOps GOAL_OPS = {
    op_here, cpu_debug_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    cpu_debug_set_breakpoints, cpu_debug_set_watches, op_skip_breakpoint, cpu_debug_execute
};

/* ---- Object ------------------------------------------------------------------- */

void m6502_debug_init(M6502Debug *d, M6502 *c, const CpuDebugOps *ops, void *machine)
{
    cpu_debug_init(&d->base, &GOAL_OPS, decode, M6502_VECTOR_COUNT, false, ops, machine);
    d->c = c;
}
