/*
 * spc700isa/spc700isa.c - The SPC700's opcodes, their decoding, encoding and text in Sony's
 * syntax (see spc700isa.h).
 */
#include "spc700isa/spc700isa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

typedef struct OpInfo {
    const char *name;
    uint8_t     flow;   /* Spc700IsaFlow */
} OpInfo;

#define NEXT   SPC700ISA_FLOW_NEXT
#define JUMP   SPC700ISA_FLOW_JUMP
#define CALL   SPC700ISA_FLOW_CALL
#define RETURN SPC700ISA_FLOW_RETURN
#define HALT   SPC700ISA_FLOW_HALT

/* In Spc700IsaOp's order. */
static const OpInfo OPS[SPC700ISA_OP_COUNT] = {
    { "adc", NEXT },    { "addw", NEXT },  { "and", NEXT },   { "and1", NEXT },
    { "asl", NEXT },    { "bbc", JUMP },   { "bbs", JUMP },   { "bcc", JUMP },
    { "bcs", JUMP },    { "beq", JUMP },   { "bmi", JUMP },   { "bne", JUMP },
    { "bpl", JUMP },    { "bra", JUMP },   { "brk", CALL },   { "bvc", JUMP },
    { "bvs", JUMP },    { "call", CALL },  { "cbne", JUMP },  { "clr1", NEXT },
    { "clrc", NEXT },   { "clrp", NEXT },  { "clrv", NEXT },  { "cmp", NEXT },
    { "cmpw", NEXT },   { "daa", NEXT },   { "das", NEXT },   { "dbnz", JUMP },
    { "dec", NEXT },    { "decw", NEXT },  { "di", NEXT },    { "div", NEXT },
    { "ei", NEXT },     { "eor", NEXT },   { "eor1", NEXT },  { "inc", NEXT },
    { "incw", NEXT },   { "jmp", JUMP },   { "lsr", NEXT },   { "mov", NEXT },
    { "mov1", NEXT },   { "movw", NEXT },  { "mul", NEXT },   { "nop", NEXT },
    { "not1", NEXT },   { "notc", NEXT },  { "or", NEXT },    { "or1", NEXT },
    { "pcall", CALL },  { "pop", NEXT },   { "push", NEXT },  { "ret", RETURN },
    { "reti", RETURN }, { "rol", NEXT },   { "ror", NEXT },   { "sbc", NEXT },
    { "set1", NEXT },   { "setc", NEXT },  { "setp", NEXT },  { "sleep", HALT },
    { "stop", HALT },   { "subw", NEXT },  { "tcall", CALL }, { "tclr1", NEXT },
    { "tset1", NEXT },  { "xcn", NEXT },
};

#undef NEXT
#undef JUMP
#undef CALL
#undef RETURN
#undef HALT

typedef struct Opcode {
    uint8_t op, a1, a2;
    uint8_t cycles, taken;
} Opcode;

/* The operands' kinds and the operations, for the table. */
#define __  SPC700ISA_NONE
#define rA  SPC700ISA_A
#define rX  SPC700ISA_X
#define rY  SPC700ISA_Y
#define YA  SPC700ISA_YA
#define SP  SPC700ISA_SP
#define PSW SPC700ISA_PSW
#define CY  SPC700ISA_C
#define IX  SPC700ISA_IX
#define IXP SPC700ISA_IXP
#define IY  SPC700ISA_IY
#define IM  SPC700ISA_IMM
#define D   SPC700ISA_DP
#define DX  SPC700ISA_DPX
#define DY  SPC700ISA_DPY
#define AB  SPC700ISA_ABS
#define AX  SPC700ISA_ABSX
#define AY  SPC700ISA_ABSY
#define DXI SPC700ISA_DPXI
#define DIY SPC700ISA_DPIY
#define AXI SPC700ISA_ABSXI
#define R   SPC700ISA_REL
#define DB  SPC700ISA_DPBIT
#define MB  SPC700ISA_MBIT
#define NMB SPC700ISA_NMBIT
#define UP  SPC700ISA_UPAGE
#define TC  SPC700ISA_TN
#define O(name, a1, a2, cycles) { SPC700ISA_##name, a1, a2, cycles, 0 }
#define B(name, a1, a2, cycles) { SPC700ISA_##name, a1, a2, cycles, 2 }   /* a branch */

/* Every opcode: its operation, its operands as written, its cycles (a branch's not taken, and
 * 2 more taken). DPBIT's bit is the opcode's bits 7-5, TN's n its bits 7-4. */
static const Opcode OPCODES[256] = {
    /* 0x */
    O(NOP, __, __, 2), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(OR, rA, D, 3), O(OR, rA, AB, 4), O(OR, rA, IX, 3), O(OR, rA, DXI, 6),
    O(OR, rA, IM, 2), O(OR, D, D, 6), O(OR1, CY, MB, 5), O(ASL, D, __, 4),
    O(ASL, AB, __, 5), O(PUSH, PSW, __, 4), O(TSET1, AB, __, 6), O(BRK, __, __, 8),
    /* 1x */
    B(BPL, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(OR, rA, DX, 4), O(OR, rA, AX, 5), O(OR, rA, AY, 5), O(OR, rA, DIY, 6),
    O(OR, D, IM, 5), O(OR, IX, IY, 5), O(DECW, D, __, 6), O(ASL, DX, __, 5),
    O(ASL, rA, __, 2), O(DEC, rX, __, 2), O(CMP, rX, AB, 4), O(JMP, AXI, __, 6),
    /* 2x */
    O(CLRP, __, __, 2), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(AND, rA, D, 3), O(AND, rA, AB, 4), O(AND, rA, IX, 3), O(AND, rA, DXI, 6),
    O(AND, rA, IM, 2), O(AND, D, D, 6), O(OR1, CY, NMB, 5), O(ROL, D, __, 4),
    O(ROL, AB, __, 5), O(PUSH, rA, __, 4), B(CBNE, D, R, 5), B(BRA, R, __, 2),
    /* 3x */
    B(BMI, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(AND, rA, DX, 4), O(AND, rA, AX, 5), O(AND, rA, AY, 5), O(AND, rA, DIY, 6),
    O(AND, D, IM, 5), O(AND, IX, IY, 5), O(INCW, D, __, 6), O(ROL, DX, __, 5),
    O(ROL, rA, __, 2), O(INC, rX, __, 2), O(CMP, rX, D, 3), O(CALL, AB, __, 8),
    /* 4x */
    O(SETP, __, __, 2), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(EOR, rA, D, 3), O(EOR, rA, AB, 4), O(EOR, rA, IX, 3), O(EOR, rA, DXI, 6),
    O(EOR, rA, IM, 2), O(EOR, D, D, 6), O(AND1, CY, MB, 4), O(LSR, D, __, 4),
    O(LSR, AB, __, 5), O(PUSH, rX, __, 4), O(TCLR1, AB, __, 6), O(PCALL, UP, __, 6),
    /* 5x */
    B(BVC, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(EOR, rA, DX, 4), O(EOR, rA, AX, 5), O(EOR, rA, AY, 5), O(EOR, rA, DIY, 6),
    O(EOR, D, IM, 5), O(EOR, IX, IY, 5), O(CMPW, YA, D, 4), O(LSR, DX, __, 5),
    O(LSR, rA, __, 2), O(MOV, rX, rA, 2), O(CMP, rY, AB, 4), O(JMP, AB, __, 3),
    /* 6x */
    O(CLRC, __, __, 2), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(CMP, rA, D, 3), O(CMP, rA, AB, 4), O(CMP, rA, IX, 3), O(CMP, rA, DXI, 6),
    O(CMP, rA, IM, 2), O(CMP, D, D, 6), O(AND1, CY, NMB, 4), O(ROR, D, __, 4),
    O(ROR, AB, __, 5), O(PUSH, rY, __, 4), B(DBNZ, D, R, 5), O(RET, __, __, 5),
    /* 7x */
    B(BVS, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(CMP, rA, DX, 4), O(CMP, rA, AX, 5), O(CMP, rA, AY, 5), O(CMP, rA, DIY, 6),
    O(CMP, D, IM, 5), O(CMP, IX, IY, 5), O(ADDW, YA, D, 5), O(ROR, DX, __, 5),
    O(ROR, rA, __, 2), O(MOV, rA, rX, 2), O(CMP, rY, D, 3), O(RETI, __, __, 6),
    /* 8x */
    O(SETC, __, __, 2), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(ADC, rA, D, 3), O(ADC, rA, AB, 4), O(ADC, rA, IX, 3), O(ADC, rA, DXI, 6),
    O(ADC, rA, IM, 2), O(ADC, D, D, 6), O(EOR1, CY, MB, 5), O(DEC, D, __, 4),
    O(DEC, AB, __, 5), O(MOV, rY, IM, 2), O(POP, PSW, __, 4), O(MOV, D, IM, 5),
    /* 9x */
    B(BCC, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(ADC, rA, DX, 4), O(ADC, rA, AX, 5), O(ADC, rA, AY, 5), O(ADC, rA, DIY, 6),
    O(ADC, D, IM, 5), O(ADC, IX, IY, 5), O(SUBW, YA, D, 5), O(DEC, DX, __, 5),
    O(DEC, rA, __, 2), O(MOV, rX, SP, 2), O(DIV, YA, rX, 12), O(XCN, rA, __, 5),
    /* Ax */
    O(EI, __, __, 3), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(SBC, rA, D, 3), O(SBC, rA, AB, 4), O(SBC, rA, IX, 3), O(SBC, rA, DXI, 6),
    O(SBC, rA, IM, 2), O(SBC, D, D, 6), O(MOV1, CY, MB, 4), O(INC, D, __, 4),
    O(INC, AB, __, 5), O(CMP, rY, IM, 2), O(POP, rA, __, 4), O(MOV, IXP, rA, 4),
    /* Bx */
    B(BCS, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(SBC, rA, DX, 4), O(SBC, rA, AX, 5), O(SBC, rA, AY, 5), O(SBC, rA, DIY, 6),
    O(SBC, D, IM, 5), O(SBC, IX, IY, 5), O(MOVW, YA, D, 5), O(INC, DX, __, 5),
    O(INC, rA, __, 2), O(MOV, SP, rX, 2), O(DAS, rA, __, 3), O(MOV, rA, IXP, 4),
    /* Cx */
    O(DI, __, __, 3), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(MOV, D, rA, 4), O(MOV, AB, rA, 5), O(MOV, IX, rA, 4), O(MOV, DXI, rA, 7),
    O(CMP, rX, IM, 2), O(MOV, AB, rX, 5), O(MOV1, MB, CY, 6), O(MOV, D, rY, 4),
    O(MOV, AB, rY, 5), O(MOV, rX, IM, 2), O(POP, rX, __, 4), O(MUL, YA, __, 9),
    /* Dx */
    B(BNE, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(MOV, DX, rA, 5), O(MOV, AX, rA, 6), O(MOV, AY, rA, 6), O(MOV, DIY, rA, 7),
    O(MOV, D, rX, 4), O(MOV, DY, rX, 5), O(MOVW, D, YA, 5), O(MOV, DX, rY, 5),
    O(DEC, rY, __, 2), O(MOV, rA, rY, 2), B(CBNE, DX, R, 6), O(DAA, rA, __, 3),
    /* Ex */
    O(CLRV, __, __, 2), O(TCALL, TC, __, 8), O(SET1, DB, __, 4), B(BBS, DB, R, 5),
    O(MOV, rA, D, 3), O(MOV, rA, AB, 4), O(MOV, rA, IX, 3), O(MOV, rA, DXI, 6),
    O(MOV, rA, IM, 2), O(MOV, rX, AB, 4), O(NOT1, MB, __, 5), O(MOV, rY, D, 3),
    O(MOV, rY, AB, 4), O(NOTC, __, __, 3), O(POP, rY, __, 4), O(SLEEP, __, __, 3),
    /* Fx */
    B(BEQ, R, __, 2), O(TCALL, TC, __, 8), O(CLR1, DB, __, 4), B(BBC, DB, R, 5),
    O(MOV, rA, DX, 4), O(MOV, rA, AX, 5), O(MOV, rA, AY, 5), O(MOV, rA, DIY, 6),
    O(MOV, rX, D, 3), O(MOV, rX, DY, 4), O(MOV, D, D, 5), O(MOV, rY, DX, 4),
    O(INC, rY, __, 2), O(MOV, rY, rA, 2), B(DBNZ, rY, R, 4), O(STOP, __, __, 3),
};

#undef __
#undef rA
#undef rX
#undef rY
#undef YA
#undef SP
#undef PSW
#undef CY
#undef IX
#undef IXP
#undef IY
#undef IM
#undef D
#undef DX
#undef DY
#undef AB
#undef AX
#undef AY
#undef DXI
#undef DIY
#undef AXI
#undef R
#undef DB
#undef MB
#undef NMB
#undef UP
#undef TC
#undef O
#undef B

/* Each kind's bytes and text: before its value, after it ("%" where the value goes: "" for
 * none). */
static const struct {
    uint8_t     bytes;
    const char *text;
} ARGS[SPC700ISA_ARG_COUNT] = {
    { 0, "" },        { 0, "a" },        { 0, "x" },       { 0, "y" },     { 0, "ya" },
    { 0, "sp" },      { 0, "psw" },      { 0, "c" },       { 0, "(x)" },   { 0, "(x)+" },
    { 0, "(y)" },     { 1, "#%" },       { 1, "%" },       { 1, "%+x" },   { 1, "%+y" },
    { 2, "!%" },      { 2, "!%+x" },     { 2, "!%+y" },    { 1, "[%+x]" }, { 1, "[%]+y" },
    { 2, "[!%+x]" },  { 1, "%" },        { 1, "%" },       { 2, "%" },     { 2, "/%" },
    { 1, "%" },       { 0, "%" },
};

unsigned spc700isa_arg_bytes(Spc700IsaArg arg)
{
    return arg < SPC700ISA_ARG_COUNT ? ARGS[arg].bytes : 0u;
}

const char *spc700isa_op_name(Spc700IsaOp op)
{
    return op < SPC700ISA_OP_COUNT ? OPS[op].name : "??";
}

int spc700isa_op_by_name(const char *name, size_t length)
{
    for (int i = 0; i < SPC700ISA_OP_COUNT; i++) {
        size_t k;
        for (k = 0; k < length && OPS[i].name[k] &&
                    tolower((unsigned char)name[k]) == OPS[i].name[k];
             k++) {
        }
        if (k == length && !OPS[i].name[k]) {
            return i;
        }
    }
    return -1;
}

/* Whether the operands' bytes come in the other order: two of them with bytes, the second no
 * branch's ("mov d,#i": the byte, then d; "mov dd,ds": ds, then dd). */
static bool swapped(const Opcode *o)
{
    return ARGS[o->a1].bytes && ARGS[o->a2].bytes && o->a2 != SPC700ISA_REL;
}

size_t spc700isa_decode(const uint8_t *code, size_t avail, uint16_t address,
                        Spc700IsaInsn *out)
{
    const Opcode *o;
    size_t at = 1;
    memset(out, 0, sizeof *out);
    if (avail == 0) {
        return 0;
    }
    o = &OPCODES[code[0]];
    out->op = o->op;
    out->arg[0] = o->a1;
    out->arg[1] = o->a2;
    out->length = (uint8_t)(1u + ARGS[o->a1].bytes + ARGS[o->a2].bytes);
    if (avail < out->length) {
        out->length = 0;
        return 0;
    }
    out->flow = OPS[o->op].flow;
    out->cycles = o->cycles;
    out->taken = o->taken;
    for (int k = 0; k < 2; k++) {
        int i = swapped(o) ? 1 - k : k;
        uint8_t arg = out->arg[i];
        uint16_t v = ARGS[arg].bytes == 2 ? (uint16_t)(code[at] | code[at + 1] << 8)
                   : ARGS[arg].bytes == 1 ? code[at]
                                          : 0u;
        at += ARGS[arg].bytes;
        if (arg == SPC700ISA_REL) {   /* (the offset from the instruction's end) */
            v = (uint16_t)(address + out->length + (int8_t)code[at - 1]);
            out->has_target = true, out->target = v;
        } else if (arg == SPC700ISA_DPBIT) {
            out->bit[i] = (uint8_t)(code[0] >> 5);
        } else if (arg == SPC700ISA_MBIT || arg == SPC700ISA_NMBIT) {
            out->bit[i] = (uint8_t)(v >> 13), v &= 0x1FFFu;
        } else if (arg == SPC700ISA_TN) {
            v = out->bit[i] = (uint8_t)(code[0] >> 4);
        }
        out->value[i] = v;
    }
    if ((o->op == SPC700ISA_JMP || o->op == SPC700ISA_CALL) && o->a1 == SPC700ISA_ABS) {
        out->has_target = true, out->target = out->value[0];
    } else if (o->op == SPC700ISA_PCALL) {
        out->has_target = true, out->target = (uint16_t)(0xFF00u | out->value[0]);
    }
    return out->length;
}

/* Whether operand i of `insn` fits; its bytes' value into *v. */
static bool fits(const Spc700IsaInsn *insn, int i, uint16_t address, int length, unsigned *v)
{
    uint16_t value = insn->value[i];
    switch (insn->arg[i]) {
    case SPC700ISA_REL: {
        int offset = (int)value - (int)(uint16_t)(address + length);
        offset = offset > 0x7FFF ? offset - 0x10000 : offset < -0x8000 ? offset + 0x10000 : offset;
        *v = (unsigned)offset & 0xFFu;
        return offset >= -128 && offset <= 127;
    }
    case SPC700ISA_MBIT:
    case SPC700ISA_NMBIT:
        *v = value | (unsigned)insn->bit[i] << 13;
        return value <= 0x1FFFu && insn->bit[i] <= 7;
    default:
        *v = value;
        return ARGS[insn->arg[i]].bytes != 1 || value <= 0xFFu;
    }
}

Spc700IsaEncodeResult spc700isa_encode(const Spc700IsaInsn *insn, uint16_t address,
                                       uint8_t *out, size_t *length)
{
    bool seen = false;   /* the operands' kinds, with another bit or n */
    for (unsigned code = 0; code < 256; code++) {
        const Opcode *o = &OPCODES[code];
        unsigned v[2] = { 0, 0 };
        size_t at = 1;
        int n;
        if (o->op != insn->op || o->a1 != insn->arg[0] || o->a2 != insn->arg[1]) {
            continue;
        }
        seen = true;
        if ((o->a1 == SPC700ISA_DPBIT && (code >> 5) != insn->bit[0]) ||
            (o->a1 == SPC700ISA_TN && (code >> 4) != insn->value[0])) {
            continue;
        }
        n = 1 + ARGS[o->a1].bytes + ARGS[o->a2].bytes;
        *length = (size_t)n;
        out[0] = (uint8_t)code;
        for (int k = 0; k < 2; k++) {
            int i = swapped(o) ? 1 - k : k;
            if (!fits(insn, i, address, n, &v[i])) {
                return SPC700ISA_ENCODE_RANGE;
            }
            if (ARGS[insn->arg[i]].bytes >= 1) {
                out[at++] = (uint8_t)v[i];
            }
            if (ARGS[insn->arg[i]].bytes == 2) {
                out[at++] = (uint8_t)(v[i] >> 8);
            }
        }
        return SPC700ISA_ENCODE_OK;
    }
    return seen ? SPC700ISA_ENCODE_RANGE : SPC700ISA_ENCODE_NO_FORM;
}

/* Operand i's text into out. */
static void arg_text(const Spc700IsaInsn *insn, int i, char *out, size_t size)
{
    uint8_t arg = insn->arg[i];
    const char *t = ARGS[arg].text, *mark = strchr(t, '%');
    char value[12];
    if (!mark) {
        snprintf(out, size, "%s", t);
        return;
    }
    if (arg == SPC700ISA_TN) {
        snprintf(value, sizeof value, "%u", (unsigned)insn->value[i]);
    } else if (arg == SPC700ISA_DPBIT || arg == SPC700ISA_MBIT || arg == SPC700ISA_NMBIT) {
        snprintf(value, sizeof value, arg == SPC700ISA_DPBIT ? "$%02x.%u" : "$%04x.%u",
                 (unsigned)insn->value[i], (unsigned)insn->bit[i]);
    } else {
        snprintf(value, sizeof value, ARGS[arg].bytes == 2 || arg == SPC700ISA_REL ? "$%04x"
                                                                                  : "$%02x",
                 (unsigned)insn->value[i]);
    }
    snprintf(out, size, "%.*s%s%s", (int)(mark - t), t, value, mark + 1);
}

void spc700isa_format(const Spc700IsaInsn *insn, char *out, size_t size)
{
    char a[16], b[16];
    if (insn->length == 0) {
        snprintf(out, size, "??");
        return;
    }
    arg_text(insn, 0, a, sizeof a);
    arg_text(insn, 1, b, sizeof b);
    snprintf(out, size, "%s%s%s%s%s", spc700isa_op_name((Spc700IsaOp)insn->op), *a ? " " : "",
             a, *b ? "," : "", b);
}
