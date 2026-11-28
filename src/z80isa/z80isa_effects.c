/*
 * z80isa/z80isa_effects.c - What an instruction reads and writes (see
 * z80isa.h): its operation's own effects (z80isa_ops.c) and its operands'.
 */
#include "z80isa/z80isa_internal.h"

#include <string.h>

#define FLAGS_ALL    0xFFu
#define FLAGS_NOT_C  0xFEu
#define FLAGS_ADD16  (Z80ISA_FLAG_Y | Z80ISA_FLAG_H | Z80ISA_FLAG_X | Z80ISA_FLAG_N | Z80ISA_FLAG_C)

static const uint32_t REG_UNITS[Z80ISA_REG_COUNT] = {
    [Z80ISA_REG_A] = Z80ISA_UNIT_A,      [Z80ISA_REG_B] = Z80ISA_UNIT_B,
    [Z80ISA_REG_C] = Z80ISA_UNIT_C,      [Z80ISA_REG_D] = Z80ISA_UNIT_D,
    [Z80ISA_REG_E] = Z80ISA_UNIT_E,      [Z80ISA_REG_H] = Z80ISA_UNIT_H,
    [Z80ISA_REG_L] = Z80ISA_UNIT_L,      [Z80ISA_REG_IXH] = Z80ISA_UNIT_IXH,
    [Z80ISA_REG_IXL] = Z80ISA_UNIT_IXL,  [Z80ISA_REG_IYH] = Z80ISA_UNIT_IYH,
    [Z80ISA_REG_IYL] = Z80ISA_UNIT_IYL,  [Z80ISA_REG_I] = Z80ISA_UNIT_I,
    [Z80ISA_REG_R] = Z80ISA_UNIT_R,      [Z80ISA_REG_AF] = Z80ISA_UNIT_A,
    [Z80ISA_REG_AF_ALT] = Z80ISA_UNIT_AF2,
    [Z80ISA_REG_BC] = Z80ISA_UNIT_B | Z80ISA_UNIT_C,
    [Z80ISA_REG_DE] = Z80ISA_UNIT_D | Z80ISA_UNIT_E,
    [Z80ISA_REG_HL] = Z80ISA_UNIT_H | Z80ISA_UNIT_L,
    [Z80ISA_REG_SP] = Z80ISA_UNIT_SP,
    [Z80ISA_REG_IX] = Z80ISA_UNIT_IXH | Z80ISA_UNIT_IXL,
    [Z80ISA_REG_IY] = Z80ISA_UNIT_IYH | Z80ISA_UNIT_IYL
};

/* The flag a condition tests: NZ/Z, NC/C, PO/PE, P/M. */
static const uint8_t COND_FLAGS[4] = { Z80ISA_FLAG_Z, Z80ISA_FLAG_C, Z80ISA_FLAG_P,
                                       Z80ISA_FLAG_S };

uint32_t z80isa_reg_units(Z80IsaReg reg)
{
    return (unsigned)reg < Z80ISA_REG_COUNT ? REG_UNITS[reg] : 0;
}

static bool is_pair(const Z80IsaArg *a)
{
    return a->kind == Z80ISA_ARG_REG &&
           (a->reg == Z80ISA_REG_BC || a->reg == Z80ISA_REG_DE || a->reg == Z80ISA_REG_HL ||
            a->reg == Z80ISA_REG_SP || a->reg == Z80ISA_REG_IX || a->reg == Z80ISA_REG_IY);
}

/* One operand in a slot whose role is `role`. */
static void add_arg(const Z80IsaInsn *insn, const Z80IsaArg *a, unsigned role, Z80IsaEffects *e)
{
    bool reads = (role & Z80ISA_ROLE_R) != 0, writes = (role & Z80ISA_ROLE_W) != 0;
    uint32_t units = z80isa_reg_units((Z80IsaReg)a->reg);
    switch (a->kind) {
    case Z80ISA_ARG_REG:
        if (a->reg == Z80ISA_REG_F) {                 /* in f,(c): the flags alone */
            break;
        }
        e->reads |= reads ? units : 0;
        e->writes |= writes ? units : 0;
        if (a->reg == Z80ISA_REG_AF) {                /* F with A; F' is in AF2 */
            e->flags_read |= reads ? FLAGS_ALL : 0;
            e->flags_written |= writes ? FLAGS_ALL : 0;
        }
        break;
    case Z80ISA_ARG_IND_REG:
    case Z80ISA_ARG_INDEX:
        e->reads |= units;                            /* the address */
        if (insn->op != Z80ISA_JP) {
            e->access |= (uint8_t)((reads ? Z80ISA_MEM_READ : 0) | (writes ? Z80ISA_MEM_WRITE : 0));
        }
        break;
    case Z80ISA_ARG_IND_IMM:
        e->access |= (uint8_t)((reads ? Z80ISA_MEM_READ : 0) | (writes ? Z80ISA_MEM_WRITE : 0));
        break;
    case Z80ISA_ARG_PORT_C:
        e->reads |= Z80ISA_UNIT_B | Z80ISA_UNIT_C;    /* the port is BC */
        e->access |= (uint8_t)((reads ? Z80ISA_IO_READ : 0) | (writes ? Z80ISA_IO_WRITE : 0));
        break;
    case Z80ISA_ARG_PORT_IMM:
        e->reads |= Z80ISA_UNIT_A;                    /* A is the port's high byte */
        e->access |= (uint8_t)((reads ? Z80ISA_IO_READ : 0) | (writes ? Z80ISA_IO_WRITE : 0));
        break;
    case Z80ISA_ARG_COND:
        e->flags_read |= COND_FLAGS[(a->value & 7) >> 1];
        break;
    default:
        break;
    }
}

void z80isa_effects(const Z80IsaInsn *insn, Z80IsaEffects *out)
{
    const Z80IsaOpInfo *info = &z80isa_ops[insn->op];
    unsigned i;
    memset(out, 0, sizeof *out);
    out->reads = info->reads;
    out->writes = info->writes;
    out->flags_read = info->flags_read;
    out->flags_written = info->flags_written;
    out->access = info->access;
    for (i = 0; i < 2; i++) {
        add_arg(insn, &insn->arg[i], (info->roles >> (2 * i)) & 3u, out);
    }
    if (insn->copy_to) {
        out->writes |= z80isa_reg_units((Z80IsaReg)insn->copy_to);
    }
    switch (insn->op) {
    case Z80ISA_INC:
    case Z80ISA_DEC:
        if (is_pair(&insn->arg[0])) {
            out->flags_written = 0;                   /* inc hl */
        }
        break;
    case Z80ISA_ADD:
        if (is_pair(&insn->arg[0])) {
            out->flags_written = FLAGS_ADD16;         /* add hl,rr */
        }
        break;
    case Z80ISA_LD:
        if (insn->arg[1].kind == Z80ISA_ARG_REG &&
            (insn->arg[1].reg == Z80ISA_REG_I || insn->arg[1].reg == Z80ISA_REG_R)) {
            out->reads |= Z80ISA_UNIT_IFF;            /* ld a,i: P/V is IFF2 */
            out->flags_written = FLAGS_NOT_C;
        }
        break;
    case Z80ISA_IN:
        if (insn->arg[1].kind == Z80ISA_ARG_PORT_C) {
            out->flags_written = FLAGS_NOT_C;         /* in r,(c) */
        }
        break;
    default:
        break;
    }
}
