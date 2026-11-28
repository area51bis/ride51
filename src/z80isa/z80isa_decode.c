/*
 * z80isa/z80isa_decode.c - Bytes to instructions (see z80isa.h).
 *
 * The unprefixed opcodes outside 40h-BFh and the ED opcodes are tables of
 * forms; the regular blocks (LD r,r', the ALU, CB, DDCB) are built from
 * their bit fields. DD/FD forms are the unprefixed forms with HL, H, L and
 * (HL) replaced, so they are never written twice.
 */
#include "z80isa/z80isa_internal.h"

#include <string.h>

typedef struct Form {
    uint8_t   op;
    Z80IsaArg arg[2];   /* COND, NUMBER and VECTOR carry their value; the others are filled */
    uint8_t   t;        /* not taken / once */
    uint8_t   t2;       /* taken / repeating, 0 if the same */
    bool      valid;
} Form;

#define X0      { Z80ISA_ARG_NONE, 0, 0 }
#define R(x)    { Z80ISA_ARG_REG, Z80ISA_REG_##x, 0 }
#define N       { Z80ISA_ARG_IMM8, 0, 0 }
#define NN      { Z80ISA_ARG_IMM16, 0, 0 }
#define REL     { Z80ISA_ARG_REL, 0, 0 }
#define IND(x)  { Z80ISA_ARG_IND_REG, Z80ISA_REG_##x, 0 }
#define INN     { Z80ISA_ARG_IND_IMM, 0, 0 }
#define PN      { Z80ISA_ARG_PORT_IMM, 0, 0 }
#define PC_     { Z80ISA_ARG_PORT_C, 0, 0 }
#define CC(x)   { Z80ISA_ARG_COND, 0, Z80ISA_COND_##x }
#define NUM(v)  { Z80ISA_ARG_NUMBER, 0, v }
#define VEC(v)  { Z80ISA_ARG_VECTOR, 0, v }

#define F0(o, t, t2)       { Z80ISA_##o, { X0, X0 }, t, t2, true }
#define F1(o, a, t, t2)    { Z80ISA_##o, { a, X0 }, t, t2, true }
#define F2(o, a, b, t, t2) { Z80ISA_##o, { a, b }, t, t2, true }

/* 00h-3Fh and C0h-FFh; 40h-BFh and the prefixes are built in code. */
static const Form MAIN[256] = {
    [0x00] = F0(NOP, 4, 0),                  [0x01] = F2(LD, R(BC), NN, 10, 0),
    [0x02] = F2(LD, IND(BC), R(A), 7, 0),    [0x03] = F1(INC, R(BC), 6, 0),
    [0x04] = F1(INC, R(B), 4, 0),            [0x05] = F1(DEC, R(B), 4, 0),
    [0x06] = F2(LD, R(B), N, 7, 0),          [0x07] = F0(RLCA, 4, 0),
    [0x08] = F2(EX, R(AF), R(AF_ALT), 4, 0), [0x09] = F2(ADD, R(HL), R(BC), 11, 0),
    [0x0A] = F2(LD, R(A), IND(BC), 7, 0),    [0x0B] = F1(DEC, R(BC), 6, 0),
    [0x0C] = F1(INC, R(C), 4, 0),            [0x0D] = F1(DEC, R(C), 4, 0),
    [0x0E] = F2(LD, R(C), N, 7, 0),          [0x0F] = F0(RRCA, 4, 0),
    [0x10] = F1(DJNZ, REL, 8, 13),           [0x11] = F2(LD, R(DE), NN, 10, 0),
    [0x12] = F2(LD, IND(DE), R(A), 7, 0),    [0x13] = F1(INC, R(DE), 6, 0),
    [0x14] = F1(INC, R(D), 4, 0),            [0x15] = F1(DEC, R(D), 4, 0),
    [0x16] = F2(LD, R(D), N, 7, 0),          [0x17] = F0(RLA, 4, 0),
    [0x18] = F1(JR, REL, 12, 0),             [0x19] = F2(ADD, R(HL), R(DE), 11, 0),
    [0x1A] = F2(LD, R(A), IND(DE), 7, 0),    [0x1B] = F1(DEC, R(DE), 6, 0),
    [0x1C] = F1(INC, R(E), 4, 0),            [0x1D] = F1(DEC, R(E), 4, 0),
    [0x1E] = F2(LD, R(E), N, 7, 0),          [0x1F] = F0(RRA, 4, 0),
    [0x20] = F2(JR, CC(NZ), REL, 7, 12),     [0x21] = F2(LD, R(HL), NN, 10, 0),
    [0x22] = F2(LD, INN, R(HL), 16, 0),      [0x23] = F1(INC, R(HL), 6, 0),
    [0x24] = F1(INC, R(H), 4, 0),            [0x25] = F1(DEC, R(H), 4, 0),
    [0x26] = F2(LD, R(H), N, 7, 0),          [0x27] = F0(DAA, 4, 0),
    [0x28] = F2(JR, CC(Z), REL, 7, 12),      [0x29] = F2(ADD, R(HL), R(HL), 11, 0),
    [0x2A] = F2(LD, R(HL), INN, 16, 0),      [0x2B] = F1(DEC, R(HL), 6, 0),
    [0x2C] = F1(INC, R(L), 4, 0),            [0x2D] = F1(DEC, R(L), 4, 0),
    [0x2E] = F2(LD, R(L), N, 7, 0),          [0x2F] = F0(CPL, 4, 0),
    [0x30] = F2(JR, CC(NC), REL, 7, 12),     [0x31] = F2(LD, R(SP), NN, 10, 0),
    [0x32] = F2(LD, INN, R(A), 13, 0),       [0x33] = F1(INC, R(SP), 6, 0),
    [0x34] = F1(INC, IND(HL), 11, 0),        [0x35] = F1(DEC, IND(HL), 11, 0),
    [0x36] = F2(LD, IND(HL), N, 10, 0),      [0x37] = F0(SCF, 4, 0),
    [0x38] = F2(JR, CC(C), REL, 7, 12),      [0x39] = F2(ADD, R(HL), R(SP), 11, 0),
    [0x3A] = F2(LD, R(A), INN, 13, 0),       [0x3B] = F1(DEC, R(SP), 6, 0),
    [0x3C] = F1(INC, R(A), 4, 0),            [0x3D] = F1(DEC, R(A), 4, 0),
    [0x3E] = F2(LD, R(A), N, 7, 0),          [0x3F] = F0(CCF, 4, 0),
    [0xC0] = F1(RET, CC(NZ), 5, 11),         [0xC1] = F1(POP, R(BC), 10, 0),
    [0xC2] = F2(JP, CC(NZ), NN, 10, 0),      [0xC3] = F1(JP, NN, 10, 0),
    [0xC4] = F2(CALL, CC(NZ), NN, 10, 17),   [0xC5] = F1(PUSH, R(BC), 11, 0),
    [0xC6] = F2(ADD, R(A), N, 7, 0),         [0xC7] = F1(RST, VEC(0x00), 11, 0),
    [0xC8] = F1(RET, CC(Z), 5, 11),          [0xC9] = F0(RET, 10, 0),
    [0xCA] = F2(JP, CC(Z), NN, 10, 0),       [0xCC] = F2(CALL, CC(Z), NN, 10, 17),
    [0xCD] = F1(CALL, NN, 17, 0),            [0xCE] = F2(ADC, R(A), N, 7, 0),
    [0xCF] = F1(RST, VEC(0x08), 11, 0),      [0xD0] = F1(RET, CC(NC), 5, 11),
    [0xD1] = F1(POP, R(DE), 10, 0),          [0xD2] = F2(JP, CC(NC), NN, 10, 0),
    [0xD3] = F2(OUT, PN, R(A), 11, 0),       [0xD4] = F2(CALL, CC(NC), NN, 10, 17),
    [0xD5] = F1(PUSH, R(DE), 11, 0),         [0xD6] = F1(SUB, N, 7, 0),
    [0xD7] = F1(RST, VEC(0x10), 11, 0),      [0xD8] = F1(RET, CC(C), 5, 11),
    [0xD9] = F0(EXX, 4, 0),                  [0xDA] = F2(JP, CC(C), NN, 10, 0),
    [0xDB] = F2(IN, R(A), PN, 11, 0),        [0xDC] = F2(CALL, CC(C), NN, 10, 17),
    [0xDE] = F2(SBC, R(A), N, 7, 0),         [0xDF] = F1(RST, VEC(0x18), 11, 0),
    [0xE0] = F1(RET, CC(PO), 5, 11),         [0xE1] = F1(POP, R(HL), 10, 0),
    [0xE2] = F2(JP, CC(PO), NN, 10, 0),      [0xE3] = F2(EX, IND(SP), R(HL), 19, 0),
    [0xE4] = F2(CALL, CC(PO), NN, 10, 17),   [0xE5] = F1(PUSH, R(HL), 11, 0),
    [0xE6] = F1(AND, N, 7, 0),               [0xE7] = F1(RST, VEC(0x20), 11, 0),
    [0xE8] = F1(RET, CC(PE), 5, 11),         [0xE9] = F1(JP, IND(HL), 4, 0),
    [0xEA] = F2(JP, CC(PE), NN, 10, 0),      [0xEB] = F2(EX, R(DE), R(HL), 4, 0),
    [0xEC] = F2(CALL, CC(PE), NN, 10, 17),   [0xEE] = F1(XOR, N, 7, 0),
    [0xEF] = F1(RST, VEC(0x28), 11, 0),      [0xF0] = F1(RET, CC(P), 5, 11),
    [0xF1] = F1(POP, R(AF), 10, 0),          [0xF2] = F2(JP, CC(P), NN, 10, 0),
    [0xF3] = F0(DI, 4, 0),                   [0xF4] = F2(CALL, CC(P), NN, 10, 17),
    [0xF5] = F1(PUSH, R(AF), 11, 0),         [0xF6] = F1(OR, N, 7, 0),
    [0xF7] = F1(RST, VEC(0x30), 11, 0),      [0xF8] = F1(RET, CC(M), 5, 11),
    [0xF9] = F2(LD, R(SP), R(HL), 6, 0),     [0xFA] = F2(JP, CC(M), NN, 10, 0),
    [0xFB] = F0(EI, 4, 0),                   [0xFC] = F2(CALL, CC(M), NN, 10, 17),
    [0xFE] = F1(CP, N, 7, 0),                [0xFF] = F1(RST, VEC(0x38), 11, 0)
};

/* ED 40h-7Fh; entries not valid do nothing ("db"). */
static const Form ED[64] = {
    F2(IN, R(B), PC_, 12, 0),  F2(OUT, PC_, R(B), 12, 0),  F2(SBC, R(HL), R(BC), 15, 0),
    F2(LD, INN, R(BC), 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(0), 8, 0),      F2(LD, R(I), R(A), 9, 0),
    F2(IN, R(C), PC_, 12, 0),  F2(OUT, PC_, R(C), 12, 0),  F2(ADC, R(HL), R(BC), 15, 0),
    F2(LD, R(BC), INN, 20, 0), F0(NEG, 8, 0),              F0(RETI, 14, 0),
    F1(IM, NUM(0), 8, 0),      F2(LD, R(R), R(A), 9, 0),
    F2(IN, R(D), PC_, 12, 0),  F2(OUT, PC_, R(D), 12, 0),  F2(SBC, R(HL), R(DE), 15, 0),
    F2(LD, INN, R(DE), 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(1), 8, 0),      F2(LD, R(A), R(I), 9, 0),
    F2(IN, R(E), PC_, 12, 0),  F2(OUT, PC_, R(E), 12, 0),  F2(ADC, R(HL), R(DE), 15, 0),
    F2(LD, R(DE), INN, 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(2), 8, 0),      F2(LD, R(A), R(R), 9, 0),
    F2(IN, R(H), PC_, 12, 0),  F2(OUT, PC_, R(H), 12, 0),  F2(SBC, R(HL), R(HL), 15, 0),
    F2(LD, INN, R(HL), 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(0), 8, 0),      F0(RRD, 18, 0),
    F2(IN, R(L), PC_, 12, 0),  F2(OUT, PC_, R(L), 12, 0),  F2(ADC, R(HL), R(HL), 15, 0),
    F2(LD, R(HL), INN, 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(0), 8, 0),      F0(RLD, 18, 0),
    F2(IN, R(F), PC_, 12, 0),  F2(OUT, PC_, NUM(0), 12, 0), F2(SBC, R(HL), R(SP), 15, 0),
    F2(LD, INN, R(SP), 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(1), 8, 0),      { 0, { X0, X0 }, 8, 0, false },
    F2(IN, R(A), PC_, 12, 0),  F2(OUT, PC_, R(A), 12, 0),  F2(ADC, R(HL), R(SP), 15, 0),
    F2(LD, R(SP), INN, 20, 0), F0(NEG, 8, 0),              F0(RETN, 14, 0),
    F1(IM, NUM(2), 8, 0),      { 0, { X0, X0 }, 8, 0, false }
};

/* ED A0h-BBh by bits 0-1 (ld, cp, in, out), 3 (decrement) and 4 (repeat). */
static const uint8_t BLOCK[4][4] = {
    { Z80ISA_LDI, Z80ISA_CPI, Z80ISA_INI, Z80ISA_OUTI },
    { Z80ISA_LDD, Z80ISA_CPD, Z80ISA_IND, Z80ISA_OUTD },
    { Z80ISA_LDIR, Z80ISA_CPIR, Z80ISA_INIR, Z80ISA_OTIR },
    { Z80ISA_LDDR, Z80ISA_CPDR, Z80ISA_INDR, Z80ISA_OTDR }
};

/* The r field: B C D E H L (HL) A. */
static const Z80IsaArg REG8[8] = { R(B), R(C), R(D), R(E), R(H), R(L), IND(HL), R(A) };
/* The ALU's y field; the first three take A as their first operand. */
static const uint8_t ALU[8] = { Z80ISA_ADD, Z80ISA_ADC, Z80ISA_SUB, Z80ISA_SBC,
                                Z80ISA_AND, Z80ISA_XOR, Z80ISA_OR, Z80ISA_CP };
static const uint8_t ROT[8] = { Z80ISA_RLC, Z80ISA_RRC, Z80ISA_RL, Z80ISA_RR,
                                Z80ISA_SLA, Z80ISA_SRA, Z80ISA_SLL, Z80ISA_SRL };
static const uint8_t BITOP[4] = { 0, Z80ISA_BIT, Z80ISA_RES, Z80ISA_SET };

/* ---- Forms ------------------------------------------------------------------------- */

/* The form of an unprefixed opcode in 40h-BFh. */
static Form regular_form(unsigned op)
{
    static const Z80IsaArg A = R(A);
    static const Z80IsaArg NONE = X0;
    unsigned s = op & 7u, y = (op >> 3) & 7u;
    Form f;
    memset(&f, 0, sizeof f);
    f.valid = true;
    if (op == 0x76) {
        f.op = Z80ISA_HALT;
        f.t = 4;
    } else if (op < 0x80) {
        f.op = Z80ISA_LD;
        f.arg[0] = REG8[y];
        f.arg[1] = REG8[s];
        f.t = (s == 6 || y == 6) ? 7 : 4;
    } else {
        bool with_a = y == 0 || y == 1 || y == 3;          /* add a,  adc a,  sbc a, */
        f.op = ALU[y];
        f.arg[0] = with_a ? A : REG8[s];
        f.arg[1] = with_a ? REG8[s] : NONE;
        f.t = s == 6 ? 7 : 4;
    }
    return f;
}

static bool is_hl_memory(const Z80IsaArg *a)
{
    return a->kind == Z80ISA_ARG_IND_REG && a->reg == Z80ISA_REG_HL;
}

/* A DD/FD prefix on a form: (HL) becomes (IX+d) when the form reads or
 * writes memory through HL; otherwise H, L, HL and jp's (HL) become IXH,
 * IXL, IX and (IX). EX DE,HL is not changed. Returns whether it reads (IX+d). */
static bool apply_index(Form *f, Z80IsaReg index)
{
    static const uint8_t HALVES[2][2] = { { Z80ISA_REG_IXH, Z80ISA_REG_IXL },
                                          { Z80ISA_REG_IYH, Z80ISA_REG_IYL } };
    bool iy = index == Z80ISA_REG_IY;
    bool memory = f->op != Z80ISA_JP && (is_hl_memory(&f->arg[0]) || is_hl_memory(&f->arg[1]));
    unsigned i;
    if (f->op == Z80ISA_EX && f->arg[0].reg == Z80ISA_REG_DE) {
        return false;
    }
    for (i = 0; i < 2; i++) {
        Z80IsaArg *a = &f->arg[i];
        if (memory) {
            if (is_hl_memory(a)) {
                a->kind = Z80ISA_ARG_INDEX;
                a->reg = (uint8_t)index;
            }
        } else if (a->kind == Z80ISA_ARG_REG || a->kind == Z80ISA_ARG_IND_REG) {
            if (a->reg == Z80ISA_REG_HL) {
                a->reg = (uint8_t)index;
            } else if (a->reg == Z80ISA_REG_H) {
                a->reg = HALVES[iy][0];
            } else if (a->reg == Z80ISA_REG_L) {
                a->reg = HALVES[iy][1];
            }
        }
    }
    return memory;
}

/* ---- Decoding ----------------------------------------------------------------------- */

static size_t too_short(Z80IsaInsn *out)
{
    memset(out, 0, sizeof *out);
    return 0;
}

static unsigned word_at(const uint8_t *code, size_t at)
{
    return (unsigned)(code[at] | (code[at + 1] << 8));
}

/* Fills `out` from a form; `t`/`t2` are its T-states, prefixes included. */
static void finish(Z80IsaInsn *out, const Form *f, size_t length, unsigned t, unsigned t2)
{
    out->op = f->op;
    out->arg[0] = f->arg[0];
    out->arg[1] = f->arg[1];
    out->length = (uint8_t)length;
    out->tstates = (uint8_t)t;
    out->tstates_taken = (uint8_t)(t2 ? t2 : t);
    out->flow = z80isa_ops[f->op].flow;
}

/* CB xx and DD/FD CB d xx. */
static size_t decode_cb(const uint8_t *code, size_t avail, size_t at, Z80IsaReg index,
                        unsigned extra, Z80IsaInsn *out)
{
    static const Z80IsaArg HL_MEMORY = IND(HL);
    Form f;
    unsigned op, y, n, group;
    if (avail < at + (index ? 3u : 2u)) {
        return too_short(out);
    }
    op = code[at + (index ? 2 : 1)];
    y = (op >> 3) & 7u;
    n = op & 7u;
    group = op >> 6;
    memset(&f, 0, sizeof f);
    f.valid = true;
    f.op = group == 0 ? ROT[y] : BITOP[group];
    if (group == 0) {
        f.arg[0] = index ? HL_MEMORY : REG8[n];
    } else {
        f.arg[0].kind = Z80ISA_ARG_NUMBER;
        f.arg[0].value = (int32_t)y;
        f.arg[1] = index ? HL_MEMORY : REG8[n];
    }
    if (!index) {
        finish(out, &f, at + 2, n != 6 ? 8 : (group == 1 ? 12 : 15), 0);
        return out->length;
    }
    apply_index(&f, index);
    f.arg[group == 0 ? 0 : 1].value = (int8_t)code[at + 1];
    finish(out, &f, at + 3, (group == 1 ? 20 : 23) + extra - 4, 0);   /* 23/20 count one prefix */
    out->disp_at = (uint8_t)(at + 1);
    if (n != 6 && group != 1) {
        out->copy_to = REG8[n].reg;               /* the result also goes to a register */
    }
    return out->length;
}

static size_t decode_ed(const uint8_t *code, size_t avail, size_t at, unsigned extra,
                        Z80IsaInsn *out)
{
    Form f;
    unsigned op;
    size_t length = at + 2;
    if (avail < at + 2) {
        return too_short(out);
    }
    op = code[at + 1];
    memset(&f, 0, sizeof f);
    f.t = 8;
    if (op >= 0x40 && op < 0x80) {
        f = ED[op - 0x40];
    } else if ((op & 0xE4u) == 0xA0u) {
        f.op = BLOCK[(op >> 3) & 3u][op & 3u];
        f.t = 16;
        f.t2 = (op & 0x10u) ? 21 : 0;
        f.valid = true;
    }
    if (!f.valid) {
        f.op = Z80ISA_DB;
        f.arg[0].kind = Z80ISA_ARG_IMM8;
        f.arg[0].value = 0xED;
        f.arg[1].kind = Z80ISA_ARG_IMM8;
        f.arg[1].value = (int32_t)op;
        f.t2 = 0;
    }
    if (f.arg[0].kind == Z80ISA_ARG_IND_IMM || f.arg[1].kind == Z80ISA_ARG_IND_IMM) {
        if (avail < at + 4) {
            return too_short(out);
        }
        f.arg[f.arg[0].kind == Z80ISA_ARG_IND_IMM ? 0 : 1].value =
            (int32_t)word_at(code, at + 2);
        out->imm_at = (uint8_t)length;
        length += 2;
    }
    finish(out, &f, length, f.t + extra, f.t2 ? f.t2 + extra : 0);
    return out->length;
}

/* The bytes after the opcode: n, nn or rel. Returns false if they are missing. */
static bool read_operands(Form *f, const uint8_t *code, size_t avail, size_t *length,
                          uint16_t address, Z80IsaInsn *out)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        Z80IsaArg *a = &f->arg[i];
        switch (a->kind) {
        case Z80ISA_ARG_IMM8:
        case Z80ISA_ARG_PORT_IMM:
        case Z80ISA_ARG_REL:
            if (avail < *length + 1) {
                return false;
            }
            out->imm_at = (uint8_t)*length;
            a->value = code[*length];
            (*length)++;
            if (a->kind == Z80ISA_ARG_REL) {
                a->value = (uint16_t)(address + *length + (int8_t)code[*length - 1]);
            }
            break;
        case Z80ISA_ARG_IMM16:
        case Z80ISA_ARG_IND_IMM:
            if (avail < *length + 2) {
                return false;
            }
            out->imm_at = (uint8_t)*length;
            a->value = (int32_t)word_at(code, *length);
            *length += 2;
            break;
        default:
            break;
        }
    }
    return true;
}

static void set_target(Z80IsaInsn *out)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        const Z80IsaArg *a = &out->arg[i];
        bool jumps = out->flow == Z80ISA_FLOW_JUMP || out->flow == Z80ISA_FLOW_CALL;
        if (a->kind == Z80ISA_ARG_REL || a->kind == Z80ISA_ARG_VECTOR ||
            (jumps && a->kind == Z80ISA_ARG_IMM16)) {
            out->has_target = true;
            out->target = (uint16_t)a->value;
        }
    }
}

size_t z80isa_decode(const uint8_t *code, size_t avail, uint16_t address, Z80IsaInsn *out)
{
    size_t at = 0, length;
    Z80IsaReg index = Z80ISA_REG_NONE;
    unsigned op, extra = 0;
    Form f;

    memset(out, 0, sizeof *out);
    /* Prefixes: each DD/FD before another prefix costs 4 T-states. */
    while (at < avail && (code[at] == 0xDD || code[at] == 0xFD)) {
        index = code[at] == 0xDD ? Z80ISA_REG_IX : Z80ISA_REG_IY;
        at++;
        extra += 4;
    }
    if (at >= avail) {
        return too_short(out);
    }
    op = code[at];
    if (op == 0xED) {
        return decode_ed(code, avail, at, extra, out);
    }
    if (op == 0xCB) {
        return decode_cb(code, avail, at, index, extra, out);
    }
    f = (op >= 0x40 && op < 0xC0) ? regular_form(op) : MAIN[op];
    length = at + 1;
    if (index && apply_index(&f, index)) {
        unsigned slot = f.arg[0].kind == Z80ISA_ARG_INDEX ? 0 : 1;
        if (avail < length + 1) {
            return too_short(out);
        }
        out->disp_at = (uint8_t)length;
        f.arg[slot].value = (int8_t)code[length];
        length++;
        extra += op == 0x36 ? 5 : 8;
    }
    if (!read_operands(&f, code, avail, &length, address, out)) {
        return too_short(out);
    }
    finish(out, &f, length, f.t + extra, f.t2 ? f.t2 + extra : 0);
    set_target(out);
    return length;
}
