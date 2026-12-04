/*
 * emu/z80debug/z80_debug.c - A Z80 machine's debug target, the common part
 * (see z80_debug.h).
 */
#include "emu/z80debug/z80_debug.h"

#include "core/alloc.h"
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
        code[i] = d->ops->peek(d->machine, (uint16_t)(address + i));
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

static unsigned disassemble(void *user, const RdpAddress *at, RdpInsn *out, unsigned count)
{
    Z80Debug *d = (Z80Debug *)user;
    uint16_t address = (uint16_t)at->offset;
    unsigned n, i;
    if (at->space != 0) {
        return 0;
    }
    for (n = 0; n < count; n++) {
        Z80IsaInsn insn;
        decode_at(d, address, &insn);
        out[n].at.space = 0;
        out[n].at.segment = 0;
        out[n].at.offset = address;
        out[n].length = insn.length;
        out[n].flow = (uint8_t)flow_of(&insn);
        for (i = 0; i < insn.length; i++) {
            out[n].bytes[i] = d->ops->peek(d->machine, (uint16_t)(address + i));
        }
        z80isa_format(&insn, out[n].text, sizeof out[n].text);
        address = (uint16_t)(address + insn.length);
    }
    return n;
}

static void position(void *user, RdpAddress *out)
{
    out->space = 0;
    out->segment = 0;
    out->offset = ((Z80Debug *)user)->z->r.pc.w;
}

/* ---- Goals (rdp_goals): the Z80's part ----------------------------------------- */

static uint64_t op_here(void *user)
{
    return ((Z80Debug *)user)->z->r.pc.w;
}

static bool op_code_address(void *user, const RdpAddress *at, uint64_t *out)
{
    CORE_UNUSED(user);
    *out = at->offset & 0xFFFFu;
    return at->space == 0 && at->offset <= 0xFFFFu;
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
        return d->ops->restart(d->machine, (uint8_t)insn.target, length) ? RDP_FLOW_CALL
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

static void op_set_breakpoints(void *user, const uint64_t *at, unsigned count)
{
    Z80Debug *d = (Z80Debug *)user;
    unsigned i;
    for (i = 0; i < d->break_count; i++) {
        d->ops->set_breakpoint(d->machine, d->breaks[i], false);
    }
    core_free(d->breaks);
    d->breaks = (uint16_t *)core_alloc((count ? count : 1u) * sizeof(uint16_t));
    for (i = 0; i < count; i++) {
        d->breaks[i] = (uint16_t)at[i];
        d->ops->set_breakpoint(d->machine, d->breaks[i], true);
    }
    d->break_count = count;
}

static void op_skip_breakpoint(void *user)
{
    z80_skip_mark(((Z80Debug *)user)->z);
}

/* One breakpoint as a watch; false if it cannot be. */
static bool watch_of(const Z80Debug *d, const RdpBreak *b, Z80Watch *w)
{
    uint64_t length = b->length ? b->length : 1, first = b->at.offset, limit = 0x10000;
    bool ok = true;
    w->access = (uint8_t)((b->access & RDP_ACCESS_READ ? Z80_WATCH_READ : 0u) |
                          (b->access & RDP_ACCESS_WRITE ? Z80_WATCH_WRITE : 0u));
    switch (b->kind) {
    case RDP_BREAK_MEMORY:
        w->kind = Z80_WATCH_MEMORY;
        if (d->banks.space != 0 && b->at.space == d->banks.space) {
            w->kind = Z80_WATCH_BANK;
            ok = b->at.segment < d->banks.count && first < d->banks.size;
            first += b->at.segment * d->banks.size;
            limit = (uint64_t)d->banks.count * d->banks.size;
        } else {
            ok = b->at.space == 0;
        }
        break;
    case RDP_BREAK_IO:
        w->kind = Z80_WATCH_PORT;
        break;
    case RDP_BREAK_INTERRUPT:
        w->kind = Z80_WATCH_INTERRUPT;
        limit = Z80_VECTOR_IM2 + 0x100u;
        break;
    default:
        return false;
    }
    w->first = (uint32_t)first;
    w->last = (uint32_t)(first + length - 1u);
    return ok && first + length <= limit;
}

static bool op_set_watches(void *user, const RdpBreak *list, unsigned count)
{
    Z80Debug *d = (Z80Debug *)user;
    Z80Watch *watches = (Z80Watch *)core_alloc((count ? count : 1u) * sizeof(Z80Watch));
    unsigned i;
    bool ok = true;
    for (i = 0; i < count && ok; i++) {
        ok = watch_of(d, &list[i], &watches[i]);
    }
    if (ok) {
        d->ops->set_watches(d->machine, watches, count);
    }
    core_free(watches);
    return ok;
}

static RdpStop op_execute(void *user, bool one, RdpStopInfo *info)
{
    Z80Debug *d = (Z80Debug *)user;
    return d->ops->execute(d->machine, one, info);
}

static const RdpGoalOps GOAL_OPS = {
    op_here, op_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    op_set_breakpoints, op_set_watches, op_skip_breakpoint, op_execute
};

static bool set_breakpoints(void *user, const RdpBreak *list, unsigned count)
{
    return rdp_goals_set_breakpoints(&((Z80Debug *)user)->goals, list, count);
}

static void hits(void *user, uint32_t *out, unsigned count)
{
    rdp_goals_hits(&((Z80Debug *)user)->goals, out, count);
}

static void start(void *user, const RdpGoal *goal)
{
    rdp_goals_start(&((Z80Debug *)user)->goals, goal);
}

static RdpStop run(void *user, RdpStopInfo *info)
{
    return rdp_goals_run(&((Z80Debug *)user)->goals, info);
}

static void pause(void *user)
{
    rdp_goals_pause(&((Z80Debug *)user)->goals);
}

static const uint8_t *traces(void *user, size_t *size)
{
    return rdp_goals_traces(&((Z80Debug *)user)->goals, size);
}

/* ---- Object ------------------------------------------------------------------- */

void z80_debug_init(Z80Debug *d, Z80 *z, const Z80DebugOps *ops, void *machine)
{
    memset(d, 0, sizeof *d);
    d->z = z;
    d->ops = ops;
    d->machine = machine;
    d->target.user = d;
    d->target.disassemble = disassemble;
    d->target.position = position;
    d->target.set_breakpoints = set_breakpoints;
    d->target.hits = hits;
    d->target.start = start;
    d->target.run = run;
    d->target.pause = pause;
    d->target.traces = traces;
    rdp_goals_init(&d->goals, &GOAL_OPS, d, &d->target);
}

void z80_debug_fini(Z80Debug *d)
{
    rdp_goals_fini(&d->goals);   /* clears its breakpoints */
    d->ops->set_watches(d->machine, NULL, 0);
    core_free(d->breaks);
    d->breaks = NULL;
}
