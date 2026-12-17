/*
 * emu/w65816debug/w65816_debug.c - A 65816 machine's debug target, the 65816's part (see
 * w65816_debug.h).
 */
#include "emu/w65816debug/w65816_debug.h"

#include "emu/w65816/w65816_watch.h"
#include "w65816isa/w65816isa.h"

#define ADDRESS_MASK 0xFFFFFFu

const RdpFlag w65816_debug_flags[9] = {
    { "N", W65816_DEBUG_REG_P, 7, 1 }, { "V", W65816_DEBUG_REG_P, 6, 1 },
    { "M", W65816_DEBUG_REG_P, 5, 1 }, { "X", W65816_DEBUG_REG_P, 4, 1 },
    { "D", W65816_DEBUG_REG_P, 3, 1 }, { "I", W65816_DEBUG_REG_P, 2, 1 },
    { "Z", W65816_DEBUG_REG_P, 1, 1 }, { "C", W65816_DEBUG_REG_P, 0, 1 },
    { "E", W65816_DEBUG_REG_E, 0, 1 },
};

const RdpView w65816_debug_views[1] = {
    { "65816", RDP_ALWAYS, 0 },
};

const RdpPointer w65816_debug_pointers[3] = {
    { "PC", 0, RDP_NO_REGISTER, W65816_DEBUG_REG_PC, RDP_POINT_CODE, RDP_ALWAYS, 0 },
    { "S", 0, RDP_NO_REGISTER, W65816_DEBUG_REG_S, RDP_POINT_STACK, RDP_ALWAYS, 0 },
    { "D", 0, RDP_NO_REGISTER, W65816_DEBUG_REG_D, RDP_POINT_DATA, RDP_ALWAYS, 0 },
};

/* ---- Registers -------------------------------------------------------------- */

void w65816_debug_read_registers(const W65816 *c, RdpValue *values)
{
    values[W65816_DEBUG_REG_A] = rdp_value_of(c->r.a);
    values[W65816_DEBUG_REG_X] = rdp_value_of(c->r.x);
    values[W65816_DEBUG_REG_Y] = rdp_value_of(c->r.y);
    values[W65816_DEBUG_REG_S] = rdp_value_of(c->r.s);
    values[W65816_DEBUG_REG_D] = rdp_value_of(c->r.d);
    values[W65816_DEBUG_REG_DB] = rdp_value_of(c->r.dbr);
    values[W65816_DEBUG_REG_P] = rdp_value_of(c->r.p);
    values[W65816_DEBUG_REG_E] = rdp_value_of(c->r.e);
    values[W65816_DEBUG_REG_PC] = rdp_value_of((uint32_t)c->r.pbr << 16 | c->r.pc);
}

/* Each register's widest value. */
static const uint32_t LIMITS[W65816_DEBUG_REG_COUNT] = {
    0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFFFu, 0xFFu, 0xFFu, 1u, ADDRESS_MASK
};

bool w65816_debug_write_register(W65816 *c, unsigned index, uint64_t value)
{
    bool narrow_index;
    if (index >= W65816_DEBUG_REG_COUNT || value > LIMITS[index]) {
        return false;
    }
    narrow_index = c->r.e || (c->r.p & W65816_FLAG_X);
    switch (index) {
    case W65816_DEBUG_REG_A:  c->r.a = (uint16_t)value; return true;
    case W65816_DEBUG_REG_X:
    case W65816_DEBUG_REG_Y:
        if (narrow_index && value > 0xFFu) {
            return false;
        }
        *(index == W65816_DEBUG_REG_X ? &c->r.x : &c->r.y) = (uint16_t)value;
        return true;
    case W65816_DEBUG_REG_S:
        if (c->r.e && (value >> 8) != 0x01u) {
            return false;
        }
        c->r.s = (uint16_t)value;
        return true;
    case W65816_DEBUG_REG_D:  c->r.d = (uint16_t)value; return true;
    case W65816_DEBUG_REG_DB: c->r.dbr = (uint8_t)value; return true;
    case W65816_DEBUG_REG_P:
        if (c->r.e && (value & (W65816_FLAG_M | W65816_FLAG_X)) !=
                          (W65816_FLAG_M | W65816_FLAG_X)) {
            return false;
        }
        c->r.p = (uint8_t)value;
        if (value & W65816_FLAG_X) {
            c->r.x &= 0xFFu;
            c->r.y &= 0xFFu;
        }
        return true;
    case W65816_DEBUG_REG_E:   /* as XCE: emulation mode sets M and X, S's page 1 */
        c->r.e = value != 0;
        if (c->r.e) {
            c->r.p |= W65816_FLAG_M | W65816_FLAG_X;
            c->r.x &= 0xFFu;
            c->r.y &= 0xFFu;
            c->r.s = (uint16_t)(0x0100u | (c->r.s & 0xFFu));
        }
        return true;
    default:
        c->r.pbr = (uint8_t)(value >> 16);
        c->r.pc = (uint16_t)value;
        return true;
    }
}

/* ---- Disassembly ---------------------------------------------------------------- */

static uint32_t here(const W65816 *c)
{
    return (uint32_t)c->r.pbr << 16 | c->r.pc;
}

/* The instruction at `address`, from the memory the CPU sees, with the immediates' widths as
 * P has them now. */
static void decode_at(const W65816Debug *d, uint32_t address, W65816IsaInsn *insn)
{
    uint8_t code[W65816ISA_MAX_LENGTH];
    unsigned i, widths = 0;
    for (i = 0; i < W65816ISA_MAX_LENGTH; i++) {
        code[i] = cpu_debug_peek(&d->base, (address + i) & ADDRESS_MASK);
    }
    if (d->c->r.e || (d->c->r.p & W65816_FLAG_M)) {
        widths |= W65816ISA_M8;
    }
    if (d->c->r.e || (d->c->r.p & W65816_FLAG_X)) {
        widths |= W65816ISA_X8;
    }
    w65816isa_decode(code, W65816ISA_MAX_LENGTH, address, widths, insn);
}

/* An instruction's flow as the protocol's: JSR, JSL, BRK and COP come back after them. */
static RdpFlow flow_of(const W65816IsaInsn *insn)
{
    switch (insn->flow) {
    case W65816ISA_FLOW_CALL:   return RDP_FLOW_CALL;
    case W65816ISA_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:                    return RDP_FLOW_NEXT;
    }
}

static void decode(void *user, uint32_t address, RdpInsn *out)
{
    W65816IsaInsn insn;
    decode_at((const W65816Debug *)user, address, &insn);
    out->length = insn.length;
    out->flow = (uint8_t)flow_of(&insn);
    w65816isa_format(&insn, out->text, sizeof out->text);
}

/* ---- Goals (rdp_goals): the 65816's part ---------------------------------------- */

static uint64_t op_here(void *user)
{
    return here(((W65816Debug *)user)->c);
}

static void op_stack(void *user, RdpStackMark *out)
{
    out->segment = 0;
    out->pointer = ((W65816Debug *)user)->c->r.s;
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    W65816Debug *d = (W65816Debug *)user;
    W65816IsaInsn insn;
    decode_at(d, here(d->c), &insn);
    *length = insn.length;
    return flow_of(&insn);
}

/* In the bank: PC wraps in it. */
static uint64_t op_after(void *user, unsigned length)
{
    const W65816 *c = ((W65816Debug *)user)->c;
    return (uint32_t)c->r.pbr << 16 | (uint16_t)(c->r.pc + length);
}

/* WAI: PC is past it already, where the interrupt returns. */
static bool op_halted(void *user, uint64_t *resume)
{
    const W65816 *c = ((W65816Debug *)user)->c;
    *resume = here(c);
    return c->waiting;
}

static uint64_t op_interrupts(void *user)
{
    return ((W65816Debug *)user)->c->interrupts;
}

static void op_skip_breakpoint(void *user)
{
    w65816_skip_mark(((W65816Debug *)user)->c);
}

static const RdpGoalOps GOAL_OPS = {
    op_here, cpu_debug_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    cpu_debug_set_breakpoints, cpu_debug_set_watches, op_skip_breakpoint, cpu_debug_execute
};

/* ---- Object ------------------------------------------------------------------- */

void w65816_debug_init(W65816Debug *d, W65816 *c, const CpuDebugOps *ops, void *machine)
{
    cpu_debug_init(&d->base, &GOAL_OPS, decode, W65816_VECTOR_COUNT, false, ops, machine);
    d->base.address_mask = ADDRESS_MASK;
    d->c = c;
}
