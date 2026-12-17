/*
 * emu/m68kdebug/m68k_debug.c - A 68000 machine's debug target, the 68000's part (see
 * m68k_debug.h).
 */
#include "emu/m68kdebug/m68k_debug.h"

#include "emu/m68k/m68k_watch.h"
#include "m68kisa/m68kisa.h"

const RdpView m68k_debug_view = { "68000", RDP_ALWAYS, 0, 0 };

/* Where the CPU goes on: past STOP while it waits (its PC at STOP's operand). */
static uint32_t here(const M68k *c)
{
    return (c->r.pc + (c->stopped ? 2u : 0u)) & M68K_ADDRESS_MASK;
}

/* ---- Registers -------------------------------------------------------------- */

void m68k_debug_read_registers(const M68k *c, RdpValue *values)
{
    unsigned i;
    for (i = 0; i < 8u; i++) {
        values[M68K_DEBUG_REG_D0 + i] = rdp_value_of(c->r.d[i]);
        values[M68K_DEBUG_REG_A0 + i] = rdp_value_of(c->r.a[i]);
    }
    values[M68K_DEBUG_REG_USP] = rdp_value_of(m68k_usp(c));
    values[M68K_DEBUG_REG_SSP] = rdp_value_of(m68k_ssp(c));
    values[M68K_DEBUG_REG_PC] = rdp_value_of(here(c));
    values[M68K_DEBUG_REG_SR] = rdp_value_of(c->r.sr);
}

bool m68k_debug_write_register(M68k *c, unsigned index, uint64_t value)
{
    if (index >= M68K_DEBUG_REG_COUNT || value > 0xFFFFFFFFu) {
        return false;
    }
    if (index < M68K_DEBUG_REG_A0) {
        c->r.d[index] = (uint32_t)value;
        return true;
    }
    if (index <= M68K_DEBUG_REG_A7) {
        c->r.a[index - M68K_DEBUG_REG_A0] = (uint32_t)value;
        return true;
    }
    switch (index) {
    case M68K_DEBUG_REG_USP: m68k_set_usp(c, (uint32_t)value); return true;
    case M68K_DEBUG_REG_SSP: m68k_set_ssp(c, (uint32_t)value); return true;
    case M68K_DEBUG_REG_PC:
        if (value > M68K_ADDRESS_MASK) {
            return false;
        }
        m68k_set_pc(c, (uint32_t)value);
        return true;
    default:
        if ((value & ~(uint64_t)M68K_SR_BITS) != 0) {
            return false;
        }
        m68k_set_sr(c, (unsigned)value);
        return true;
    }
}

/* ---- Disassembly ---------------------------------------------------------------- */

/* The instruction at `address`, from the memory the CPU sees. */
static void decode_at(const M68kDebug *d, uint32_t address, M68kIsaInsn *insn)
{
    uint8_t code[M68KISA_MAX_LENGTH];
    unsigned i;
    for (i = 0; i < M68KISA_MAX_LENGTH; i++) {
        code[i] = cpu_debug_peek(&d->base, (address + i) & M68K_ADDRESS_MASK);
    }
    m68kisa_decode(code, M68KISA_MAX_LENGTH, address, insn);
}

/* An instruction's flow as the protocol's: BSR, JSR and TRAP come back after them. */
static RdpFlow flow_of(const M68kIsaInsn *insn)
{
    switch (insn->flow) {
    case M68KISA_FLOW_CALL:   return RDP_FLOW_CALL;
    case M68KISA_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:                  return RDP_FLOW_NEXT;
    }
}

static void decode(void *user, uint32_t address, RdpInsn *out)
{
    M68kIsaInsn insn;
    decode_at((const M68kDebug *)user, address, &insn);
    out->length = insn.length;
    out->flow = (uint8_t)flow_of(&insn);
    m68kisa_format(&insn, out->text, sizeof out->text);
}

/* ---- Goals (rdp_goals): the 68000's part ---------------------------------------- */

static uint64_t op_here(void *user)
{
    return here(((M68kDebug *)user)->c);
}

/* The stack: the supervisor's or the user's, as the segment. */
static void op_stack(void *user, RdpStackMark *out)
{
    const M68k *c = ((M68kDebug *)user)->c;
    out->segment = (c->r.sr & M68K_FLAG_S) != 0;
    out->pointer = c->r.a[7];
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    M68kDebug *d = (M68kDebug *)user;
    M68kIsaInsn insn;
    decode_at(d, here(d->c), &insn);
    *length = insn.length;
    return flow_of(&insn);
}

static uint64_t op_after(void *user, unsigned length)
{
    return (here(((M68kDebug *)user)->c) + length) & M68K_ADDRESS_MASK;
}

static bool op_halted(void *user, uint64_t *resume)
{
    const M68k *c = ((M68kDebug *)user)->c;
    *resume = here(c);
    return c->stopped;
}

static uint64_t op_interrupts(void *user)
{
    return ((M68kDebug *)user)->c->interrupts;
}

static void op_skip_breakpoint(void *user)
{
    m68k_skip_mark(((M68kDebug *)user)->c);
}

static const RdpGoalOps GOAL_OPS = {
    op_here, cpu_debug_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    cpu_debug_set_breakpoints, cpu_debug_set_watches, op_skip_breakpoint, cpu_debug_execute
};

/* ---- Object ------------------------------------------------------------------- */

void m68k_debug_init(M68kDebug *d, M68k *c, const CpuDebugOps *ops, void *machine)
{
    cpu_debug_init(&d->base, &GOAL_OPS, decode, M68K_VECTOR_COUNT, false, ops, machine);
    d->base.address_mask = M68K_ADDRESS_MASK;
    d->c = c;
}
