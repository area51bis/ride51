/*
 * z51/z51_asm_sm83.c - The SM83's instructions (`CPU SM83`, D-154; see z51_asm_internal.h).
 *
 * The text is read into an Sm83IsaInsn and sm83isa encodes it: no encoding is written here.
 * Memory is in brackets as RGBDS and sm83isa write it ("ld a, [hl+]") or in the Z80's
 * parentheses ("ld a,(hl+)": the compiler's lines); [hli] and [hld] are [hl+] and [hl-],
 * LDI and LDD their loads. LDH takes its address whole (FF00h-FFFFh) or [c]; "ld hl,sp+e"
 * its signed offset. As the Z80's: "add b" is "add a,b", "sub a,b" is "sub b"; "jp (hl)" is
 * "jp hl"; a bare value is the first kind the operation has a form for (n8, n16, a relative
 * jump, SP's offset, a bit's number, an RST vector). STOP is written with the byte RGBDS
 * puts after it (10h 00h), which the CPU skips.
 */
#include "z51/z51_asm_internal.h"

#include <stdio.h>
#include <string.h>

#define MAX_OPERANDS 2

typedef struct Reading {
    Sm83IsaInsn insn;
    int         count;
    int         immediate;   /* the operand that is a bare value, or -1 */
    bool        unknown;
} Reading;

static const Sm83IsaArgKind VALUE_KINDS[] = {
    SM83ISA_ARG_IMM8, SM83ISA_ARG_IMM16, SM83ISA_ARG_REL, SM83ISA_ARG_OFFSET,
    SM83ISA_ARG_NUMBER, SM83ISA_ARG_VECTOR,
};

/* Other names of an operation: its own and the target it stands for. */
static const struct {
    const char *name;
    Sm83IsaOp   op;
    Sm83IsaReg  pointer;   /* LDI and LDD: the [hl+] or [hl-] of their load */
} ALIASES[] = {
    { "ldi", SM83ISA_LD, SM83ISA_REG_HLI },
    { "ldd", SM83ISA_LD, SM83ISA_REG_HLD },
};

static void set_arg(Sm83IsaArg *arg, Sm83IsaArgKind kind, int reg, int32_t value)
{
    arg->kind = (uint8_t)kind;
    arg->reg = (uint8_t)reg;
    arg->value = value;
}

/* A register inside brackets: hl+, hl-, and their other names hli, hld. */
static int pointer_reg(const char *s, size_t n)
{
    if (z51_asm_same_word(s, n, "hli")) {
        return SM83ISA_REG_HLI;
    }
    if (z51_asm_same_word(s, n, "hld")) {
        return SM83ISA_REG_HLD;
    }
    return sm83isa_reg_by_name(s, n);
}

/* [...] or (...): [bc] [de] [hl] [hl+] [hl-] [c] [$ff00+c] or [n16]. */
static void read_memory(Z51Asm *a, const char *inside, size_t n, Sm83IsaArg *arg, Reading *r)
{
    char        text[Z51_ASM_OPERAND_MAX];
    const char *s;
    size_t      m;
    int         reg;
    int32_t     v = 0;
    bool        unknown = false;
    snprintf(text, sizeof text, "%.*s", (int)n, inside);
    m = z51_asm_trim(text, strlen(text), &s);
    reg = pointer_reg(s, m);
    if (reg == SM83ISA_REG_BC || reg == SM83ISA_REG_DE || reg == SM83ISA_REG_HL ||
        reg == SM83ISA_REG_HLI || reg == SM83ISA_REG_HLD) {
        set_arg(arg, SM83ISA_ARG_IND_REG, reg, 0);
        return;
    }
    if (reg == SM83ISA_REG_C) {
        set_arg(arg, SM83ISA_ARG_HIGH_C, SM83ISA_REG_NONE, 0);
        return;
    }
    if (m > 2 && (s[m - 1] == 'c' || s[m - 1] == 'C') && s[m - 2] == '+') {
        char base[Z51_ASM_OPERAND_MAX];   /* $ff00+c */
        snprintf(base, sizeof base, "%.*s", (int)(m - 2), s);
        if (z51_asm_eval(a, base, &v, &unknown) && (v & 0xFFFF) == 0xFF00) {
            set_arg(arg, SM83ISA_ARG_HIGH_C, SM83ISA_REG_NONE, 0);
            return;
        }
    }
    z51_asm_eval(a, text, &v, &unknown);
    set_arg(arg, SM83ISA_ARG_IND_IMM, SM83ISA_REG_NONE, v);
    r->unknown = r->unknown || unknown;
}

/* sp+e, sp-e: LD HL's operand. */
static bool read_sp_offset(Z51Asm *a, const char *s, size_t n, Sm83IsaArg *arg, Reading *r)
{
    char    text[Z51_ASM_OPERAND_MAX];
    int32_t v = 0;
    bool    unknown = false;
    if (n < 3 || !z51_asm_same_word(s, 2, "sp") || (s[2] != '+' && s[2] != '-' &&
                                                     s[2] != ' ' && s[2] != '\t')) {
        return false;
    }
    snprintf(text, sizeof text, "0%.*s", (int)(n - 2), s + 2);   /* "0+5", "0-3" */
    z51_asm_eval(a, text, &v, &unknown);
    set_arg(arg, SM83ISA_ARG_SP_OFFSET, SM83ISA_REG_NONE, v);
    r->unknown = r->unknown || unknown;
    return true;
}

static void read_operand(Z51Asm *a, const char *text, Reading *r, int i)
{
    Sm83IsaArg *arg = &r->insn.arg[i];
    const char *s;
    size_t      n = z51_asm_trim(text, strlen(text), &s);
    int         reg = sm83isa_reg_by_name(s, n);
    int32_t     v = 0;
    bool        unknown = false;
    if (reg > 0 && reg != SM83ISA_REG_HLI && reg != SM83ISA_REG_HLD) {
        set_arg(arg, SM83ISA_ARG_REG, reg, 0);
        return;
    }
    if (n >= 2 && (s[0] == '(' || s[0] == '[') && z51_asm_match_close(s) == s + n - 1) {
        read_memory(a, s + 1, n - 2, arg, r);
        return;
    }
    if (read_sp_offset(a, s, n, arg, r)) {
        return;
    }
    z51_asm_eval(a, text, &v, &unknown);
    set_arg(arg, SM83ISA_ARG_IMM16, SM83ISA_REG_NONE, v);   /* its kind is chosen later */
    r->immediate = i;
    r->unknown = r->unknown || unknown;
}

static bool is_reg(const Sm83IsaArg *arg, Sm83IsaReg reg)
{
    return arg->kind == SM83ISA_ARG_REG && arg->reg == reg;
}

/* The forms written otherwise than sm83isa writes them. */
static void normalize(Reading *r)
{
    Sm83IsaInsn *in = &r->insn;
    Sm83IsaArg  *x = &in->arg[0], *y = &in->arg[1];
    switch (in->op) {
    case SM83ISA_ADD:
    case SM83ISA_ADC:
    case SM83ISA_SBC:                                          /* add b */
        if (r->count == 1) {
            *y = *x;
            set_arg(x, SM83ISA_ARG_REG, SM83ISA_REG_A, 0);
            r->count = 2;
            r->immediate = r->immediate == 0 ? 1 : r->immediate;
        }
        break;
    case SM83ISA_SUB:
    case SM83ISA_AND:
    case SM83ISA_XOR:
    case SM83ISA_OR:
    case SM83ISA_CP:                                           /* sub a,b */
        if (r->count == 2 && is_reg(x, SM83ISA_REG_A)) {
            *x = *y;
            memset(y, 0, sizeof *y);
            r->count = 1;
            r->immediate = r->immediate == 1 ? 0 : r->immediate;
        }
        break;
    case SM83ISA_JP:                                           /* jp (hl) */
        if (r->count == 1 && x->kind == SM83ISA_ARG_IND_REG && x->reg == SM83ISA_REG_HL) {
            x->kind = SM83ISA_ARG_REG;
        }
        break;
    case SM83ISA_LDH:                                          /* its address from FF00h */
        for (int i = 0; i < 2; i++) {
            if (in->arg[i].kind == SM83ISA_ARG_IND_IMM) {
                in->arg[i].kind = SM83ISA_ARG_HIGH_IMM;
            }
        }
        break;
    default:
        break;
    }
}

static bool read_instruction(Z51Asm *a, int op, char ops[][Z51_ASM_OPERAND_MAX], int n,
                             Reading *r)
{
    bool has_cond = op == SM83ISA_JP || op == SM83ISA_JR || op == SM83ISA_CALL ||
                    op == SM83ISA_RET;
    int  first = 0;
    r->insn.op = (uint8_t)op;
    if (n > MAX_OPERANDS) {
        return false;
    }
    if (has_cond && n == (op == SM83ISA_RET ? 1 : 2)) {        /* "c" is a condition here */
        const char *s;
        size_t      len = z51_asm_trim(ops[0], strlen(ops[0]), &s);
        int         cond = sm83isa_cond_by_name(s, len);
        if (cond < 0) {
            return false;
        }
        set_arg(&r->insn.arg[0], SM83ISA_ARG_COND, SM83ISA_REG_NONE, cond);
        first = 1;
    }
    for (int i = first; i < n; i++) {
        read_operand(a, ops[i], r, i);
    }
    r->count = n;
    normalize(r);
    return true;
}

/* LDI and LDD: "ldi a,[hl]" is "ld a,[hl+]". */
static bool alias_pointer(Reading *r, Sm83IsaReg pointer)
{
    for (int i = 0; i < r->count; i++) {
        Sm83IsaArg *arg = &r->insn.arg[i];
        if (arg->kind == SM83ISA_ARG_IND_REG &&
            (arg->reg == SM83ISA_REG_HL || arg->reg == pointer)) {
            arg->reg = (uint8_t)pointer;
            return true;
        }
    }
    return false;
}

static void range_error(Z51Asm *a, const Reading *r)
{
    for (int i = 0; i < 2; i++) {
        const Sm83IsaArg *arg = &r->insn.arg[i];
        int32_t           v = arg->value;
        switch (arg->kind) {
        case SM83ISA_ARG_REL:
            v -= (int32_t)a->line_pc + 2;
            if (v < -128 || v > 127) {
                Z51_ASM_ERROR(a, "jump too far (%d bytes)", (int)v);
                return;
            }
            break;
        case SM83ISA_ARG_OFFSET:
        case SM83ISA_ARG_SP_OFFSET:
            if (v < -128 || v > 127) {
                Z51_ASM_ERROR(a, "offset %d is out of range (-128..127)", (int)v);
                return;
            }
            break;
        case SM83ISA_ARG_HIGH_IMM:
            if ((v & 0xFFFF) < 0xFF00) {
                Z51_ASM_ERROR(a, "address %04Xh is not in FF00h-FFFFh", (unsigned)v & 0xFFFFu);
                return;
            }
            break;
        case SM83ISA_ARG_IMM8:
            if (v < -128 || v > 255) {
                Z51_ASM_ERROR(a, "value %d does not fit in a byte", (int)v);
                return;
            }
            break;
        case SM83ISA_ARG_IMM16:
        case SM83ISA_ARG_IND_IMM:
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
static Sm83IsaEncodeResult encode(Z51Asm *a, Reading *r, uint8_t *bytes, size_t *length)
{
    Sm83IsaEncodeResult result;
    if (r->immediate < 0) {
        return sm83isa_encode(a->encoder_sm83, &r->insn, (uint16_t)a->line_pc, bytes, length);
    }
    for (size_t k = 0; k < CORE_ARRAY_COUNT(VALUE_KINDS); k++) {
        r->insn.arg[r->immediate].kind = (uint8_t)VALUE_KINDS[k];
        result = sm83isa_encode(a->encoder_sm83, &r->insn, (uint16_t)a->line_pc, bytes,
                                length);
        if (result != SM83ISA_ENCODE_NO_FORM) {
            return result;
        }
    }
    return SM83ISA_ENCODE_NO_FORM;
}

bool z51_asm_instruction_sm83(Z51Asm *a, const char *mnemonic, const char *rest)
{
    char                ops[MAX_OPERANDS + 1][Z51_ASM_OPERAND_MAX];
    uint8_t             bytes[SM83ISA_MAX_LENGTH];
    size_t              length = 0, m = strlen(mnemonic);
    Reading             r;
    int                 n, op = sm83isa_op_by_name(mnemonic, m);
    Sm83IsaReg          pointer = SM83ISA_REG_NONE;
    Sm83IsaEncodeResult result = SM83ISA_ENCODE_NO_FORM;
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ALIASES) && op < 0; i++) {
        if (z51_asm_same_word(mnemonic, m, ALIASES[i].name)) {
            op = ALIASES[i].op;
            pointer = ALIASES[i].pointer;
        }
    }
    if (op < 0 || op == SM83ISA_DB) {                          /* db is a directive */
        return false;
    }
    n = z51_asm_split(rest, ops, MAX_OPERANDS + 1);
    memset(&r, 0, sizeof r);
    r.immediate = -1;
    if (read_instruction(a, op, ops, n, &r) &&
        (pointer == SM83ISA_REG_NONE || alias_pointer(&r, pointer))) {
        result = encode(a, &r, bytes, &length);
    }
    if (result == SM83ISA_ENCODE_NO_FORM) {
        Z51_ASM_ERROR(a, "no such instruction: %s %s", mnemonic, z51_asm_skip_space(rest));
        return true;
    }
    if (result == SM83ISA_ENCODE_RANGE && a->final && !r.unknown) {
        range_error(a, &r);
    }
    for (size_t i = 0; i < length; i++) {
        z51_asm_emit(a, bytes[i]);
    }
    if (op == SM83ISA_STOP) {
        z51_asm_emit(a, 0x00);
    }
    return true;
}
