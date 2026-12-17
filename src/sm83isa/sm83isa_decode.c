/*
 * sm83isa/sm83isa_decode.c - Bytes to instructions (see sm83isa.h).
 *
 * The opcodes outside 40h-BFh are a table of forms; the regular blocks (LD r,r', the ALU,
 * CB) are built from their bit fields. Cycles are machine cycles, as emu/sm83 runs them
 * (test_sm83 checks every opcode against it).
 */
#include "sm83isa/sm83isa_internal.h"

#include <string.h>

typedef struct Form {
    uint8_t    op;
    Sm83IsaArg arg[2];   /* COND, NUMBER and VECTOR carry their value; the others are filled */
    uint8_t    cycles;   /* not taken / once */
    uint8_t    taken;    /* taken, 0 if the same */
} Form;

#define X0      { SM83ISA_ARG_NONE, 0, 0 }
#define R(x)    { SM83ISA_ARG_REG, SM83ISA_REG_##x, 0 }
#define N       { SM83ISA_ARG_IMM8, 0, 0 }
#define NN      { SM83ISA_ARG_IMM16, 0, 0 }
#define REL     { SM83ISA_ARG_REL, 0, 0 }
#define IND(x)  { SM83ISA_ARG_IND_REG, SM83ISA_REG_##x, 0 }
#define INN     { SM83ISA_ARG_IND_IMM, 0, 0 }
#define HN      { SM83ISA_ARG_HIGH_IMM, 0, 0 }
#define HC      { SM83ISA_ARG_HIGH_C, 0, 0 }
#define SPE     { SM83ISA_ARG_SP_OFFSET, 0, 0 }
#define E8      { SM83ISA_ARG_OFFSET, 0, 0 }
#define CC(x)   { SM83ISA_ARG_COND, 0, SM83ISA_COND_##x }
#define VEC(v)  { SM83ISA_ARG_VECTOR, 0, v }
#define BYTE    { SM83ISA_ARG_BYTE, 0, 0 }

#define F0(o, c, t)       { SM83ISA_##o, { X0, X0 }, c, t }
#define F1(o, a, c, t)    { SM83ISA_##o, { a, X0 }, c, t }
#define F2(o, a, b, c, t) { SM83ISA_##o, { a, b }, c, t }
#define LOCK              F1(DB, BYTE, 1, 0)

/* 00h-3Fh and C0h-FFh; 40h-BFh and CB are built in code. */
static const Form MAIN[256] = {
    [0x00] = F0(NOP, 1, 0),                  [0x01] = F2(LD, R(BC), NN, 3, 0),
    [0x02] = F2(LD, IND(BC), R(A), 2, 0),    [0x03] = F1(INC, R(BC), 2, 0),
    [0x04] = F1(INC, R(B), 1, 0),            [0x05] = F1(DEC, R(B), 1, 0),
    [0x06] = F2(LD, R(B), N, 2, 0),          [0x07] = F0(RLCA, 1, 0),
    [0x08] = F2(LD, INN, R(SP), 5, 0),       [0x09] = F2(ADD, R(HL), R(BC), 2, 0),
    [0x0A] = F2(LD, R(A), IND(BC), 2, 0),    [0x0B] = F1(DEC, R(BC), 2, 0),
    [0x0C] = F1(INC, R(C), 1, 0),            [0x0D] = F1(DEC, R(C), 1, 0),
    [0x0E] = F2(LD, R(C), N, 2, 0),          [0x0F] = F0(RRCA, 1, 0),
    [0x10] = F0(STOP, 1, 0),                 [0x11] = F2(LD, R(DE), NN, 3, 0),
    [0x12] = F2(LD, IND(DE), R(A), 2, 0),    [0x13] = F1(INC, R(DE), 2, 0),
    [0x14] = F1(INC, R(D), 1, 0),            [0x15] = F1(DEC, R(D), 1, 0),
    [0x16] = F2(LD, R(D), N, 2, 0),          [0x17] = F0(RLA, 1, 0),
    [0x18] = F1(JR, REL, 3, 0),              [0x19] = F2(ADD, R(HL), R(DE), 2, 0),
    [0x1A] = F2(LD, R(A), IND(DE), 2, 0),    [0x1B] = F1(DEC, R(DE), 2, 0),
    [0x1C] = F1(INC, R(E), 1, 0),            [0x1D] = F1(DEC, R(E), 1, 0),
    [0x1E] = F2(LD, R(E), N, 2, 0),          [0x1F] = F0(RRA, 1, 0),
    [0x20] = F2(JR, CC(NZ), REL, 2, 3),      [0x21] = F2(LD, R(HL), NN, 3, 0),
    [0x22] = F2(LD, IND(HLI), R(A), 2, 0),   [0x23] = F1(INC, R(HL), 2, 0),
    [0x24] = F1(INC, R(H), 1, 0),            [0x25] = F1(DEC, R(H), 1, 0),
    [0x26] = F2(LD, R(H), N, 2, 0),          [0x27] = F0(DAA, 1, 0),
    [0x28] = F2(JR, CC(Z), REL, 2, 3),       [0x29] = F2(ADD, R(HL), R(HL), 2, 0),
    [0x2A] = F2(LD, R(A), IND(HLI), 2, 0),   [0x2B] = F1(DEC, R(HL), 2, 0),
    [0x2C] = F1(INC, R(L), 1, 0),            [0x2D] = F1(DEC, R(L), 1, 0),
    [0x2E] = F2(LD, R(L), N, 2, 0),          [0x2F] = F0(CPL, 1, 0),
    [0x30] = F2(JR, CC(NC), REL, 2, 3),      [0x31] = F2(LD, R(SP), NN, 3, 0),
    [0x32] = F2(LD, IND(HLD), R(A), 2, 0),   [0x33] = F1(INC, R(SP), 2, 0),
    [0x34] = F1(INC, IND(HL), 3, 0),         [0x35] = F1(DEC, IND(HL), 3, 0),
    [0x36] = F2(LD, IND(HL), N, 3, 0),       [0x37] = F0(SCF, 1, 0),
    [0x38] = F2(JR, CC(C), REL, 2, 3),       [0x39] = F2(ADD, R(HL), R(SP), 2, 0),
    [0x3A] = F2(LD, R(A), IND(HLD), 2, 0),   [0x3B] = F1(DEC, R(SP), 2, 0),
    [0x3C] = F1(INC, R(A), 1, 0),            [0x3D] = F1(DEC, R(A), 1, 0),
    [0x3E] = F2(LD, R(A), N, 2, 0),          [0x3F] = F0(CCF, 1, 0),
    [0xC0] = F1(RET, CC(NZ), 2, 5),          [0xC1] = F1(POP, R(BC), 3, 0),
    [0xC2] = F2(JP, CC(NZ), NN, 3, 4),       [0xC3] = F1(JP, NN, 4, 0),
    [0xC4] = F2(CALL, CC(NZ), NN, 3, 6),     [0xC5] = F1(PUSH, R(BC), 4, 0),
    [0xC6] = F2(ADD, R(A), N, 2, 0),         [0xC7] = F1(RST, VEC(0x00), 4, 0),
    [0xC8] = F1(RET, CC(Z), 2, 5),           [0xC9] = F0(RET, 4, 0),
    [0xCA] = F2(JP, CC(Z), NN, 3, 4),        [0xCC] = F2(CALL, CC(Z), NN, 3, 6),
    [0xCD] = F1(CALL, NN, 6, 0),             [0xCE] = F2(ADC, R(A), N, 2, 0),
    [0xCF] = F1(RST, VEC(0x08), 4, 0),       [0xD0] = F1(RET, CC(NC), 2, 5),
    [0xD1] = F1(POP, R(DE), 3, 0),           [0xD2] = F2(JP, CC(NC), NN, 3, 4),
    [0xD3] = LOCK,                           [0xD4] = F2(CALL, CC(NC), NN, 3, 6),
    [0xD5] = F1(PUSH, R(DE), 4, 0),          [0xD6] = F1(SUB, N, 2, 0),
    [0xD7] = F1(RST, VEC(0x10), 4, 0),       [0xD8] = F1(RET, CC(C), 2, 5),
    [0xD9] = F0(RETI, 4, 0),                 [0xDA] = F2(JP, CC(C), NN, 3, 4),
    [0xDB] = LOCK,                           [0xDC] = F2(CALL, CC(C), NN, 3, 6),
    [0xDD] = LOCK,                           [0xDE] = F2(SBC, R(A), N, 2, 0),
    [0xDF] = F1(RST, VEC(0x18), 4, 0),       [0xE0] = F2(LDH, HN, R(A), 3, 0),
    [0xE1] = F1(POP, R(HL), 3, 0),           [0xE2] = F2(LDH, HC, R(A), 2, 0),
    [0xE3] = LOCK,                           [0xE4] = LOCK,
    [0xE5] = F1(PUSH, R(HL), 4, 0),          [0xE6] = F1(AND, N, 2, 0),
    [0xE7] = F1(RST, VEC(0x20), 4, 0),       [0xE8] = F2(ADD, R(SP), E8, 4, 0),
    [0xE9] = F1(JP, R(HL), 1, 0),            [0xEA] = F2(LD, INN, R(A), 4, 0),
    [0xEB] = LOCK,                           [0xEC] = LOCK,
    [0xED] = LOCK,                           [0xEE] = F1(XOR, N, 2, 0),
    [0xEF] = F1(RST, VEC(0x28), 4, 0),       [0xF0] = F2(LDH, R(A), HN, 3, 0),
    [0xF1] = F1(POP, R(AF), 3, 0),           [0xF2] = F2(LDH, R(A), HC, 2, 0),
    [0xF3] = F0(DI, 1, 0),                   [0xF4] = LOCK,
    [0xF5] = F1(PUSH, R(AF), 4, 0),          [0xF6] = F1(OR, N, 2, 0),
    [0xF7] = F1(RST, VEC(0x30), 4, 0),       [0xF8] = F2(LD, R(HL), SPE, 3, 0),
    [0xF9] = F2(LD, R(SP), R(HL), 2, 0),     [0xFA] = F2(LD, R(A), INN, 4, 0),
    [0xFB] = F0(EI, 1, 0),                   [0xFC] = LOCK,
    [0xFD] = LOCK,                           [0xFE] = F1(CP, N, 2, 0),
    [0xFF] = F1(RST, VEC(0x38), 4, 0)
};

/* The r field: B C D E H L [HL] A. */
static const Sm83IsaArg REG8[8] = { R(B), R(C), R(D), R(E), R(H), R(L), IND(HL), R(A) };
/* The ALU's y field; the first two and SBC take A as their first operand. */
static const uint8_t ALU[8] = { SM83ISA_ADD, SM83ISA_ADC, SM83ISA_SUB, SM83ISA_SBC,
                                SM83ISA_AND, SM83ISA_XOR, SM83ISA_OR, SM83ISA_CP };
static const uint8_t ROT[8] = { SM83ISA_RLC, SM83ISA_RRC, SM83ISA_RL, SM83ISA_RR,
                                SM83ISA_SLA, SM83ISA_SRA, SM83ISA_SWAP, SM83ISA_SRL };
static const uint8_t BITOP[4] = { 0, SM83ISA_BIT, SM83ISA_RES, SM83ISA_SET };

/* ---- Forms ------------------------------------------------------------------------- */

/* The form of an opcode in 40h-BFh. */
static Form regular_form(unsigned op)
{
    static const Sm83IsaArg A = R(A);
    static const Sm83IsaArg NONE = X0;
    unsigned s = op & 7u, y = (op >> 3) & 7u;
    Form f;
    memset(&f, 0, sizeof f);
    if (op == 0x76) {
        f.op = SM83ISA_HALT;
        f.cycles = 1;
    } else if (op < 0x80) {
        f.op = SM83ISA_LD;
        f.arg[0] = REG8[y];
        f.arg[1] = REG8[s];
        f.cycles = (s == 6 || y == 6) ? 2 : 1;
    } else {
        bool with_a = y == 0 || y == 1 || y == 3;          /* add a,  adc a,  sbc a, */
        f.op = ALU[y];
        f.arg[0] = with_a ? A : REG8[s];
        f.arg[1] = with_a ? REG8[s] : NONE;
        f.cycles = s == 6 ? 2 : 1;
    }
    return f;
}

/* The form of CB `op`: rotations and shifts, BIT, RES, SET. */
static Form cb_form(unsigned op)
{
    static const Sm83IsaArg NONE = X0;
    unsigned s = op & 7u, y = (op >> 3) & 7u, x = op >> 6;
    Form f;
    memset(&f, 0, sizeof f);
    if (x == 0) {
        f.op = ROT[y];
        f.arg[0] = REG8[s];
        f.arg[1] = NONE;
    } else {
        f.op = BITOP[x];
        f.arg[0].kind = SM83ISA_ARG_NUMBER;
        f.arg[0].value = (int32_t)y;
        f.arg[1] = REG8[s];
    }
    f.cycles = s != 6 ? 2 : x == 1 ? 3 : 4;
    return f;
}

/* ---- Decoding ----------------------------------------------------------------------- */

static size_t operand_size(const Sm83IsaArg *a)
{
    switch (a->kind) {
    case SM83ISA_ARG_IMM8:
    case SM83ISA_ARG_REL:
    case SM83ISA_ARG_HIGH_IMM:
    case SM83ISA_ARG_SP_OFFSET:
    case SM83ISA_ARG_OFFSET:   return 1;
    case SM83ISA_ARG_IMM16:
    case SM83ISA_ARG_IND_IMM:  return 2;
    default:                   return 0;
    }
}

/* An operand's value from the bytes after the opcode (`at`). */
static void read_value(Sm83IsaArg *a, const uint8_t *code, size_t at, uint16_t address,
                       size_t length)
{
    switch (a->kind) {
    case SM83ISA_ARG_IMM8:      a->value = code[at]; break;
    case SM83ISA_ARG_HIGH_IMM:  a->value = 0xFF00 | code[at]; break;
    case SM83ISA_ARG_SP_OFFSET:
    case SM83ISA_ARG_OFFSET:    a->value = (int8_t)code[at]; break;
    case SM83ISA_ARG_REL:
        a->value = (uint16_t)(address + length + (unsigned)(int8_t)code[at]);
        break;
    case SM83ISA_ARG_IMM16:
    case SM83ISA_ARG_IND_IMM:   a->value = code[at] | code[at + 1u] << 8; break;
    default:
        break;
    }
}

size_t sm83isa_decode(const uint8_t *code, size_t avail, uint16_t address, Sm83IsaInsn *out)
{
    Form f;
    size_t at, length, i;
    memset(out, 0, sizeof *out);
    if (avail == 0) {
        return 0;
    }
    if (code[0] == 0xCB) {
        if (avail < 2) {
            return 0;
        }
        f = cb_form(code[1]);
        at = 2;
    } else {
        f = code[0] >= 0x40 && code[0] < 0xC0 ? regular_form(code[0]) : MAIN[code[0]];
        if (f.op == SM83ISA_DB) {
            f.arg[0].value = code[0];           /* the byte that locks the CPU */
        }
        at = 1;
    }
    length = at + operand_size(&f.arg[0]) + operand_size(&f.arg[1]);
    if (avail < length) {
        memset(out, 0, sizeof *out);
        return 0;
    }
    out->op = f.op;
    out->length = (uint8_t)length;
    out->cycles = f.cycles;
    out->cycles_taken = f.taken != 0 ? f.taken : f.cycles;
    out->flow = sm83isa_ops[f.op].flow;
    for (i = 0; i < 2; i++) {
        out->arg[i] = f.arg[i];
        read_value(&out->arg[i], code, at, address, length);
        if (out->arg[i].kind == SM83ISA_ARG_REL || out->arg[i].kind == SM83ISA_ARG_VECTOR ||
            (out->arg[i].kind == SM83ISA_ARG_IMM16 &&
             (f.op == SM83ISA_JP || f.op == SM83ISA_CALL))) {
            out->has_target = true;
            out->target = (uint16_t)out->arg[i].value;
        }
    }
    return length;
}
