/*
 * sm83isa/sm83isa_text.c - Names and the text of an instruction in RGBDS's syntax (see
 * sm83isa.h).
 */
#include "sm83isa/sm83isa_internal.h"

#include "core/str.h"

#include <stdio.h>
#include <string.h>

static const char *const REG_NAMES[SM83ISA_REG_COUNT] = {
    "", "a", "b", "c", "d", "e", "h", "l", "af", "bc", "de", "hl", "sp", "hl+", "hl-"
};

static const char *const COND_NAMES[SM83ISA_COND_COUNT] = { "nz", "z", "nc", "c" };

const char *sm83isa_op_name(Sm83IsaOp op)
{
    return (unsigned)op < SM83ISA_OP_COUNT ? sm83isa_ops[op].name : "";
}

const char *sm83isa_reg_name(Sm83IsaReg reg)
{
    return (unsigned)reg < SM83ISA_REG_COUNT ? REG_NAMES[reg] : "";
}

const char *sm83isa_cond_name(Sm83IsaCond cond)
{
    return (unsigned)cond < SM83ISA_COND_COUNT ? COND_NAMES[cond] : "";
}

/* The index of `name` (`length` bytes, any case) among the names `name_at` gives from `first`
 * to `count`; -1. */
static int index_of(const char *(*name_at)(int i), int first, int count, const char *name,
                    size_t length)
{
    CoreStr wanted;
    int i;
    wanted.ptr = name;
    wanted.len = length;
    for (i = first; i < count; i++) {
        if (core_str_eq_nocase(wanted, core_str_from_cstr(name_at(i)))) {
            return i;
        }
    }
    return -1;
}

static const char *op_at(int i)
{
    return sm83isa_ops[i].name;
}

static const char *reg_at(int i)
{
    return REG_NAMES[i];
}

static const char *cond_at(int i)
{
    return COND_NAMES[i];
}

int sm83isa_op_by_name(const char *name, size_t length)
{
    return index_of(op_at, 0, SM83ISA_OP_COUNT, name, length);
}

int sm83isa_reg_by_name(const char *name, size_t length)
{
    return index_of(reg_at, 1, SM83ISA_REG_COUNT, name, length);
}

int sm83isa_cond_by_name(const char *name, size_t length)
{
    return index_of(cond_at, 0, SM83ISA_COND_COUNT, name, length);
}

/* ---- Text ------------------------------------------------------------------------- */

/* A signed offset after `base` ("sp+$05", "sp-$03"; without a base "$05", "-$03"). */
static int signed_text(char *out, size_t size, const char *base, int32_t value)
{
    const char *sign = value < 0 ? "-" : base[0] != '\0' ? "+" : "";
    return snprintf(out, size, "%s%s$%02X", base, sign, (unsigned)(value < 0 ? -value : value));
}

static int arg_text(const Sm83IsaArg *a, char *out, size_t size)
{
    switch (a->kind) {
    case SM83ISA_ARG_REG:       return snprintf(out, size, "%s", REG_NAMES[a->reg]);
    case SM83ISA_ARG_IMM8:
    case SM83ISA_ARG_VECTOR:
    case SM83ISA_ARG_BYTE:      return snprintf(out, size, "$%02X", (unsigned)a->value);
    case SM83ISA_ARG_NUMBER:    return snprintf(out, size, "%u", (unsigned)a->value);
    case SM83ISA_ARG_IMM16:
    case SM83ISA_ARG_REL:       return snprintf(out, size, "$%04X", (unsigned)a->value);
    case SM83ISA_ARG_IND_REG:   return snprintf(out, size, "[%s]", REG_NAMES[a->reg]);
    case SM83ISA_ARG_IND_IMM:
    case SM83ISA_ARG_HIGH_IMM:  return snprintf(out, size, "[$%04X]", (unsigned)a->value);
    case SM83ISA_ARG_HIGH_C:    return snprintf(out, size, "[c]");
    case SM83ISA_ARG_SP_OFFSET: return signed_text(out, size, "sp", a->value);
    case SM83ISA_ARG_OFFSET:    return signed_text(out, size, "", a->value);
    case SM83ISA_ARG_COND:      return snprintf(out, size, "%s", COND_NAMES[a->value]);
    default:                    return 0;
    }
}

void sm83isa_format(const Sm83IsaInsn *insn, char *out, size_t size)
{
    size_t used;
    unsigned i;
    if (insn->length == 0) {
        snprintf(out, size, "??");
        return;
    }
    used = (size_t)snprintf(out, size, "%s", sm83isa_ops[insn->op].name);
    for (i = 0; i < 2 && insn->arg[i].kind != SM83ISA_ARG_NONE && used < size; i++) {
        used += (size_t)snprintf(out + used, size - used, i == 0 ? " " : ", ");
        if (used < size) {
            used += (size_t)arg_text(&insn->arg[i], out + used, size - used);
        }
    }
}
