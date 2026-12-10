/*
 * emu/z80debug/z80_debug.c - A Z80 machine's debug target, the Z80's part
 * (see z80_debug.h).
 */
#include "emu/z80debug/z80_debug.h"

#include "emu/z80/z80_watch.h"
#include "z80isa/z80isa.h"

#include <stddef.h>
#include <string.h>

const RdpFlag z80_debug_flags[8] = {
    { "S", Z80_DEBUG_REG_AF, 7, 1 }, { "Z", Z80_DEBUG_REG_AF, 6, 1 },
    { "Y", Z80_DEBUG_REG_AF, 5, 1 }, { "H", Z80_DEBUG_REG_AF, 4, 1 },
    { "X", Z80_DEBUG_REG_AF, 3, 1 }, { "P/V", Z80_DEBUG_REG_AF, 2, 1 },
    { "N", Z80_DEBUG_REG_AF, 1, 1 }, { "C", Z80_DEBUG_REG_AF, 0, 1 },
};

const RdpView z80_debug_views[1] = {
    { "Z80", RDP_ALWAYS, 0 },
};

const RdpPointer z80_debug_pointers[6] = {
    { "PC", 0, RDP_NO_REGISTER, Z80_DEBUG_REG_PC, RDP_POINT_CODE, RDP_ALWAYS },
    { "SP", 0, RDP_NO_REGISTER, Z80_DEBUG_REG_SP, RDP_POINT_STACK, RDP_ALWAYS },
    { "HL", 0, RDP_NO_REGISTER, Z80_DEBUG_REG_HL, RDP_POINT_DATA, RDP_ALWAYS },
    { "DE", 0, RDP_NO_REGISTER, Z80_DEBUG_REG_DE, RDP_POINT_DATA, RDP_ALWAYS },
    { "IX", 0, RDP_NO_REGISTER, Z80_DEBUG_REG_IX, RDP_POINT_DATA, RDP_ALWAYS },
    { "IY", 0, RDP_NO_REGISTER, Z80_DEBUG_REG_IY, RDP_POINT_DATA, RDP_ALWAYS },
};

/* Each register's width and place in Z80Regs (the T-state is the CPU's
 * count, not a register). */
static const struct {
    uint8_t bits;
    size_t  place;
} REGS[Z80_DEBUG_REG_T] = {
    { 16, offsetof(Z80Regs, af) },  { 16, offsetof(Z80Regs, bc) },
    { 16, offsetof(Z80Regs, de) },  { 16, offsetof(Z80Regs, hl) },
    { 16, offsetof(Z80Regs, ix) },  { 16, offsetof(Z80Regs, iy) },
    { 16, offsetof(Z80Regs, sp) },  { 16, offsetof(Z80Regs, pc) },
    { 16, offsetof(Z80Regs, af2) }, { 16, offsetof(Z80Regs, bc2) },
    { 16, offsetof(Z80Regs, de2) }, { 16, offsetof(Z80Regs, hl2) },
    { 8, offsetof(Z80Regs, i) },    { 8, offsetof(Z80Regs, r) },
    { 8, offsetof(Z80Regs, im) },   { 1, offsetof(Z80Regs, iff1) },
    { 1, offsetof(Z80Regs, iff2) }, { 16, offsetof(Z80Regs, wz) },
};

/* ---- Registers -------------------------------------------------------------- */

void z80_debug_read_registers(const Z80 *z, RdpValue *values)
{
    const uint8_t *regs = (const uint8_t *)&z->r;
    unsigned i;
    for (i = 0; i < Z80_DEBUG_REG_T; i++) {
        uint16_t word;
        if (REGS[i].bits == 16) {
            memcpy(&word, regs + REGS[i].place, sizeof word);
        } else {
            word = regs[REGS[i].place];
        }
        values[i] = rdp_value_of(word);
    }
    values[Z80_DEBUG_REG_T] = rdp_value_of(z->t);
}

bool z80_debug_write_register(Z80 *z, unsigned index, uint64_t value)
{
    uint8_t *regs = (uint8_t *)&z->r;
    if (index >= Z80_DEBUG_REG_T || value >> REGS[index].bits != 0 ||
        (index == Z80_DEBUG_REG_IM && value > 2)) {
        return false;
    }
    if (REGS[index].bits == 16) {
        uint16_t word = (uint16_t)value;
        memcpy(regs + REGS[index].place, &word, sizeof word);
    } else {
        regs[REGS[index].place] = (uint8_t)value;
    }
    if (index == Z80_DEBUG_REG_PC) {
        z->r.halted = false;   /* it goes on from there */
    }
    return true;
}

/* ---- Disassembly ---------------------------------------------------------------- */

/* The instruction at `address`, from the memory the CPU sees. */
static void decode_at(const Z80Debug *d, uint16_t address, Z80IsaInsn *insn)
{
    uint8_t code[Z80ISA_MAX_LENGTH];
    unsigned i;
    for (i = 0; i < Z80ISA_MAX_LENGTH; i++) {
        code[i] = cpu_debug_peek(&d->base, (uint16_t)(address + i));
    }
    z80isa_decode(code, Z80ISA_MAX_LENGTH, address, insn);
}

/* An instruction's flow as the protocol's. */
static RdpFlow flow_of(const Z80IsaInsn *insn)
{
    switch (insn->flow) {
    case Z80ISA_FLOW_CALL:
    case Z80ISA_FLOW_REPEAT: return RDP_FLOW_CALL;
    case Z80ISA_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:                 return RDP_FLOW_NEXT;
    }
}

static void decode(void *user, uint16_t address, RdpInsn *out)
{
    Z80IsaInsn insn;
    decode_at((const Z80Debug *)user, address, &insn);
    out->length = insn.length;
    out->flow = (uint8_t)flow_of(&insn);
    z80isa_format(&insn, out->text, sizeof out->text);
}

/* ---- Goals (rdp_goals): the Z80's part ----------------------------------------- */

static uint64_t op_here(void *user)
{
    return ((Z80Debug *)user)->z->r.pc.w;
}

static void op_stack(void *user, RdpStackMark *out)
{
    out->segment = 0;
    out->pointer = ((Z80Debug *)user)->z->r.sp.w;
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    Z80Debug *d = (Z80Debug *)user;
    Z80IsaInsn insn;
    decode_at(d, d->z->r.pc.w, &insn);
    *length = insn.length;
    if (insn.op == Z80ISA_RST && insn.has_target && d->ops->restart != NULL) {
        return d->ops->restart(d->base.machine, (uint8_t)insn.target, length) ? RDP_FLOW_CALL
                                                                        : RDP_FLOW_NEXT;
    }
    return flow_of(&insn);
}

static uint64_t op_after(void *user, unsigned length)
{
    return (uint16_t)(((Z80Debug *)user)->z->r.pc.w + length);
}

/* PC stays on the HALT; the interrupt returns after it. */
static bool op_halted(void *user, uint64_t *resume)
{
    const Z80 *z = ((Z80Debug *)user)->z;
    *resume = (uint16_t)(z->r.pc.w + 1u);
    return z->r.halted;
}

static uint64_t op_interrupts(void *user)
{
    return ((Z80Debug *)user)->z->interrupts;
}

static void op_skip_breakpoint(void *user)
{
    z80_skip_mark(((Z80Debug *)user)->z);
}

static const RdpGoalOps GOAL_OPS = {
    op_here, cpu_debug_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    cpu_debug_set_breakpoints, cpu_debug_set_watches, op_skip_breakpoint, cpu_debug_execute
};

/* ---- Object ------------------------------------------------------------------- */

void z80_debug_init(Z80Debug *d, Z80 *z, const Z80DebugOps *ops, void *machine)
{
    cpu_debug_init(&d->base, &GOAL_OPS, decode, Z80_VECTOR_COUNT, true, &ops->machine,
                   machine);
    d->z = z;
    d->ops = ops;
}
