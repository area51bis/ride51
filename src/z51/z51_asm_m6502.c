/*
 * z51/z51_asm_m6502.c - The 6502's instructions (see z51_asm_internal.h, D-129).
 *
 * ca65's operands (z51_asm_ca65.c) into the 6502's modes, which m6502isa encodes: no encoding
 * is written here. The zero page is the direct page's size; `#v` from -128 is its byte.
 */
#include "z51/z51_asm_internal.h"

#include <string.h>

CORE_STATIC_ASSERT(M6502ISA_MAX_LENGTH <= Z51_CA65_MAX_LENGTH, m6502_fits);
CORE_STATIC_ASSERT((unsigned)M6502ISA_ENCODE_OK == (unsigned)Z51_CA65_OK &&
                       (unsigned)M6502ISA_ENCODE_NO_FORM == (unsigned)Z51_CA65_NO_FORM &&
                       (unsigned)M6502ISA_ENCODE_RANGE == (unsigned)Z51_CA65_RANGE,
                   m6502_results);

static const Z51Ca65Indexed INDEXED[] = {
    { 0, { M6502ISA_ZP, M6502ISA_ABS, -1 } },
    { 'x', { M6502ISA_ZPX, M6502ISA_ABX, -1 } },
    { 'y', { M6502ISA_ZPY, M6502ISA_ABY, -1 } },
};

static const Z51Ca65Bracketed BRACKETED[] = {
    { '(', 0, 0, -1, M6502ISA_IND },
    { '(', 'x', 0, M6502ISA_IZX, -1 },
    { '(', 0, 'y', M6502ISA_IZY, -1 },
};

static const int IMMEDIATE[] = { M6502ISA_IMM, -1 };

static bool is_branch(int op)
{
    static const int BRANCHES[] = { M6502ISA_BCC, M6502ISA_BCS, M6502ISA_BEQ, M6502ISA_BMI,
                                    M6502ISA_BNE, M6502ISA_BPL, M6502ISA_BVC, M6502ISA_BVS };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(BRANCHES); i++) {
        if (BRANCHES[i] == op) {
            return true;
        }
    }
    return false;
}

/* After CPU, which it reads. */
static bool operands(Z51Asm *a, int op, const char *rest, Z51Ca65Operand *o);

static Z51Ca65Encoded encode(Z51Asm *a, int op, int mode, int32_t value, uint8_t *bytes,
                             size_t *length)
{
    M6502IsaInsn insn;
    memset(&insn, 0, sizeof insn);
    if (mode == M6502ISA_IMM && value >= -128 && value < 0) {
        value &= 0xFF;   /* #-1: FFh */
    }
    insn.op = (uint8_t)op;
    insn.mode = (uint8_t)mode;
    insn.value = (uint16_t)value;
    return (Z51Ca65Encoded)m6502isa_encode(a->encoder_6502, &insn, (uint16_t)a->line_pc, bytes,
                                           length);
}

static void range_error(Z51Asm *a, int mode, int32_t v)
{
    if (mode == M6502ISA_REL) {
        Z51_ASM_ERROR(a, "branch too far (%d bytes)", (int)(v - ((int32_t)a->line_pc + 2)));
    } else if (mode == M6502ISA_IMM) {
        Z51_ASM_ERROR(a, "value %d does not fit in a byte", (int)v);
    } else if (m6502isa_mode_operand_size((M6502IsaMode)mode) == 1) {
        Z51_ASM_ERROR(a, "address %04Xh is not in the zero page", (unsigned)v & 0xFFFFu);
    } else {
        Z51_ASM_ERROR(a, "value %d does not fit in a word", (int)v);
    }
}

static const Z51Ca65Cpu CPU = {
    INDEXED,     CORE_ARRAY_COUNT(INDEXED), BRACKETED, CORE_ARRAY_COUNT(BRACKETED),
    M6502ISA_IMP, M6502ISA_ACC,             IMMEDIATE, operands,
    encode,      range_error,               NULL,
};

static bool operands(Z51Asm *a, int op, const char *rest, Z51Ca65Operand *o)
{
    return z51_ca65_operands(a, &CPU, is_branch(op) ? M6502ISA_REL : -1, rest, o);
}

bool z51_asm_instruction_6502(Z51Asm *a, const char *mnemonic, const char *rest)
{
    int op = m6502isa_op_by_name(mnemonic, strlen(mnemonic));
    return op >= 0 && z51_ca65_instruction(a, &CPU, op, mnemonic, rest);
}
