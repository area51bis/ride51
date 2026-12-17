/*
 * sm83isa/sm83isa_effects.c - What an instruction reads and writes: its operation's units
 * and flags, its operands' by their roles, and the cases that depend on an operand.
 */
#include "sm83isa/sm83isa_internal.h"

#define U_HL (SM83ISA_UNIT_H | SM83ISA_UNIT_L)

uint16_t sm83isa_reg_units(Sm83IsaReg reg)
{
    static const uint16_t UNITS[SM83ISA_REG_COUNT] = {
        0, SM83ISA_UNIT_A, SM83ISA_UNIT_B, SM83ISA_UNIT_C, SM83ISA_UNIT_D, SM83ISA_UNIT_E,
        SM83ISA_UNIT_H, SM83ISA_UNIT_L,
        SM83ISA_UNIT_A, SM83ISA_UNIT_B | SM83ISA_UNIT_C, SM83ISA_UNIT_D | SM83ISA_UNIT_E, U_HL,
        SM83ISA_UNIT_SP, U_HL, U_HL
    };
    return (unsigned)reg < SM83ISA_REG_COUNT ? UNITS[reg] : 0u;
}

/* An operand's effects in its role (SM83ISA_ROLE_*). */
static void arg_effects(const Sm83IsaArg *a, unsigned role, Sm83IsaEffects *out)
{
    static const uint8_t COND_FLAG[SM83ISA_COND_COUNT] = {
        SM83ISA_FLAG_Z, SM83ISA_FLAG_Z, SM83ISA_FLAG_C, SM83ISA_FLAG_C
    };
    uint8_t memory = (uint8_t)(((role & SM83ISA_ROLE_R) ? SM83ISA_MEM_READ : 0u) |
                               ((role & SM83ISA_ROLE_W) ? SM83ISA_MEM_WRITE : 0u));
    switch (a->kind) {
    case SM83ISA_ARG_REG: {
        uint16_t units = sm83isa_reg_units((Sm83IsaReg)a->reg);
        uint8_t flags = a->reg == SM83ISA_REG_AF ? SM83ISA_FLAGS : 0u;
        if (role & SM83ISA_ROLE_R) {
            out->reads |= units;
            out->flags_read |= flags;
        }
        if (role & SM83ISA_ROLE_W) {
            out->writes |= units;
            out->flags_written |= flags;
        }
        break;
    }
    case SM83ISA_ARG_IND_REG:
        out->reads |= sm83isa_reg_units((Sm83IsaReg)a->reg);
        if (a->reg == SM83ISA_REG_HLI || a->reg == SM83ISA_REG_HLD) {
            out->writes |= U_HL;
        }
        out->access |= memory;
        break;
    case SM83ISA_ARG_HIGH_C:
        out->reads |= SM83ISA_UNIT_C;
        out->access |= memory;
        break;
    case SM83ISA_ARG_IND_IMM:
    case SM83ISA_ARG_HIGH_IMM:
        out->access |= memory;
        break;
    case SM83ISA_ARG_SP_OFFSET:
        out->reads |= SM83ISA_UNIT_SP;
        break;
    case SM83ISA_ARG_COND:
        out->flags_read |= COND_FLAG[a->value & 3];
        break;
    default:
        break;
    }
}

static bool is_pair(const Sm83IsaArg *a)
{
    return a->kind == SM83ISA_ARG_REG && a->reg >= SM83ISA_REG_AF;
}

void sm83isa_effects(const Sm83IsaInsn *insn, Sm83IsaEffects *out)
{
    const Sm83IsaOpInfo *o = &sm83isa_ops[insn->op];
    unsigned i;
    out->reads = o->reads;
    out->writes = o->writes;
    out->flags_read = o->flags_read;
    out->flags_written = o->flags_written;
    out->access = o->access;
    for (i = 0; i < 2; i++) {
        arg_effects(&insn->arg[i], (o->roles >> (2u * i)) & 3u, out);
    }
    if ((insn->op == SM83ISA_INC || insn->op == SM83ISA_DEC) && is_pair(&insn->arg[0])) {
        out->flags_written = 0;                          /* inc bc: no flags */
    } else if (insn->op == SM83ISA_ADD && insn->arg[0].reg == SM83ISA_REG_HL) {
        out->flags_written = SM83ISA_FLAG_N | SM83ISA_FLAG_H | SM83ISA_FLAG_C;   /* Z kept */
    } else if (insn->op == SM83ISA_LD && insn->arg[1].kind == SM83ISA_ARG_SP_OFFSET) {
        out->flags_written = SM83ISA_FLAGS;              /* ld hl, sp+e8: as add sp, e8 */
    }
}
