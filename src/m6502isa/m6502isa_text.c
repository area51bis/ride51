/*
 * m6502isa/m6502isa_text.c - Operations' names and an instruction's text, in
 * ca65's syntax.
 */
#include "m6502isa/m6502isa_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Each mode's operand around its number; in M6502IsaMode's order. */
static const struct {
    const char *before, *after;
} FORMS[M6502ISA_MODE_COUNT] = {
    { "", "" },        /* IMP */
    { "a", "" },       /* ACC */
    { "#$", "" },      /* IMM */
    { "$", "" },       /* ZP */
    { "$", ",x" },     /* ZPX */
    { "$", ",y" },     /* ZPY */
    { "$", "" },       /* ABS */
    { "$", ",x" },     /* ABX */
    { "$", ",y" },     /* ABY */
    { "($", ")" },     /* IND */
    { "($", ",x)" },   /* IZX */
    { "($", "),y" },   /* IZY */
    { "$", "" },       /* REL: the target */
};

const char *m6502isa_op_name(M6502IsaOp op)
{
    return m6502isa_ops[op].name;
}

int m6502isa_op_by_name(const char *name, size_t length)
{
    int lo = 0, hi = M6502ISA_OP_COUNT - 1;
    char lower[4];
    size_t i;
    if (length != 3) {
        return -1;
    }
    for (i = 0; i < 3; i++) {
        lower[i] = (char)tolower((unsigned char)name[i]);
    }
    lower[3] = '\0';
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int cmp = strcmp(lower, m6502isa_ops[mid].name);
        if (cmp == 0) {
            return mid;
        }
        if (cmp < 0) {
            hi = mid - 1;
        } else {
            lo = mid + 1;
        }
    }
    return -1;
}

void m6502isa_format(const M6502IsaInsn *insn, char *out, size_t size)
{
    const char *name = m6502isa_ops[insn->op].name;
    unsigned digits;
    if (insn->length == 0) {
        snprintf(out, size, "??");
        return;
    }
    if (insn->mode == M6502ISA_IMP) {
        snprintf(out, size, "%s", name);
        return;
    }
    if (insn->mode == M6502ISA_ACC) {
        snprintf(out, size, "%s a", name);
        return;
    }
    digits = (m6502isa_modes[insn->mode].operand_size == 2 || insn->mode == M6502ISA_REL) ? 4u
                                                                                          : 2u;
    snprintf(out, size, "%s %s%0*X%s", name, FORMS[insn->mode].before, (int)digits,
             (unsigned)insn->value, FORMS[insn->mode].after);
}
