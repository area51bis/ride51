/*
 * sm83isa/sm83isa_encode.c - Instructions to bytes (see sm83isa.h).
 *
 * The encoder is the decoder inverted: sm83isa_encoder_create decodes every opcode and CB
 * opcode once and keeps, for each form (operation, operand kinds and registers, the
 * numbers inside the opcode), its opcode's bytes. Nothing about encodings is written here,
 * so an assembler can never disagree with the disassembler.
 */
#include "sm83isa/sm83isa_internal.h"

#include "core/alloc.h"

#include <string.h>

#define FORMS 512u   /* the opcodes and the CB opcodes, at most */

typedef struct Entry {
    uint8_t    op;
    Sm83IsaArg arg[2];      /* values kept only where they are part of the opcode */
    uint8_t    bytes[2];    /* the opcode (CB and its second byte) */
    uint8_t    opcode_length, length;
} Entry;

struct Sm83IsaEncoder {
    Entry  entries[FORMS];  /* by operation */
    size_t first[SM83ISA_OP_COUNT + 1];
};

/* Whether an argument's value is part of the opcode (and so of the form). */
static bool value_in_opcode(const Sm83IsaArg *a)
{
    return a->kind == SM83ISA_ARG_COND || a->kind == SM83ISA_ARG_NUMBER ||
           a->kind == SM83ISA_ARG_VECTOR || a->kind == SM83ISA_ARG_BYTE;
}

/* Decodes one opcode (operands zero) and keeps it as an entry, in `list` by operation. */
static void add_form(Entry *list, size_t *count, const uint8_t *bytes, size_t opcode_length)
{
    static const uint8_t ZEROS[SM83ISA_MAX_LENGTH + 1] = { 0 };
    uint8_t code[SM83ISA_MAX_LENGTH + 1];
    Sm83IsaInsn insn;
    Entry *e;
    unsigned i;
    memcpy(code, ZEROS, sizeof code);
    memcpy(code, bytes, opcode_length);
    if (sm83isa_decode(code, sizeof code, 0, &insn) == 0 || insn.op == SM83ISA_DB) {
        return;
    }
    e = &list[(*count)++];
    memset(e, 0, sizeof *e);
    e->op = insn.op;
    for (i = 0; i < 2; i++) {
        e->arg[i] = insn.arg[i];
        if (!value_in_opcode(&e->arg[i])) {
            e->arg[i].value = 0;
        }
    }
    memcpy(e->bytes, bytes, opcode_length);
    e->opcode_length = (uint8_t)opcode_length;
    e->length = insn.length;
}

Sm83IsaEncoder *sm83isa_encoder_create(void)
{
    Sm83IsaEncoder *e = CORE_NEW(Sm83IsaEncoder);
    Entry *all = (Entry *)core_alloc(FORMS * sizeof *all);
    size_t count = 0, placed = 0, i;
    unsigned op, code;
    for (code = 0; code < 256u; code++) {
        uint8_t bytes[2];
        bytes[0] = (uint8_t)code;
        if (code != 0xCBu) {
            add_form(all, &count, bytes, 1);
        }
        bytes[0] = 0xCB;
        bytes[1] = (uint8_t)code;
        add_form(all, &count, bytes, 2);
    }
    for (op = 0; op < SM83ISA_OP_COUNT; op++) {       /* by operation, in opcode order */
        e->first[op] = placed;
        for (i = 0; i < count; i++) {
            if (all[i].op == op) {
                e->entries[placed++] = all[i];
            }
        }
    }
    e->first[SM83ISA_OP_COUNT] = placed;
    core_free(all);
    return e;
}

void sm83isa_encoder_destroy(Sm83IsaEncoder *e)
{
    core_free(e);
}

static bool same_form(const Entry *f, const Sm83IsaInsn *insn)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        const Sm83IsaArg *a = &insn->arg[i], *b = &f->arg[i];
        if (a->kind != b->kind || a->reg != b->reg ||
            (value_in_opcode(b) && a->value != b->value)) {
            return false;
        }
    }
    return true;
}

/* An operand's bytes at `out` (its kind's size); whether its value fits. */
static bool put_value(const Sm83IsaArg *a, uint16_t address, size_t length, uint8_t *out)
{
    int32_t v = a->value;
    switch (a->kind) {
    case SM83ISA_ARG_IMM8:
        out[0] = (uint8_t)v;
        return v >= -128 && v <= 0xFF;
    case SM83ISA_ARG_HIGH_IMM:
        out[0] = (uint8_t)v;
        return v >= 0xFF00 && v <= 0xFFFF;
    case SM83ISA_ARG_SP_OFFSET:
    case SM83ISA_ARG_OFFSET:
        out[0] = (uint8_t)v;
        return v >= -128 && v <= 127;
    case SM83ISA_ARG_REL:
        v -= (int32_t)address + (int32_t)length;
        out[0] = (uint8_t)v;
        return v >= -128 && v <= 127;
    case SM83ISA_ARG_IMM16:
    case SM83ISA_ARG_IND_IMM:
        out[0] = (uint8_t)v;
        out[1] = (uint8_t)(v >> 8);
        return v >= -32768 && v <= 0xFFFF;
    default:
        return true;
    }
}

Sm83IsaEncodeResult sm83isa_encode(const Sm83IsaEncoder *e, const Sm83IsaInsn *insn,
                                   uint16_t address, uint8_t out[SM83ISA_MAX_LENGTH],
                                   size_t *length)
{
    size_t i;
    *length = 0;
    if (insn->op >= SM83ISA_OP_COUNT) {
        return SM83ISA_ENCODE_NO_FORM;
    }
    for (i = e->first[insn->op]; i < e->first[insn->op + 1u]; i++) {
        const Entry *f = &e->entries[i];
        bool fits = true;
        unsigned k;
        if (!same_form(f, insn)) {
            continue;
        }
        memcpy(out, f->bytes, f->opcode_length);
        for (k = 0; k < 2; k++) {
            fits &= put_value(&insn->arg[k], address, f->length, out + f->opcode_length);
        }
        *length = f->length;
        return fits ? SM83ISA_ENCODE_OK : SM83ISA_ENCODE_RANGE;
    }
    return SM83ISA_ENCODE_NO_FORM;
}
