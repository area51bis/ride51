/*
 * z51/z51_asm_insn.c - Instructions (see z51_asm_internal.h).
 *
 * The text is read into a Z80IsaInsn (operation, operands as kinds and
 * registers, values from expressions) and z80isa encodes it: no encoding is
 * written here. What is the assembler's own is the syntax: aliases (sli,
 * xh, hx...), the forms SjASMPlus also accepts (sub a,b; add b; jp hl;
 * ex hl,de; in (c); "rlc (ix+5),b" and "ld b,rlc (ix+5)"), conditions, and
 * which kind a bare value is (n, nn, a relative jump, a number in the
 * opcode, an rst vector): the first the operation has a form for.
 */
#include "z51/z51_asm_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define MAX_OPERANDS 4

/* An instruction being read. */
typedef struct Reading {
    Z80IsaInsn insn;
    int        count;           /* operands in insn.arg */
    int        immediate;       /* the operand that is a bare value, or -1 */
    bool       unknown;         /* a value used a symbol not known yet */
} Reading;

/* SjASMPlus's other names of the index registers' halves. */
static const struct {
    const char *name;
    Z80IsaReg   reg;
} HALF_ALIASES[] = {
    { "xh", Z80ISA_REG_IXH }, { "xl", Z80ISA_REG_IXL }, { "yh", Z80ISA_REG_IYH },
    { "yl", Z80ISA_REG_IYL }, { "hx", Z80ISA_REG_IXH }, { "lx", Z80ISA_REG_IXL },
    { "hy", Z80ISA_REG_IYH }, { "ly", Z80ISA_REG_IYL }
};

/* The kinds a bare value may be, tried in order. */
static const Z80IsaArgKind VALUE_KINDS[] = {
    Z80ISA_ARG_IMM8, Z80ISA_ARG_IMM16, Z80ISA_ARG_REL, Z80ISA_ARG_NUMBER, Z80ISA_ARG_VECTOR
};

static bool is_rotation_or_bits(int op)
{
    return op == Z80ISA_RLC || op == Z80ISA_RRC || op == Z80ISA_RL || op == Z80ISA_RR ||
           op == Z80ISA_SLA || op == Z80ISA_SRA || op == Z80ISA_SLL || op == Z80ISA_SRL ||
           op == Z80ISA_RES || op == Z80ISA_SET;
}

static int operation(const char *name, size_t n)
{
    int op = z80isa_op_by_name(name, n);
    if (z51_asm_same_word(name, n, "sli")) {
        return Z80ISA_SLL;
    }
    return op == Z80ISA_DB ? -1 : op;            /* db is a directive */
}

/* `s` without the blanks around it, into `out`. */
static size_t trimmed(const char *s, const char **out)
{
    size_t n;
    s = z51_asm_skip_space(s);
    n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) {
        n--;
    }
    *out = s;
    return n;
}

static int register_named(const char *s, size_t n)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(HALF_ALIASES); i++) {
        if (z51_asm_same_word(s, n, HALF_ALIASES[i].name)) {
            return HALF_ALIASES[i].reg;
        }
    }
    return z80isa_reg_by_name(s, n);
}

static void set_arg(Z80IsaArg *arg, Z80IsaArgKind kind, int reg, int32_t value)
{
    arg->kind = (uint8_t)kind;
    arg->reg = (uint8_t)reg;
    arg->value = value;
}

/* (...) or [...]: (hl) (bc) (de) (sp) (c) (ix+d) (iy+d) (ix) or (nn). */
static void read_memory(Z51Asm *a, const char *inside, size_t n, Z80IsaArg *arg, Reading *r)
{
    char text[Z51_ASM_OPERAND_MAX];
    const char *s;
    size_t m;
    bool unknown = false;
    int reg;
    snprintf(text, sizeof text, "%.*s", (int)n, inside);
    m = trimmed(text, &s);
    reg = z80isa_reg_by_name(s, m);
    if (reg == Z80ISA_REG_HL || reg == Z80ISA_REG_BC || reg == Z80ISA_REG_DE ||
        reg == Z80ISA_REG_SP) {
        set_arg(arg, Z80ISA_ARG_IND_REG, reg, 0);
        return;
    }
    if (reg == Z80ISA_REG_C) {
        set_arg(arg, Z80ISA_ARG_PORT_C, Z80ISA_REG_NONE, 0);
        return;
    }
    if (m >= 2 && tolower((unsigned char)s[0]) == 'i' &&
        (tolower((unsigned char)s[1]) == 'x' || tolower((unsigned char)s[1]) == 'y') &&
        !z51_asm_ident_char(s[2])) {
        int index = tolower((unsigned char)s[1]) == 'x' ? Z80ISA_REG_IX : Z80ISA_REG_IY;
        const char *rest = z51_asm_skip_space(s + 2);
        int32_t d = 0;
        if (*rest && *rest != '+' && *rest != '-') {
            Z51_ASM_ERROR(a, "bad index: (%.*s)", (int)m, s);
        } else if (*rest) {
            z51_asm_eval(a, rest, &d, &unknown);
        }
        set_arg(arg, Z80ISA_ARG_INDEX, index, d);
        r->unknown = r->unknown || unknown;
        return;
    }
    {
        int32_t v = 0;
        z51_asm_eval(a, text, &v, &unknown);
        set_arg(arg, Z80ISA_ARG_IND_IMM, Z80ISA_REG_NONE, v);
        r->unknown = r->unknown || unknown;
    }
}

/* One operand into arg[i]. */
static void read_operand(Z51Asm *a, const char *text, Reading *r, int i)
{
    Z80IsaArg *arg = &r->insn.arg[i];
    const char *s;
    size_t n = trimmed(text, &s);
    int reg = register_named(s, n);
    bool unknown = false;
    int32_t v = 0;
    if (reg > 0) {
        set_arg(arg, Z80ISA_ARG_REG, reg, 0);
        return;
    }
    if (n >= 2 && (s[0] == '(' || s[0] == '[') && z51_asm_match_close(s) == s + n - 1) {
        read_memory(a, s + 1, n - 2, arg, r);
        return;
    }
    z51_asm_eval(a, text, &v, &unknown);
    set_arg(arg, Z80ISA_ARG_IMM16, Z80ISA_REG_NONE, v);      /* its kind is chosen later */
    r->immediate = i;
    r->unknown = r->unknown || unknown;
}

static bool is_reg(const Z80IsaArg *arg, Z80IsaReg reg)
{
    return arg->kind == Z80ISA_ARG_REG && arg->reg == reg;
}

/* The forms SjASMPlus accepts besides the ones z80isa writes. */
static void normalize(Reading *r)
{
    Z80IsaInsn *in = &r->insn;
    Z80IsaArg *x = &in->arg[0], *y = &in->arg[1];
    switch (in->op) {
    case Z80ISA_IN:                                            /* in (c) */
        if (r->count == 1 && x->kind == Z80ISA_ARG_PORT_C) {
            *y = *x;
            set_arg(x, Z80ISA_ARG_REG, Z80ISA_REG_F, 0);
            r->count = 2;
        }
        break;
    case Z80ISA_ADD:
    case Z80ISA_ADC:
    case Z80ISA_SBC:                                           /* add b */
        if (r->count == 1) {
            *y = *x;
            set_arg(x, Z80ISA_ARG_REG, Z80ISA_REG_A, 0);
            r->count = 2;
            r->immediate = r->immediate == 0 ? 1 : r->immediate;
        }
        break;
    case Z80ISA_SUB:
    case Z80ISA_AND:
    case Z80ISA_XOR:
    case Z80ISA_OR:
    case Z80ISA_CP:                                            /* sub a,b */
        if (r->count == 2 && is_reg(x, Z80ISA_REG_A)) {
            *x = *y;
            memset(y, 0, sizeof *y);
            r->count = 1;
            r->immediate = r->immediate == 1 ? 0 : r->immediate;
        }
        break;
    case Z80ISA_EX:                                            /* ex hl,de */
        if (is_reg(x, Z80ISA_REG_HL) && is_reg(y, Z80ISA_REG_DE)) {
            Z80IsaArg t = *x;
            *x = *y;
            *y = t;
        }
        break;
    case Z80ISA_JP:                                            /* jp hl, jp (ix+0) */
        if (r->count == 1 && x->kind == Z80ISA_ARG_REG &&
            (x->reg == Z80ISA_REG_HL || x->reg == Z80ISA_REG_IX || x->reg == Z80ISA_REG_IY)) {
            x->kind = Z80ISA_ARG_IND_REG;
        } else if (r->count == 1 && x->kind == Z80ISA_ARG_INDEX && x->value == 0 && !r->unknown) {
            x->kind = Z80ISA_ARG_IND_REG;
        }
        break;
    default:
        break;
    }
    if (in->op == Z80ISA_IN || in->op == Z80ISA_OUT) {          /* (n) is a port */
        unsigned i;
        for (i = 0; i < 2; i++) {
            if (in->arg[i].kind == Z80ISA_ARG_IND_IMM) {
                in->arg[i].kind = Z80ISA_ARG_PORT_IMM;
            }
        }
    }
}

/* The text as written, for messages. */
static void written(const char *mnemonic, char ops[][Z51_ASM_OPERAND_MAX], int n, char *out,
                    size_t size)
{
    int i, k = snprintf(out, size, "%s", mnemonic);
    for (i = 0; i < n && k >= 0 && (size_t)k < size; i++) {
        k += snprintf(out + k, size - (size_t)k, "%s%s", i ? "," : " ",
                      z51_asm_skip_space(ops[i]));
    }
}

/* Reads the operands of `op`; false (with an error) when they cannot be. */
static bool read_instruction(Z51Asm *a, int op, char ops[][Z51_ASM_OPERAND_MAX], int n,
                             Reading *r)
{
    bool has_cond = op == Z80ISA_JP || op == Z80ISA_JR || op == Z80ISA_CALL || op == Z80ISA_RET;
    int first = 0, i;
    r->insn.op = (uint8_t)op;
    if (has_cond && n == (op == Z80ISA_RET ? 1 : 2)) {          /* "c" is a condition here */
        const char *s;
        size_t len = trimmed(ops[0], &s);
        int cond = z80isa_cond_by_name(s, len);
        if (cond < 0) {
            return false;
        }
        set_arg(&r->insn.arg[0], Z80ISA_ARG_COND, Z80ISA_REG_NONE, cond);
        first = 1;
    }
    if (is_rotation_or_bits(op) && n == (op == Z80ISA_RES || op == Z80ISA_SET ? 3 : 2)) {
        const char *s;                                          /* rlc (ix+5),b */
        size_t len = trimmed(ops[n - 1], &s);
        int reg = z80isa_reg_by_name(s, len);
        if (reg < Z80ISA_REG_A || reg > Z80ISA_REG_L) {
            return false;
        }
        r->insn.copy_to = (uint8_t)reg;
        n--;
    }
    if (n > 2) {
        return false;
    }
    for (i = first; i < n; i++) {
        read_operand(a, ops[i], r, i);
    }
    r->count = n;
    normalize(r);
    return true;
}

/* "ld b,rlc (ix+5)": the copy to a register written as a load. */
static bool read_copy_as_load(Z51Asm *a, char ops[][Z51_ASM_OPERAND_MAX], int n, Reading *r)
{
    const char *target, *inner;
    size_t target_len, word = 0;
    char inner_ops[MAX_OPERANDS][Z51_ASM_OPERAND_MAX];
    int op, reg, count;
    if (n < 2) {
        return false;
    }
    target_len = trimmed(ops[0], &target);
    inner = z51_asm_skip_space(ops[1]);
    while (isalpha((unsigned char)inner[word])) {
        word++;
    }
    op = operation(inner, word);
    reg = z80isa_reg_by_name(target, target_len);
    if (!is_rotation_or_bits(op) || !isspace((unsigned char)inner[word]) ||
        reg < Z80ISA_REG_A || reg > Z80ISA_REG_L) {
        return false;
    }
    /* the inner instruction's operands: the rest of ops[1] and the others */
    count = z51_asm_split(inner + word, inner_ops, MAX_OPERANDS);
    if (count + n - 2 > MAX_OPERANDS || count < 1) {
        return false;
    }
    memcpy(inner_ops[count], ops[2], (size_t)(n - 2) * Z51_ASM_OPERAND_MAX);
    count += n - 2;
    if (!read_instruction(a, op, inner_ops, count, r) || r->insn.copy_to) {
        return false;
    }
    r->insn.copy_to = (uint8_t)reg;
    return true;
}

/* A precise message for a value out of range, when it is known. */
static void range_error(Z51Asm *a, const Reading *r)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        const Z80IsaArg *arg = &r->insn.arg[i];
        int32_t v = arg->value;
        switch (arg->kind) {
        case Z80ISA_ARG_REL:
            v -= (int32_t)a->line_pc + 2;
            if (v < -128 || v > 127) {
                Z51_ASM_ERROR(a, "jump too far (%d bytes)", (int)v);
                return;
            }
            break;
        case Z80ISA_ARG_INDEX:
            if (v < -128 || v > 127) {
                Z51_ASM_ERROR(a, "displacement %d is out of range (-128..127)", (int)v);
                return;
            }
            break;
        case Z80ISA_ARG_IMM8:
        case Z80ISA_ARG_PORT_IMM:
            if (v < -128 || v > 255) {
                Z51_ASM_ERROR(a, "value %d does not fit in a byte", (int)v);
                return;
            }
            break;
        case Z80ISA_ARG_IMM16:
        case Z80ISA_ARG_IND_IMM:
            if (v < -32768 || v > 65535) {
                Z51_ASM_ERROR(a, "value %d does not fit in a word", (int)v);
                return;
            }
            break;
        default:
            break;
        }
    }
}

/* Encodes, choosing the bare value's kind. */
static Z80IsaEncodeResult encode(Z51Asm *a, Reading *r, uint8_t *bytes, size_t *length)
{
    Z80IsaEncodeResult result;
    size_t k;
    if (r->immediate < 0) {
        return z80isa_encode(a->encoder, &r->insn, (uint16_t)a->line_pc, bytes, length);
    }
    for (k = 0; k < CORE_ARRAY_COUNT(VALUE_KINDS); k++) {
        r->insn.arg[r->immediate].kind = (uint8_t)VALUE_KINDS[k];
        result = z80isa_encode(a->encoder, &r->insn, (uint16_t)a->line_pc, bytes, length);
        if (result != Z80ISA_ENCODE_NO_FORM) {
            return result;
        }
    }
    return Z80ISA_ENCODE_NO_FORM;
}

bool z51_asm_instruction(Z51Asm *a, const char *mnemonic, const char *rest)
{
    char ops[MAX_OPERANDS][Z51_ASM_OPERAND_MAX], text[400];
    uint8_t bytes[Z80ISA_MAX_LENGTH];
    size_t length = 0, i;
    Reading r;
    int n, op = operation(mnemonic, strlen(mnemonic));
    Z80IsaEncodeResult result = Z80ISA_ENCODE_NO_FORM;
    if (op < 0) {
        return false;
    }
    n = z51_asm_split(rest, ops, MAX_OPERANDS);
    memset(&r, 0, sizeof r);
    r.immediate = -1;
    if (n > MAX_OPERANDS) {
        Z51_ASM_ERROR(a, "too many operands");
        return true;
    }
    if ((op == Z80ISA_LD && read_copy_as_load(a, ops, n, &r)) ||
        (memset(&r, 0, sizeof r), r.immediate = -1, read_instruction(a, op, ops, n, &r))) {
        result = encode(a, &r, bytes, &length);
    }
    if (result == Z80ISA_ENCODE_NO_FORM) {
        written(mnemonic, ops, n, text, sizeof text);
        Z51_ASM_ERROR(a, "no such instruction: %s", text);
        return true;
    }
    if (result == Z80ISA_ENCODE_RANGE && a->final && !r.unknown) {
        range_error(a, &r);
    }
    for (i = 0; i < length; i++) {
        z51_asm_emit(a, bytes[i]);
    }
    return true;
}
