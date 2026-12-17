/*
 * emu/sm83debug/sm83_debug.c - An SM83 machine's debug target, the SM83's part (see
 * sm83_debug.h).
 */
#include "emu/sm83debug/sm83_debug.h"

#include "emu/sm83/sm83_watch.h"
#include "sm83isa/sm83isa.h"

#include <stddef.h>
#include <string.h>

#define F_LOW 0x0Fu   /* F's bits that are always 0 */

const RdpFlag sm83_debug_flags[4] = {
    { "Z", SM83_DEBUG_REG_AF, 7, 1 }, { "N", SM83_DEBUG_REG_AF, 6, 1 },
    { "H", SM83_DEBUG_REG_AF, 5, 1 }, { "C", SM83_DEBUG_REG_AF, 4, 1 },
};

const RdpView sm83_debug_views[1] = {
    { "SM83", RDP_ALWAYS, 0 },
};

#define POINTER(name, reg, kind) { name, 0, RDP_NO_REGISTER, reg, kind, RDP_ALWAYS, 0 }

const RdpPointer sm83_debug_pointers[5] = {
    POINTER("PC", SM83_DEBUG_REG_PC, RDP_POINT_CODE),
    POINTER("SP", SM83_DEBUG_REG_SP, RDP_POINT_STACK),
    POINTER("HL", SM83_DEBUG_REG_HL, RDP_POINT_DATA),
    POINTER("DE", SM83_DEBUG_REG_DE, RDP_POINT_DATA),
    POINTER("BC", SM83_DEBUG_REG_BC, RDP_POINT_DATA),
};

/* Each 16-bit register's place in Sm83Regs. */
static const size_t WORDS[SM83_DEBUG_REG_IME] = {
    offsetof(Sm83Regs, af), offsetof(Sm83Regs, bc), offsetof(Sm83Regs, de),
    offsetof(Sm83Regs, hl), offsetof(Sm83Regs, sp), offsetof(Sm83Regs, pc),
};

/* ---- Registers -------------------------------------------------------------- */

void sm83_debug_read_registers(const Sm83 *c, RdpValue *values)
{
    unsigned i;
    for (i = 0; i < SM83_DEBUG_REG_IME; i++) {
        uint16_t word;
        memcpy(&word, (const uint8_t *)&c->r + WORDS[i], sizeof word);
        values[i] = rdp_value_of(word);
    }
    values[SM83_DEBUG_REG_IME] = rdp_value_of(c->ime);
}

bool sm83_debug_write_register(Sm83 *c, unsigned index, uint64_t value)
{
    if (index == SM83_DEBUG_REG_IME) {
        if (value > 1u) {
            return false;
        }
        sm83_set_ime(c, value != 0);
        return true;
    }
    if (index >= SM83_DEBUG_REG_IME || value > 0xFFFFu ||
        (index == SM83_DEBUG_REG_AF && (value & F_LOW) != 0)) {
        return false;
    }
    {
        uint16_t word = (uint16_t)value;
        memcpy((uint8_t *)&c->r + WORDS[index], &word, sizeof word);
    }
    if (index == SM83_DEBUG_REG_PC) {
        c->halted = false;      /* it goes on from there */
    }
    return true;
}

/* ---- Disassembly ---------------------------------------------------------------- */

/* The instruction at `address`, from the memory the CPU sees. */
static void decode_at(const Sm83Debug *d, uint16_t address, Sm83IsaInsn *insn)
{
    uint8_t code[SM83ISA_MAX_LENGTH];
    unsigned i;
    for (i = 0; i < SM83ISA_MAX_LENGTH; i++) {
        code[i] = cpu_debug_peek(&d->base, (uint16_t)(address + i));
    }
    sm83isa_decode(code, SM83ISA_MAX_LENGTH, address, insn);
}

/* An instruction's flow as the protocol's: CALL and RST come back after them. */
static RdpFlow flow_of(const Sm83IsaInsn *insn)
{
    switch (insn->flow) {
    case SM83ISA_FLOW_CALL:   return RDP_FLOW_CALL;
    case SM83ISA_FLOW_RETURN: return RDP_FLOW_RETURN;
    default:                  return RDP_FLOW_NEXT;
    }
}

static void decode(void *user, uint32_t address, RdpInsn *out)
{
    Sm83IsaInsn insn;
    decode_at((const Sm83Debug *)user, (uint16_t)address, &insn);
    out->length = insn.length;
    out->flow = (uint8_t)flow_of(&insn);
    sm83isa_format(&insn, out->text, sizeof out->text);
}

/* ---- Goals (rdp_goals): the SM83's part ---------------------------------------- */

static uint64_t op_here(void *user)
{
    return ((Sm83Debug *)user)->c->r.pc;
}

static void op_stack(void *user, RdpStackMark *out)
{
    out->segment = 0;
    out->pointer = ((Sm83Debug *)user)->c->r.sp;
}

static RdpFlow op_flow(void *user, unsigned *length)
{
    Sm83Debug *d = (Sm83Debug *)user;
    Sm83IsaInsn insn;
    decode_at(d, d->c->r.pc, &insn);
    *length = insn.length;
    return flow_of(&insn);
}

static uint64_t op_after(void *user, unsigned length)
{
    return (uint16_t)(((Sm83Debug *)user)->c->r.pc + length);
}

/* HALT leaves PC after it, where the interrupt returns; STOP's low-power mode and a CPU the
 * machine holds go on there too. */
static bool op_halted(void *user, uint64_t *resume)
{
    const Sm83 *c = ((const Sm83Debug *)user)->c;
    *resume = c->r.pc;
    return c->halted || c->stopped;
}

static uint64_t op_interrupts(void *user)
{
    return ((Sm83Debug *)user)->c->interrupts;
}

static void op_skip_breakpoint(void *user)
{
    sm83_skip_mark(((Sm83Debug *)user)->c);
}

static const RdpGoalOps GOAL_OPS = {
    op_here, cpu_debug_code_address, op_stack, op_flow, op_after, op_halted, op_interrupts,
    cpu_debug_set_breakpoints, cpu_debug_set_watches, op_skip_breakpoint, cpu_debug_execute
};

/* ---- Object ------------------------------------------------------------------- */

void sm83_debug_init(Sm83Debug *d, Sm83 *c, const CpuDebugOps *ops, void *machine)
{
    cpu_debug_init(&d->base, &GOAL_OPS, decode, SM83_VECTOR_COUNT, false, ops, machine);
    d->c = c;
}
