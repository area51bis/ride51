/*
 * m6502isa/m6502isa_encode.c - Instructions to bytes: the decoder's table
 * inverted once, never written by hand.
 */
#include "m6502isa/m6502isa_internal.h"

#include "core/alloc.h"

struct M6502IsaEncoder {
    int16_t opcode[M6502ISA_OP_COUNT][M6502ISA_MODE_COUNT];   /* -1: none */
};

M6502IsaEncoder *m6502isa_encoder_create(void)
{
    M6502IsaEncoder *e = (M6502IsaEncoder *)core_alloc(sizeof *e);
    unsigned op, mode, code;
    for (op = 0; op < M6502ISA_OP_COUNT; op++) {
        for (mode = 0; mode < M6502ISA_MODE_COUNT; mode++) {
            e->opcode[op][mode] = -1;
        }
    }
    /* In opcode order, so the lowest comes first; a documented one replaces an
     * undocumented one. */
    for (code = 0; code < 256; code++) {
        const M6502IsaOpcode *o = &m6502isa_opcodes[code];
        int16_t *slot = &e->opcode[o->op][o->mode];
        if (*slot < 0 || (o->documented && !m6502isa_opcodes[*slot].documented)) {
            *slot = (int16_t)code;
        }
    }
    return e;
}

void m6502isa_encoder_destroy(M6502IsaEncoder *e)
{
    core_free(e);
}

M6502IsaEncodeResult m6502isa_encode(const M6502IsaEncoder *e, const M6502IsaInsn *insn,
                                     uint16_t address, uint8_t out[M6502ISA_MAX_LENGTH],
                                     size_t *length)
{
    int code = e->opcode[insn->op][insn->mode];
    unsigned size;
    M6502IsaEncodeResult result = M6502ISA_ENCODE_OK;
    if (code < 0) {
        *length = 0;
        return M6502ISA_ENCODE_NO_FORM;
    }
    size = m6502isa_modes[insn->mode].operand_size;
    out[0] = (uint8_t)code;
    if (insn->mode == M6502ISA_REL) {
        long offset = (long)insn->value - ((long)address + 2);
        if (offset < -128 || offset > 127) {
            result = M6502ISA_ENCODE_RANGE;
        }
        out[1] = (uint8_t)offset;
    } else if (size == 1) {
        if (insn->value > 0xFFu) {
            result = M6502ISA_ENCODE_RANGE;
        }
        out[1] = (uint8_t)insn->value;
    } else if (size == 2) {
        out[1] = (uint8_t)insn->value;
        out[2] = (uint8_t)(insn->value >> 8);
    }
    *length = 1u + size;
    return result;
}
