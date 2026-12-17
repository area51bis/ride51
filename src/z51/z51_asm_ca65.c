/*
 * z51/z51_asm_ca65.c - The operands of ca65's syntax, the 6502's and the 65816's (see
 * z51_asm_internal.h, D-129, D-141): read once into the modes a CPU's tables give them,
 * encoded by the CPU's isa in the order their sizes ask.
 *
 * Forms: none, `a` (the accumulator), `#v` (`#<v`, `#>v`, `#^v` its low, high and bank
 * bytes), `v`, `v,x`, `v,y`, `v,s`, `(v)`, `(v,x)`, `(v),y`, `(v,s),y`, `[v]`, `[v],y`; a
 * branch's `v` is its target. `z:v`, `a:v` and `f:v` ask for the direct (zero) page, the
 * absolute or the long address; else a value known under 100h is the direct page's, under
 * 10000h absolute, else long, and a size the operation has not is tried after: the larger
 * first, then the smaller (the 6502's stx v,y has only the zero page's).
 */
#include "z51/z51_asm_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* The register a word names: 'a', 'x', 'y', 's', or 0. */
static char register_named(const char *text)
{
    const char *s;
    size_t n = z51_asm_trim(text, strlen(text), &s);
    return n == 1 && strchr("axysAXYS", s[0]) ? (char)tolower((unsigned char)s[0]) : 0;
}

bool z51_ca65_value(Z51Asm *a, const char *text, Z51Ca65Operand *o)
{
    static const char PREFIXES[] = "zaf";   /* Z51Ca65Size's order, after ANY */
    const char *s;
    size_t n = z51_asm_trim(text, strlen(text), &s);
    char copy[Z51_ASM_OPERAND_MAX];
    const char *prefix = n > 2 && s[1] == ':' && s[2] != ':'
                             ? strchr(PREFIXES, tolower((unsigned char)s[0]))
                             : NULL;
    if (prefix != NULL && *prefix) {
        o->size = (Z51Ca65Size)(Z51_CA65_DIRECT + (prefix - PREFIXES));
        s += 2;
        n -= 2;
    }
    snprintf(copy, sizeof copy, "%.*s", (int)n, s);
    return z51_asm_eval(a, copy, &o->value, &o->unknown);
}

bool z51_ca65_immediate(Z51Asm *a, const char *s, Z51Ca65Operand *o)
{
    static const char PARTS[] = "<>^";   /* the low, high and bank bytes */
    const char *part;
    s = z51_asm_skip_space(s + 1);
    part = *s ? strchr(PARTS, *s) : NULL;
    if (part != NULL) {
        s++;
    }
    if (!z51_ca65_value(a, s, o)) {
        return false;
    }
    if (part != NULL) {
        o->value = (o->value >> (8 * (part - PARTS))) & 0xFF;
    }
    return true;
}

static void add_mode(Z51Ca65Operand *o, int mode)
{
    if (mode >= 0 && o->count < Z51_CA65_MODES) {
        o->modes[o->count++] = mode;
    }
}

/* An address's modes by its sizes (the direct page's, the absolute, the long: -1 those it has
 * not): the one its prefix asks alone; else the one its value asks, the larger ones, then the
 * smaller. */
static void by_size(Z51Ca65Operand *o, const int *sizes)
{
    int first = o->size != Z51_CA65_ANY                ? (int)o->size - Z51_CA65_DIRECT
              : o->unknown                             ? 1
              : o->value >= 0 && o->value <= 0xFF      ? 0
              : o->value >= 0 && o->value <= 0xFFFF    ? 1
                                                       : 2;
    add_mode(o, sizes[first]);
    if (o->size != Z51_CA65_ANY) {
        return;
    }
    for (int i = first + 1; i < 3; i++) {
        add_mode(o, sizes[i]);
    }
    for (int i = first - 1; i >= 0; i--) {
        add_mode(o, sizes[i]);
    }
}

static bool read_address(const Z51Ca65Cpu *cpu, char index, Z51Ca65Operand *o);

/* `(...)` or `[...]` with `outer` after it: false when the CPU has no such form. `(v)` alone
 * may be a value in brackets (lda (2+3)): the address's modes after. */
static bool read_bracketed(Z51Asm *a, const Z51Ca65Cpu *cpu, const char *s, size_t len,
                           char outer, Z51Ca65Operand *o)
{
    char inside[Z51_ASM_OPERAND_MAX], parts[3][Z51_ASM_OPERAND_MAX];
    char inner = 0;
    int count;
    if (z51_asm_match_close(s) != s + len - 1) {
        return false;
    }
    snprintf(inside, sizeof inside, "%.*s", (int)(len - 2), s + 1);
    count = z51_asm_split(inside, parts, 3);
    if (count == 2) {
        inner = register_named(parts[1]);
    } else if (count != 1) {
        return false;
    }
    for (size_t i = 0; i < cpu->nbracketed; i++) {
        const Z51Ca65Bracketed *b = &cpu->bracketed[i];
        if (b->open == s[0] && b->inner == inner && b->outer == outer) {
            int sizes[3] = { b->direct, b->absolute, -1 };
            if (!z51_ca65_value(a, parts[0], o)) {
                return false;
            }
            by_size(o, sizes);
            if (count == 1 && s[0] == '(' && outer == 0) {
                read_address(cpu, 0, o);
            }
            return o->count > 0;
        }
    }
    return false;
}

/* The address's modes, `index` its register after it (0 none). */
static bool read_address(const Z51Ca65Cpu *cpu, char index, Z51Ca65Operand *o)
{
    for (size_t i = 0; i < cpu->nindexed; i++) {
        if (cpu->indexed[i].index == index) {
            by_size(o, cpu->indexed[i].sizes);
        }
    }
    return o->count > 0;
}

bool z51_ca65_operands(Z51Asm *a, const Z51Ca65Cpu *cpu, int branch, const char *rest,
                       Z51Ca65Operand *o)
{
    char ops[3][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, 3);
    const char *s;
    size_t len;
    char index = 0;
    if (n == 0) {
        add_mode(o, cpu->implied);
        add_mode(o, cpu->accumulator);   /* asl: asl a */
        return true;
    }
    if (n == 1 && register_named(ops[0]) == 'a') {
        add_mode(o, cpu->accumulator);
        return true;
    }
    if (n > 2) {
        return false;
    }
    if (n == 2) {
        index = register_named(ops[1]);
        if (index == 0 || index == 'a') {
            return false;
        }
    }
    len = z51_asm_trim(ops[0], strlen(ops[0]), &s);
    if (n == 1 && s[0] == '#') {
        for (const int *m = cpu->immediate; *m >= 0; m++) {
            add_mode(o, *m);
        }
        return z51_ca65_immediate(a, s, o);
    }
    if (branch >= 0) {
        add_mode(o, branch);
        return n == 1 && z51_ca65_value(a, ops[0], o);
    }
    if (len >= 2 && (s[0] == '(' || s[0] == '[') &&
        read_bracketed(a, cpu, s, len, index == 'y' ? 'y' : 0, o)) {
        return index == 0 || index == 'y';
    }
    return z51_ca65_value(a, ops[0], o) && read_address(cpu, index, o);
}

bool z51_ca65_instruction(Z51Asm *a, const Z51Ca65Cpu *cpu, int op, const char *mnemonic,
                          const char *rest)
{
    uint8_t bytes[Z51_CA65_MAX_LENGTH];
    size_t length = 0;
    Z51Ca65Operand o;
    Z51Ca65Encoded result = Z51_CA65_NO_FORM;
    int tried = -1;
    memset(&o, 0, sizeof o);
    if (cpu->operands(a, op, rest, &o)) {
        for (int m = 0; m < o.count && result != Z51_CA65_OK; m++) {
            Z51Ca65Encoded r = cpu->encode(a, op, o.modes[m], o.value, bytes, &length);
            if (r == Z51_CA65_NO_FORM) {
                continue;
            }
            if (result == Z51_CA65_NO_FORM) {
                tried = o.modes[m];   /* the first form it has: its range's message */
            }
            result = r;
            if (r == Z51_CA65_RANGE && o.unknown) {
                result = Z51_CA65_OK;   /* not known yet: its size, any bytes */
                cpu->encode(a, op, o.modes[m], 0, bytes, &length);
            }
        }
    }
    if (result == Z51_CA65_NO_FORM) {
        const char *s;
        size_t n = z51_asm_trim(rest, strlen(rest), &s);
        Z51_ASM_ERROR(a, "no such instruction: %s%s%.*s", mnemonic, n ? " " : "", (int)n, s);
        return true;
    }
    if (result == Z51_CA65_RANGE) {
        if (a->final) {
            cpu->range_error(a, tried, o.value);
        }
        cpu->encode(a, op, tried, 0, bytes, &length);
    }
    if (cpu->after != NULL) {
        cpu->after(a, op, &o);
    }
    for (size_t i = 0; i < length; i++) {
        z51_asm_emit(a, bytes[i]);
    }
    return true;
}
