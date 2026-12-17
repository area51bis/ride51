/*
 * z51/z51_asm_spc700.c - The SPC700's instructions (see z51_asm_internal.h, D-141).
 *
 * The text is read into a Spc700IsaInsn (operation, its operands' kinds, values and bits) and
 * spc700isa encodes it: no encoding is written here. The syntax is Sony's, as spc700isa writes
 * it: `a`, `x`, `y`, `ya`, `sp`, `psw`, `c`, `(x)`, `(x)+`, `(y)`, `#n` (`#<v`, `#>v` its low
 * and high bytes), `v`, `v+x`, `v+y`, `[v+x]`, `[v]+y`, `v.n` (a bit), `/v.n`; `!v` (`!v+x`,
 * `!v+y`, `[!v+x]`) asks for an absolute address, else an address known under 100h is the
 * direct page's where the operation has that form; a branch's `v` is its target, PCALL's its
 * low byte, TCALL's its number.
 */
#include "z51/z51_asm_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define MOST_KINDS 5

/* An operand read: the kinds it may be (in the order to try), its value and bit. */
typedef struct Operand {
    Spc700IsaArg kinds[MOST_KINDS];
    int          count;
    int32_t      value, bit;
    bool         unknown;   /* the value used a symbol not known yet */
} Operand;

/* The operands that are a word: the registers and the indirections through them. */
static const struct {
    const char  *text;
    Spc700IsaArg kind;
} WORDS[] = {
    { "a", SPC700ISA_A },     { "x", SPC700ISA_X },      { "y", SPC700ISA_Y },
    { "ya", SPC700ISA_YA },   { "sp", SPC700ISA_SP },    { "psw", SPC700ISA_PSW },
    { "c", SPC700ISA_C },     { "(x)", SPC700ISA_IX },   { "(x)+", SPC700ISA_IXP },
    { "(y)", SPC700ISA_IY },
};

/* An address's forms: as written after it (`+x`, `+y`, none), in brackets; the direct page's
 * and the absolute's (NONE: none). */
static const struct {
    const char  *open, *close;
    Spc700IsaArg direct, absolute;
} ADDRESSES[] = {
    { "[", "+x]", SPC700ISA_DPXI, SPC700ISA_ABSXI }, { "[", "]+y", SPC700ISA_DPIY, SPC700ISA_NONE },
    { "", "+x", SPC700ISA_DPX, SPC700ISA_ABSX },     { "", "+y", SPC700ISA_DPY, SPC700ISA_ABSY },
};

static void add_kind(Operand *o, Spc700IsaArg kind)
{
    for (int i = 0; i < o->count; i++) {
        if (o->kinds[i] == kind) {
            return;
        }
    }
    if (kind != SPC700ISA_NONE && o->count < MOST_KINDS) {
        o->kinds[o->count++] = kind;
    }
}

/* `s` (n bytes) without the blanks around it, into out. */
static size_t trimmed(const char *s, size_t n, char *out, size_t size)
{
    n = z51_asm_trim(s, n, &s);
    n = n < size - 1 ? n : size - 1;
    memcpy(out, s, n);
    out[n] = 0;
    return n;
}

static bool ends_with(const char *s, size_t n, const char *end)
{
    size_t k = strlen(end);
    if (n < k) {
        return false;
    }
    for (size_t i = 0; i < k; i++) {
        if (tolower((unsigned char)s[n - k + i]) != end[i]) {
            return false;
        }
    }
    return true;
}

static bool read_value(Z51Asm *a, const char *s, size_t n, Operand *o)
{
    char copy[Z51_ASM_OPERAND_MAX];
    trimmed(s, n, copy, sizeof copy);
    return z51_asm_eval(a, copy, &o->value, &o->unknown);
}

/* An address `v` (n bytes): with `!` absolute only, else the direct page first when it is
 * known to fit, then the absolute. */
static bool read_address(Z51Asm *a, const char *s, size_t n, Spc700IsaArg direct,
                         Spc700IsaArg absolute, Operand *o)
{
    char t[Z51_ASM_OPERAND_MAX];
    n = trimmed(s, n, t, sizeof t);
    if (t[0] == '!') {
        add_kind(o, absolute);
        return read_value(a, t + 1, n - 1, o);
    }
    if (!read_value(a, t, n, o)) {
        return false;
    }
    if (!o->unknown && o->value >= 0 && o->value <= 0xFF) {
        add_kind(o, direct);
    }
    add_kind(o, absolute);
    add_kind(o, direct);   /* (a value out of range: the direct page's message after) */
    return true;
}

/* `v.n` (`/v.n`): a bit of the direct page or of an absolute address; false when it is none
 * (the bit one digit after the last dot). */
static bool read_bit(Z51Asm *a, const char *s, size_t n, Operand *o)
{
    bool not = s[0] == '/';
    if (n < 3 || s[n - 2] != '.' || !isdigit((unsigned char)s[n - 1])) {
        return false;
    }
    o->bit = s[n - 1] - '0';
    if (!not && !read_address(a, s, n - 2, SPC700ISA_DPBIT, SPC700ISA_MBIT, o)) {
        return true;   /* (its error given) */
    }
    if (not) {
        add_kind(o, SPC700ISA_NMBIT);
        read_value(a, s + 1, n - 3, o);
    }
    return true;
}

/* One operand into `o`: false (with no error yet) when it is no SPC700 form. */
static bool read_operand(Z51Asm *a, const char *text, Operand *o)
{
    char s[Z51_ASM_OPERAND_MAX];
    size_t n = trimmed(text, strlen(text), s, sizeof s);
    memset(o, 0, sizeof *o);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(WORDS); i++) {
        if (z51_asm_same_word(s, n, WORDS[i].text)) {
            add_kind(o, WORDS[i].kind);
            return true;
        }
    }
    if (s[0] == '#') {   /* (#<v, #>v: its low and high bytes) */
        const char *v = z51_asm_skip_space(s + 1);
        int part = *v == '<' || *v == '>' ? *v++ : 0;
        add_kind(o, SPC700ISA_IMM);
        if (!read_value(a, v, strlen(v), o)) {
            return false;
        }
        if (part) {
            o->value = (o->value >> (part == '<' ? 0 : 8)) & 0xFF;
        } else if (o->value < 0 && o->value >= -128) {
            o->value &= 0xFF;   /* #-1: FFh */
        }
        return true;
    }
    if (read_bit(a, s, n, o)) {
        return o->count > 0;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ADDRESSES); i++) {
        size_t open = strlen(ADDRESSES[i].open), close = strlen(ADDRESSES[i].close);
        if (n > open + close && !strncmp(s, ADDRESSES[i].open, open) &&
            ends_with(s, n, ADDRESSES[i].close)) {
            return read_address(a, s + open, n - open - close, ADDRESSES[i].direct,
                                ADDRESSES[i].absolute, o) &&
                   o->count > 0;
        }
    }
    if (!read_address(a, s, n, SPC700ISA_DP, SPC700ISA_ABS, o)) {
        return false;
    }
    if (s[0] != '!') {   /* a branch's target, PCALL's page, TCALL's number */
        add_kind(o, SPC700ISA_REL);
        add_kind(o, SPC700ISA_UPAGE);
        add_kind(o, SPC700ISA_TN);
    }
    return true;
}

static Spc700IsaEncodeResult encode_as(Z51Asm *a, int op, const Operand *o, const int *kind,
                                       bool zero, uint8_t *bytes, size_t *length)
{
    Spc700IsaInsn insn;
    memset(&insn, 0, sizeof insn);
    insn.op = (uint8_t)op;
    for (int i = 0; i < 2; i++) {
        int32_t v = zero ? 0 : o[i].value;
        insn.arg[i] = (uint8_t)(o[i].count ? o[i].kinds[kind[i]] : SPC700ISA_NONE);
        insn.value[i] = (uint16_t)v;
        insn.bit[i] = (uint8_t)o[i].bit;
        if (v < 0 || v > 0xFFFF) {
            insn.value[i] = insn.arg[i] == SPC700ISA_REL ? (uint16_t)(a->line_pc + 0x100u)
                                                         : 0xFFFFu;   /* out of any range */
        }
    }
    return spc700isa_encode(&insn, (uint16_t)a->line_pc, bytes, length);
}

/* A precise message for an operand out of range. */
static void range_error(Z51Asm *a, const Operand *o, const int *kind)
{
    for (int i = 0; i < 2; i++) {
        Spc700IsaArg k = o[i].count ? o[i].kinds[kind[i]] : SPC700ISA_NONE;
        int32_t v = o[i].value;
        if (k == SPC700ISA_REL) {
            Z51_ASM_ERROR(a, "branch too far (%d bytes)", (int)(v - (int32_t)a->line_pc));
            return;
        }
        if ((k == SPC700ISA_DPBIT || k == SPC700ISA_MBIT || k == SPC700ISA_NMBIT) &&
            o[i].bit > 7) {
            Z51_ASM_ERROR(a, "bit %d: only 0 to 7", (int)o[i].bit);
            return;
        }
        if (k == SPC700ISA_TN && (v < 0 || v > 15)) {
            Z51_ASM_ERROR(a, "TCALL %d: only 0 to 15", (int)v);
            return;
        }
        if (k == SPC700ISA_IMM && (v < 0 || v > 0xFF)) {
            Z51_ASM_ERROR(a, "value %d does not fit in a byte", (int)v);
            return;
        }
        if ((k == SPC700ISA_MBIT || k == SPC700ISA_NMBIT) && (v < 0 || v > 0x1FFF)) {
            Z51_ASM_ERROR(a, "address %Xh: a bit's is under 2000h", (unsigned)v);
            return;
        }
        if (spc700isa_arg_bytes(k) == 1 && (v < 0 || v > 0xFF)) {
            Z51_ASM_ERROR(a, "address %Xh is not in the direct page", (unsigned)v);
            return;
        }
    }
    Z51_ASM_ERROR(a, "an operand does not fit the instruction");
}

bool z51_asm_instruction_spc700(Z51Asm *a, const char *mnemonic, const char *rest)
{
    char ops[3][Z51_ASM_OPERAND_MAX];
    uint8_t bytes[SPC700ISA_MAX_LENGTH];
    size_t length = 0;
    Operand o[2];
    int op = spc700isa_op_by_name(mnemonic, strlen(mnemonic)), n, kind[2], tried[2] = { -1, -1 };
    Spc700IsaEncodeResult result = SPC700ISA_ENCODE_NO_FORM;
    if (op < 0) {
        return false;
    }
    n = z51_asm_split(rest, ops, 3);
    memset(o, 0, sizeof o);
    if (n <= 2 && (n < 1 || read_operand(a, ops[0], &o[0])) &&
        (n < 2 || read_operand(a, ops[1], &o[1]))) {
        int c0 = o[0].count ? o[0].count : 1, c1 = o[1].count ? o[1].count : 1;
        for (kind[0] = 0; kind[0] < c0 && result != SPC700ISA_ENCODE_OK; kind[0]++) {
            for (kind[1] = 0; kind[1] < c1 && result != SPC700ISA_ENCODE_OK; kind[1]++) {
                Spc700IsaEncodeResult r = encode_as(a, op, o, kind, false, bytes, &length);
                if (r == SPC700ISA_ENCODE_NO_FORM) {
                    continue;
                }
                if (tried[0] < 0) {   /* the first form it has: its range's message */
                    tried[0] = kind[0], tried[1] = kind[1];
                }
                result = r;
                if (r == SPC700ISA_ENCODE_RANGE && (o[0].unknown || o[1].unknown)) {
                    result = SPC700ISA_ENCODE_OK;   /* not known yet: its size, any bytes */
                    encode_as(a, op, o, kind, true, bytes, &length);
                }
            }
        }
    }
    if (result == SPC700ISA_ENCODE_NO_FORM) {
        char s[Z51_ASM_OPERAND_MAX];
        size_t k = trimmed(rest, strlen(rest), s, sizeof s);
        Z51_ASM_ERROR(a, "no such instruction: %s%s%s", mnemonic, k ? " " : "", s);
        return true;
    }
    if (result == SPC700ISA_ENCODE_RANGE) {
        if (a->final) {
            range_error(a, o, tried);
        }
        encode_as(a, op, o, tried, true, bytes, &length);
    }
    for (size_t i = 0; i < length; i++) {
        z51_asm_emit(a, bytes[i]);
    }
    return true;
}
