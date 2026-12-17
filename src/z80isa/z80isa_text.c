/*
 * z80isa/z80isa_text.c - Names and the text of an instruction (see z80isa.h).
 */
#include "z80isa/z80isa_internal.h"

#include <stdio.h>
#include <string.h>

static const char *const REG_NAMES[Z80ISA_REG_COUNT] = {
    "", "a", "b", "c", "d", "e", "h", "l", "ixh", "ixl", "iyh", "iyl", "i", "r", "f",
    "af", "af'", "bc", "de", "hl", "sp", "ix", "iy"
};

/* The index registers' halves' other names (SjASMPlus's, and other assemblers'). */
static const struct {
    const char *name;
    Z80IsaReg   reg;
} OTHER_NAMES[] = {
    { "xh", Z80ISA_REG_IXH }, { "xl", Z80ISA_REG_IXL }, { "yh", Z80ISA_REG_IYH },
    { "yl", Z80ISA_REG_IYL }, { "hx", Z80ISA_REG_IXH }, { "lx", Z80ISA_REG_IXL },
    { "hy", Z80ISA_REG_IYH }, { "ly", Z80ISA_REG_IYL }
};

static const char *const COND_NAMES[Z80ISA_COND_COUNT] = {
    "nz", "z", "nc", "c", "po", "pe", "p", "m"
};

const char *z80isa_op_name(Z80IsaOp op)
{
    return (unsigned)op < Z80ISA_OP_COUNT ? z80isa_ops[op].name : "";
}

const char *z80isa_reg_name(Z80IsaReg reg)
{
    return (unsigned)reg < Z80ISA_REG_COUNT ? REG_NAMES[reg] : "";
}

const char *z80isa_cond_name(Z80IsaCond cond)
{
    return (unsigned)cond < Z80ISA_COND_COUNT ? COND_NAMES[cond] : "";
}

/* Whether `name` (`length` bytes, any case) is `lower`. */
static bool same_name(const char *name, size_t length, const char *lower)
{
    size_t i;
    for (i = 0; i < length; i++) {
        char c = name[i];
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        if (c != lower[i]) {
            return false;
        }
    }
    return lower[length] == '\0';
}

int z80isa_op_by_name(const char *name, size_t length)
{
    int i;
    for (i = 0; i < Z80ISA_OP_COUNT; i++) {
        if (same_name(name, length, z80isa_ops[i].name)) {
            return i;
        }
    }
    return -1;
}

int z80isa_reg_by_name(const char *name, size_t length)
{
    int i;
    for (i = 1; i < Z80ISA_REG_COUNT; i++) {
        if (same_name(name, length, REG_NAMES[i])) {
            return i;
        }
    }
    for (i = 0; i < (int)(sizeof OTHER_NAMES / sizeof *OTHER_NAMES); i++) {
        if (same_name(name, length, OTHER_NAMES[i].name)) {
            return (int)OTHER_NAMES[i].reg;
        }
    }
    return -1;
}

int z80isa_cond_by_name(const char *name, size_t length)
{
    int i;
    for (i = 0; i < Z80ISA_COND_COUNT; i++) {
        if (same_name(name, length, COND_NAMES[i])) {
            return i;
        }
    }
    return -1;
}

/* ---- Text --------------------------------------------------------------------------- */

typedef struct Out {
    char  *p;
    size_t left;
} Out;

static void put(Out *o, const char *s)
{
    while (*s && o->left > 1) {
        *o->p++ = *s++;
        o->left--;
    }
    *o->p = '\0';
}

/* A number as "12h", "0FFh", "1234h", "0C000h". */
static void put_hex(Out *o, unsigned value, int digits)
{
    char text[12];
    snprintf(text, sizeof text, "%0*X", digits, value);
    if (text[0] >= 'A') {
        put(o, "0");
    }
    put(o, text);
    put(o, "h");
}

static void put_arg(Out *o, const Z80IsaArg *a)
{
    char text[8];
    switch (a->kind) {
    case Z80ISA_ARG_REG:
        put(o, REG_NAMES[a->reg]);
        break;
    case Z80ISA_ARG_IMM8:
    case Z80ISA_ARG_VECTOR:
        put_hex(o, (unsigned)a->value & 0xFFu, 2);
        break;
    case Z80ISA_ARG_IMM16:
    case Z80ISA_ARG_REL:
        put_hex(o, (unsigned)a->value & 0xFFFFu, 4);
        break;
    case Z80ISA_ARG_IND_REG:
        put(o, "(");
        put(o, REG_NAMES[a->reg]);
        put(o, ")");
        break;
    case Z80ISA_ARG_INDEX:
        put(o, "(");
        put(o, REG_NAMES[a->reg]);
        put(o, a->value < 0 ? "-" : "+");
        put_hex(o, (unsigned)(a->value < 0 ? -a->value : a->value), 2);
        put(o, ")");
        break;
    case Z80ISA_ARG_IND_IMM:
        put(o, "(");
        put_hex(o, (unsigned)a->value & 0xFFFFu, 4);
        put(o, ")");
        break;
    case Z80ISA_ARG_PORT_IMM:
        put(o, "(");
        put_hex(o, (unsigned)a->value & 0xFFu, 2);
        put(o, ")");
        break;
    case Z80ISA_ARG_PORT_C:
        put(o, "(c)");
        break;
    case Z80ISA_ARG_COND:
        put(o, COND_NAMES[a->value & 7]);
        break;
    case Z80ISA_ARG_NUMBER:
        snprintf(text, sizeof text, "%d", (int)a->value);
        put(o, text);
        break;
    default:
        break;
    }
}

void z80isa_format(const Z80IsaInsn *insn, char *out, size_t size)
{
    Out o;
    unsigned i;
    if (size == 0) {
        return;
    }
    o.p = out;
    o.left = size;
    *out = '\0';
    if (insn->length == 0) {
        put(&o, "??");
        return;
    }
    if (insn->copy_to) {
        put(&o, "ld ");
        put(&o, REG_NAMES[insn->copy_to]);
        put(&o, ",");
    }
    put(&o, z80isa_ops[insn->op].name);
    for (i = 0; i < 2 && insn->arg[i].kind != Z80ISA_ARG_NONE; i++) {
        put(&o, i ? "," : " ");
        put_arg(&o, &insn->arg[i]);
    }
}
