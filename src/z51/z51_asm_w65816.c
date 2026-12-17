/*
 * z51/z51_asm_w65816.c - The 65816's instructions (see z51_asm_internal.h, D-141).
 *
 * ca65's operands (z51_asm_ca65.c) into the 65816's modes, which w65816isa encodes: no
 * encoding is written here; MVN's and MVP's `#src,#dst` read here. The immediates' widths are
 * the pass's (A8, A16, I8, I16, and REP and SEP with a known value change them); a pass starts
 * with both 8-bit.
 */
#include "z51/z51_asm_internal.h"

#include <string.h>

CORE_STATIC_ASSERT(W65816ISA_MAX_LENGTH <= Z51_CA65_MAX_LENGTH, w65816_fits);
CORE_STATIC_ASSERT((unsigned)W65816ISA_ENCODE_OK == (unsigned)Z51_CA65_OK &&
                       (unsigned)W65816ISA_ENCODE_NO_FORM == (unsigned)Z51_CA65_NO_FORM &&
                       (unsigned)W65816ISA_ENCODE_RANGE == (unsigned)Z51_CA65_RANGE,
                   w65816_results);

static const Z51Ca65Indexed INDEXED[] = {
    { 0, { W65816ISA_DP, W65816ISA_ABS, W65816ISA_LONG } },
    { 'x', { W65816ISA_DPX, W65816ISA_ABX, W65816ISA_LONGX } },
    { 'y', { W65816ISA_DPY, W65816ISA_ABY, -1 } },
    { 's', { W65816ISA_SR, -1, -1 } },
};

static const Z51Ca65Bracketed BRACKETED[] = {
    { '(', 0, 0, W65816ISA_DPI, W65816ISA_IND },
    { '(', 'x', 0, W65816ISA_DPIX, W65816ISA_INDX },
    { '(', 0, 'y', W65816ISA_DPIY, -1 },
    { '(', 's', 'y', W65816ISA_SRIY, -1 },
    { '[', 0, 0, W65816ISA_DPIL, W65816ISA_INDL },
    { '[', 0, 'y', W65816ISA_DPILY, -1 },
};

static const int IMMEDIATE[] = { W65816ISA_IMM_M, W65816ISA_IMM_X, W65816ISA_IMM8, -1 };

/* The operations' relative modes */
static const struct {
    int op, mode;
} BRANCHES[] = {
    { W65816ISA_BCC, W65816ISA_REL }, { W65816ISA_BCS, W65816ISA_REL },
    { W65816ISA_BEQ, W65816ISA_REL }, { W65816ISA_BMI, W65816ISA_REL },
    { W65816ISA_BNE, W65816ISA_REL }, { W65816ISA_BPL, W65816ISA_REL },
    { W65816ISA_BRA, W65816ISA_REL }, { W65816ISA_BVC, W65816ISA_REL },
    { W65816ISA_BVS, W65816ISA_REL }, { W65816ISA_BRL, W65816ISA_RELL },
    { W65816ISA_PER, W65816ISA_RELL },
};

/* MVN and MVP: `#src,#dst` (or bare banks). */
static bool read_move(Z51Asm *a, const char *rest, Z51Ca65Operand *o)
{
    char ops[3][Z51_ASM_OPERAND_MAX];
    Z51Ca65Operand bank[2];
    if (z51_asm_split(rest, ops, 3) != 2) {
        return false;
    }
    for (int i = 0; i < 2; i++) {
        const char *s;
        z51_asm_trim(ops[i], strlen(ops[i]), &s);
        memset(&bank[i], 0, sizeof bank[i]);
        if (!(s[0] == '#' ? z51_ca65_immediate(a, s, &bank[i])
                          : z51_ca65_value(a, s, &bank[i]))) {
            return false;
        }
    }
    o->value = (bank[0].value & 0xFF) << 8 | (bank[1].value & 0xFF);
    o->unknown = bank[0].unknown || bank[1].unknown;
    o->modes[o->count++] = W65816ISA_MOVE;
    return true;
}

/* After CPU, which it reads. */
static bool operands(Z51Asm *a, int op, const char *rest, Z51Ca65Operand *o);

/* An immediate's bytes for the mode, by the pass's widths; 0 not one. */
static int immediate_bytes(const Z51Asm *a, W65816IsaMode mode)
{
    bool immediate = mode == W65816ISA_IMM_M || mode == W65816ISA_IMM_X || mode == W65816ISA_IMM8;
    return immediate ? (int)w65816isa_mode_operand_size(mode, a->widths) : 0;
}

static Z51Ca65Encoded encode(Z51Asm *a, int op, int mode, int32_t value, uint8_t *bytes,
                             size_t *length)
{
    W65816IsaInsn insn;
    int imm = immediate_bytes(a, (W65816IsaMode)mode);
    memset(&insn, 0, sizeof insn);
    insn.op = (uint8_t)op;
    insn.mode = (uint8_t)mode;
    if (imm && value < 0 && value >= -(1 << (8 * imm - 1))) {
        value &= (1 << (8 * imm)) - 1;             /* #-1: FFh or FFFFh */
    }
    insn.value = (uint32_t)value;
    if (value < 0 && mode != W65816ISA_REL && mode != W65816ISA_RELL) {
        insn.value = 0xFFFFFFFFu;                  /* out of any range */
    }
    return (Z51Ca65Encoded)w65816isa_encode(&insn, a->line_pc, a->widths, bytes, length);
}

/* REP and SEP with a known value: the widths that follow. */
static void follow_widths(Z51Asm *a, int op, const Z51Ca65Operand *o)
{
    unsigned bits = 0;
    if ((op != W65816ISA_REP && op != W65816ISA_SEP) || o->unknown) {
        return;
    }
    bits |= o->value & W65816ISA_FLAG_M ? W65816ISA_M8 : 0;
    bits |= o->value & W65816ISA_FLAG_X ? W65816ISA_X8 : 0;
    a->widths = op == W65816ISA_SEP ? a->widths | bits : a->widths & ~bits;
}

static void range_error(Z51Asm *a, int mode, int32_t v)
{
    int imm = immediate_bytes(a, (W65816IsaMode)mode);
    if (mode == W65816ISA_REL) {
        Z51_ASM_ERROR(a, "branch too far (%d bytes)",
                      (int)(v - ((int32_t)(a->line_pc & 0xFFFF) + 2)));
    } else if (imm) {
        Z51_ASM_ERROR(a, "value %d does not fit in %s", (int)v, imm == 1 ? "a byte" : "a word");
    } else if (w65816isa_mode_operand_size((W65816IsaMode)mode, a->widths) == 1) {
        Z51_ASM_ERROR(a, "address %Xh is not in the direct page", (unsigned)v);
    } else {
        Z51_ASM_ERROR(a, "address %Xh does not fit the instruction", (unsigned)v);
    }
}

static const Z51Ca65Cpu CPU = {
    INDEXED,      CORE_ARRAY_COUNT(INDEXED), BRACKETED, CORE_ARRAY_COUNT(BRACKETED),
    W65816ISA_IMP, W65816ISA_ACC,            IMMEDIATE, operands,
    encode,       range_error,               follow_widths,
};

static bool operands(Z51Asm *a, int op, const char *rest, Z51Ca65Operand *o)
{
    int branch = -1;
    if (op == W65816ISA_MVN || op == W65816ISA_MVP) {
        return read_move(a, rest, o);
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(BRANCHES); i++) {
        branch = BRANCHES[i].op == op ? BRANCHES[i].mode : branch;
    }
    return z51_ca65_operands(a, &CPU, branch, rest, o);
}

bool z51_asm_instruction_65816(Z51Asm *a, const char *mnemonic, const char *rest)
{
    int op = w65816isa_op_by_name(mnemonic, strlen(mnemonic));
    return op >= 0 && z51_ca65_instruction(a, &CPU, op, mnemonic, rest);
}
