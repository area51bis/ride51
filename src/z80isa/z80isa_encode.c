/*
 * z80isa/z80isa_encode.c - Instructions to bytes (see z80isa.h).
 *
 * The encoder is the decoder inverted: z80isa_encoder_create decodes every
 * opcode of every table once and keeps, for each form (operation, operand
 * kinds and registers, the numbers inside the opcode), its bytes and where
 * its displacement and immediate go. Nothing about encodings is written
 * here, so the assembler can never disagree with the disassembler.
 */
#include "z80isa/z80isa_internal.h"

#include "core/alloc.h"

#include <stdlib.h>
#include <string.h>

typedef struct Entry {
    uint8_t   op, copy_to;
    Z80IsaArg arg[2];       /* values kept only where they are part of the opcode */
    uint8_t   bytes[Z80ISA_MAX_LENGTH];
    uint8_t   length, disp_at, imm_at;
    uint16_t  order;        /* when it was decoded: the documented form comes first */
} Entry;

struct Z80IsaEncoder {
    Entry  *entries;        /* by operation */
    size_t  count;
    size_t  first[Z80ISA_OP_COUNT + 1];
};

/* Whether an argument's value is part of the opcode (and so of the form). */
static bool value_in_opcode(const Z80IsaArg *a)
{
    return a->kind == Z80ISA_ARG_COND || a->kind == Z80ISA_ARG_NUMBER ||
           a->kind == Z80ISA_ARG_VECTOR;
}

static bool uses_index(const Z80IsaInsn *insn)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        uint8_t r = insn->arg[i].reg;
        if (insn->arg[i].kind == Z80ISA_ARG_INDEX || r == Z80ISA_REG_IX || r == Z80ISA_REG_IY ||
            r == Z80ISA_REG_IXH || r == Z80ISA_REG_IXL || r == Z80ISA_REG_IYH ||
            r == Z80ISA_REG_IYL) {
            return true;
        }
    }
    return false;
}

/* Decodes one opcode (operands zero) and keeps it as an entry. */
static void add_form(Entry *list, size_t *count, const uint8_t *bytes, size_t prefix_length)
{
    Z80IsaInsn insn;
    Entry *e;
    unsigned i;
    if (z80isa_decode(bytes, 8, 0, &insn) == 0 || insn.op == Z80ISA_DB) {
        return;
    }
    if (prefix_length && (bytes[0] == 0xDD || bytes[0] == 0xFD) && !uses_index(&insn)) {
        return;                         /* a prefix the opcode ignores: the plain form is shorter */
    }
    e = &list[*count];
    memset(e, 0, sizeof *e);
    e->op = insn.op;
    e->copy_to = insn.copy_to;
    for (i = 0; i < 2; i++) {
        e->arg[i] = insn.arg[i];
        if (!value_in_opcode(&e->arg[i])) {
            e->arg[i].value = 0;
        }
    }
    memcpy(e->bytes, bytes, insn.length);
    e->order = (uint16_t)*count;
    e->length = insn.length;
    e->disp_at = insn.disp_at;
    e->imm_at = insn.imm_at;
    (*count)++;
}

/* By operation, shortest first, then in the order decoded. */
static int by_op(const void *a, const void *b)
{
    const Entry *x = (const Entry *)a, *y = (const Entry *)b;
    if (x->op != y->op) {
        return (int)x->op - (int)y->op;
    }
    return x->length != y->length ? (int)x->length - (int)y->length
                                  : (int)x->order - (int)y->order;
}

Z80IsaEncoder *z80isa_encoder_create(void)
{
    static const uint8_t PREFIXES[][2] = {
        { 0 }, { 0xCB }, { 0xED }, { 0xDD }, { 0xFD }, { 0xDD, 0xCB }, { 0xFD, 0xCB }
    };
    static const size_t PREFIX_LENGTH[] = { 0, 1, 1, 1, 1, 2, 2 };
    Z80IsaEncoder *e = (Z80IsaEncoder *)core_alloc_zero(sizeof *e);
    size_t p, i, op;
    e->entries = (Entry *)core_alloc_zero(sizeof(Entry) * 256 * CORE_ARRAY_COUNT(PREFIXES));
    for (p = 0; p < CORE_ARRAY_COUNT(PREFIXES); p++) {
        for (op = 0; op < 256; op++) {
            uint8_t bytes[8] = { 0 };
            size_t at = PREFIX_LENGTH[p];
            if ((p == 0 || p == 3 || p == 4) &&
                (op == 0xCB || op == 0xED || op == 0xDD || op == 0xFD)) {
                continue;                                  /* prefixes: their own tables */
            }
            memcpy(bytes, PREFIXES[p], at);
            /* DDCB d op: the register field from 6, the documented (ix+d) form, so
             * BIT's undocumented aliases come after it */
            bytes[at == 2 ? 3 : at] = at == 2 ? (uint8_t)((op & 0xF8u) | ((op + 6u) & 7u))
                                              : (uint8_t)op;
            add_form(e->entries, &e->count, bytes, at);
        }
    }
    /* Between forms of one length the first decoded wins: ED's mirrors of
     * neg, retn and im come after the documented opcode, DDCB's BIT aliases
     * after (ix+d)'s. */
    qsort(e->entries, e->count, sizeof(Entry), by_op);
    for (i = 0, op = 0; op <= Z80ISA_OP_COUNT; op++) {
        while (i < e->count && e->entries[i].op < op) {
            i++;
        }
        e->first[op] = i;
    }
    return e;
}

void z80isa_encoder_destroy(Z80IsaEncoder *e)
{
    if (e) {
        core_free(e->entries);
        core_free(e);
    }
}

static bool same_form(const Entry *e, const Z80IsaInsn *insn)
{
    unsigned i;
    if (e->copy_to != insn->copy_to) {
        return false;
    }
    for (i = 0; i < 2; i++) {
        const Z80IsaArg *a = &e->arg[i], *b = &insn->arg[i];
        if (a->kind != b->kind || a->reg != b->reg ||
            (value_in_opcode(a) && a->value != b->value)) {
            return false;
        }
    }
    return true;
}

static bool fits(int32_t value, int32_t low, int32_t high)
{
    return value >= low && value <= high;
}

Z80IsaEncodeResult z80isa_encode(const Z80IsaEncoder *e, const Z80IsaInsn *insn,
                                 uint16_t address, uint8_t out[Z80ISA_MAX_LENGTH],
                                 size_t *length)
{
    const Entry *best = NULL;
    size_t i;
    unsigned k;
    bool in_range = true;
    *length = 0;
    if (insn->op >= Z80ISA_OP_COUNT) {
        return Z80ISA_ENCODE_NO_FORM;
    }
    for (i = e->first[insn->op]; i < e->first[insn->op + 1] && !best; i++) {
        if (same_form(&e->entries[i], insn)) {
            best = &e->entries[i];             /* sorted: the first is the one to use */
        }
    }
    if (!best) {
        return Z80ISA_ENCODE_NO_FORM;
    }
    memcpy(out, best->bytes, best->length);
    for (k = 0; k < 2; k++) {
        const Z80IsaArg *a = &insn->arg[k];
        int32_t v = a->value;
        switch (a->kind) {
        case Z80ISA_ARG_INDEX:
            in_range = fits(v, -128, 127) && in_range;
            out[best->disp_at] = (uint8_t)v;
            break;
        case Z80ISA_ARG_IMM8:
        case Z80ISA_ARG_PORT_IMM:
            in_range = fits(v, -128, 255) && in_range;
            out[best->imm_at] = (uint8_t)v;
            break;
        case Z80ISA_ARG_IMM16:
        case Z80ISA_ARG_IND_IMM:
            in_range = fits(v, -32768, 65535) && in_range;
            out[best->imm_at] = (uint8_t)v;
            out[best->imm_at + 1] = (uint8_t)((uint32_t)v >> 8);
            break;
        case Z80ISA_ARG_REL:
            v -= (int32_t)address + best->length;
            in_range = fits(v, -128, 127) && in_range;
            out[best->imm_at] = (uint8_t)v;
            break;
        default:
            break;
        }
    }
    *length = best->length;
    return in_range ? Z80ISA_ENCODE_OK : Z80ISA_ENCODE_RANGE;
}
