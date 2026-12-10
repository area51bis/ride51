/*
 * m6502isa/m6502isa_decode.c - Bytes to instructions: the opcode's row of
 * m6502isa_opcodes and its mode's operand.
 */
#include "m6502isa/m6502isa_internal.h"

#include <string.h>

#define X_ M6502ISA_UNIT_X
#define Y_ M6502ISA_UNIT_Y

/* operand size, index, data address; in M6502IsaMode's order */
const M6502IsaModeInfo m6502isa_modes[M6502ISA_MODE_COUNT] = {
    { 0, 0,  0 },   /* IMP */
    { 0, 0,  0 },   /* ACC */
    { 1, 0,  0 },   /* IMM */
    { 1, 0,  1 },   /* ZP */
    { 1, X_, 1 },   /* ZPX */
    { 1, Y_, 1 },   /* ZPY */
    { 2, 0,  1 },   /* ABS */
    { 2, X_, 1 },   /* ABX */
    { 2, Y_, 1 },   /* ABY */
    { 2, 0,  0 },   /* IND: a code address, its pointer read */
    { 1, X_, 1 },   /* IZX */
    { 1, Y_, 1 },   /* IZY */
    { 1, 0,  0 },   /* REL */
};

unsigned m6502isa_mode_operand_size(M6502IsaMode mode)
{
    return m6502isa_modes[mode].operand_size;
}

size_t m6502isa_decode(const uint8_t *code, size_t avail, uint16_t address, M6502IsaInsn *out)
{
    const M6502IsaOpcode *o;
    size_t length;
    memset(out, 0, sizeof *out);
    if (avail == 0) {
        return 0;
    }
    o = &m6502isa_opcodes[code[0]];
    length = 1u + m6502isa_modes[o->mode].operand_size;
    if (avail < length) {
        return 0;
    }
    out->op = o->op;
    out->mode = o->mode;
    out->length = (uint8_t)length;
    out->cycles = o->cycles;
    out->cycles_max = o->cycles_max;
    out->documented = o->documented != 0;
    out->flow = m6502isa_ops[o->op].flow;
    if (length == 2) {
        out->value = code[1];
    } else if (length == 3) {
        out->value = (uint16_t)(code[1] | (code[2] << 8));
    }
    if (o->mode == M6502ISA_REL) {
        out->value = (uint16_t)(address + 2u + (int8_t)code[1]);
    }
    if (o->mode == M6502ISA_REL ||
        (o->mode == M6502ISA_ABS && (o->op == M6502ISA_JMP || o->op == M6502ISA_JSR))) {
        out->has_target = true;
        out->target = out->value;
    }
    return length;
}
