/*
 * w65816isa/w65816isa.c - The 65816's opcodes, their decoding and their text in ca65's
 * syntax (see w65816isa.h).
 */
#include "w65816isa/w65816isa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

typedef struct OpInfo {
    const char *name;
    uint8_t     flow;    /* W65816IsaFlow */
    uint8_t     flags;   /* the flags it may change */
} OpInfo;

/* P's flags, for the tables. */
#define PN  W65816ISA_FLAG_N
#define PV  W65816ISA_FLAG_V
#define PM  W65816ISA_FLAG_M
#define PX  W65816ISA_FLAG_X
#define PD  W65816ISA_FLAG_D
#define PI  W65816ISA_FLAG_I
#define PZ  W65816ISA_FLAG_Z
#define PC  W65816ISA_FLAG_C
#define ALL 0xFFu

/* In W65816IsaOp's order. */
static const OpInfo OPS[W65816ISA_OP_COUNT] = {
    { "adc", W65816ISA_FLOW_NEXT, PN | PV | PZ | PC },
    { "and", W65816ISA_FLOW_NEXT, PN | PZ },
    { "asl", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "bcc", W65816ISA_FLOW_JUMP, 0 },
    { "bcs", W65816ISA_FLOW_JUMP, 0 },
    { "beq", W65816ISA_FLOW_JUMP, 0 },
    { "bit", W65816ISA_FLOW_NEXT, PN | PV | PZ },
    { "bmi", W65816ISA_FLOW_JUMP, 0 },
    { "bne", W65816ISA_FLOW_JUMP, 0 },
    { "bpl", W65816ISA_FLOW_JUMP, 0 },
    { "bra", W65816ISA_FLOW_JUMP, 0 },
    { "brk", W65816ISA_FLOW_CALL, PD | PI },
    { "brl", W65816ISA_FLOW_JUMP, 0 },
    { "bvc", W65816ISA_FLOW_JUMP, 0 },
    { "bvs", W65816ISA_FLOW_JUMP, 0 },
    { "clc", W65816ISA_FLOW_NEXT, PC },
    { "cld", W65816ISA_FLOW_NEXT, PD },
    { "cli", W65816ISA_FLOW_NEXT, PI },
    { "clv", W65816ISA_FLOW_NEXT, PV },
    { "cmp", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "cop", W65816ISA_FLOW_CALL, PD | PI },
    { "cpx", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "cpy", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "dec", W65816ISA_FLOW_NEXT, PN | PZ },
    { "dex", W65816ISA_FLOW_NEXT, PN | PZ },
    { "dey", W65816ISA_FLOW_NEXT, PN | PZ },
    { "eor", W65816ISA_FLOW_NEXT, PN | PZ },
    { "inc", W65816ISA_FLOW_NEXT, PN | PZ },
    { "inx", W65816ISA_FLOW_NEXT, PN | PZ },
    { "iny", W65816ISA_FLOW_NEXT, PN | PZ },
    { "jml", W65816ISA_FLOW_JUMP, 0 },
    { "jmp", W65816ISA_FLOW_JUMP, 0 },
    { "jsl", W65816ISA_FLOW_CALL, 0 },
    { "jsr", W65816ISA_FLOW_CALL, 0 },
    { "lda", W65816ISA_FLOW_NEXT, PN | PZ },
    { "ldx", W65816ISA_FLOW_NEXT, PN | PZ },
    { "ldy", W65816ISA_FLOW_NEXT, PN | PZ },
    { "lsr", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "mvn", W65816ISA_FLOW_NEXT, 0 },
    { "mvp", W65816ISA_FLOW_NEXT, 0 },
    { "nop", W65816ISA_FLOW_NEXT, 0 },
    { "ora", W65816ISA_FLOW_NEXT, PN | PZ },
    { "pea", W65816ISA_FLOW_NEXT, 0 },
    { "pei", W65816ISA_FLOW_NEXT, 0 },
    { "per", W65816ISA_FLOW_NEXT, 0 },
    { "pha", W65816ISA_FLOW_NEXT, 0 },
    { "phb", W65816ISA_FLOW_NEXT, 0 },
    { "phd", W65816ISA_FLOW_NEXT, 0 },
    { "phk", W65816ISA_FLOW_NEXT, 0 },
    { "php", W65816ISA_FLOW_NEXT, 0 },
    { "phx", W65816ISA_FLOW_NEXT, 0 },
    { "phy", W65816ISA_FLOW_NEXT, 0 },
    { "pla", W65816ISA_FLOW_NEXT, PN | PZ },
    { "plb", W65816ISA_FLOW_NEXT, PN | PZ },
    { "pld", W65816ISA_FLOW_NEXT, PN | PZ },
    { "plp", W65816ISA_FLOW_NEXT, ALL },
    { "plx", W65816ISA_FLOW_NEXT, PN | PZ },
    { "ply", W65816ISA_FLOW_NEXT, PN | PZ },
    { "rep", W65816ISA_FLOW_NEXT, ALL },
    { "rol", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "ror", W65816ISA_FLOW_NEXT, PN | PZ | PC },
    { "rti", W65816ISA_FLOW_RETURN, ALL },
    { "rtl", W65816ISA_FLOW_RETURN, 0 },
    { "rts", W65816ISA_FLOW_RETURN, 0 },
    { "sbc", W65816ISA_FLOW_NEXT, PN | PV | PZ | PC },
    { "sec", W65816ISA_FLOW_NEXT, PC },
    { "sed", W65816ISA_FLOW_NEXT, PD },
    { "sei", W65816ISA_FLOW_NEXT, PI },
    { "sep", W65816ISA_FLOW_NEXT, ALL },
    { "sta", W65816ISA_FLOW_NEXT, 0 },
    { "stp", W65816ISA_FLOW_HALT, 0 },
    { "stx", W65816ISA_FLOW_NEXT, 0 },
    { "sty", W65816ISA_FLOW_NEXT, 0 },
    { "stz", W65816ISA_FLOW_NEXT, 0 },
    { "tax", W65816ISA_FLOW_NEXT, PN | PZ },
    { "tay", W65816ISA_FLOW_NEXT, PN | PZ },
    { "tcd", W65816ISA_FLOW_NEXT, PN | PZ },
    { "tcs", W65816ISA_FLOW_NEXT, 0 },
    { "tdc", W65816ISA_FLOW_NEXT, PN | PZ },
    { "trb", W65816ISA_FLOW_NEXT, PZ },
    { "tsb", W65816ISA_FLOW_NEXT, PZ },
    { "tsc", W65816ISA_FLOW_NEXT, PN | PZ },
    { "tsx", W65816ISA_FLOW_NEXT, PN | PZ },
    { "txa", W65816ISA_FLOW_NEXT, PN | PZ },
    { "txs", W65816ISA_FLOW_NEXT, 0 },
    { "txy", W65816ISA_FLOW_NEXT, PN | PZ },
    { "tya", W65816ISA_FLOW_NEXT, PN | PZ },
    { "tyx", W65816ISA_FLOW_NEXT, PN | PZ },
    { "wai", W65816ISA_FLOW_NEXT, 0 },
    { "wdm", W65816ISA_FLOW_NEXT, 0 },
    { "xba", W65816ISA_FLOW_NEXT, PN | PZ },
    { "xce", W65816ISA_FLOW_NEXT, PM | PX | PC },
};

#undef PN
#undef PV
#undef PM
#undef PX
#undef PD
#undef PI
#undef PZ
#undef PC
#undef ALL

typedef struct Opcode {
    uint8_t  op, mode;
    uint8_t  cycles;   /* W65816IsaInsn::cycles */
    uint16_t adds;     /* W65816ISA_ADD_* */
} Opcode;

/* The cycles' additions, for the table. */
#define CM  W65816ISA_ADD_M
#define CM2 W65816ISA_ADD_M2
#define CX  W65816ISA_ADD_X
#define CD  W65816ISA_ADD_DL
#define CP  W65816ISA_ADD_PAGE
#define CN  W65816ISA_ADD_NATIVE
#define CT  W65816ISA_ADD_TAKEN
#define CE  W65816ISA_ADD_EMU_PAGE
#define CV  W65816ISA_ADD_MOVE

#define R(op, mode, cycles, adds) { W65816ISA_##op, W65816ISA_##mode, cycles, adds }

static const Opcode OPCODES[256] = {
    /* 00 */ R(BRK, IMM8, 7, CN), R(ORA, DPIX, 6, CM | CD), R(COP, IMM8, 7, CN), R(ORA, SR, 4, CM),
    /* 04 */ R(TSB, DP, 5, CM2 | CD), R(ORA, DP, 3, CM | CD), R(ASL, DP, 5, CM2 | CD),
    /* 07 */ R(ORA, DPIL, 6, CM | CD),
    /* 08 */ R(PHP, IMP, 3, 0), R(ORA, IMM_M, 2, CM), R(ASL, ACC, 2, 0), R(PHD, IMP, 4, 0),
    /* 0C */ R(TSB, ABS, 6, CM2), R(ORA, ABS, 4, CM), R(ASL, ABS, 6, CM2), R(ORA, LONG, 5, CM),
    /* 10 */ R(BPL, REL, 2, CT | CE), R(ORA, DPIY, 5, CM | CD | CP), R(ORA, DPI, 5, CM | CD),
    /* 13 */ R(ORA, SRIY, 7, CM),
    /* 14 */ R(TRB, DP, 5, CM2 | CD), R(ORA, DPX, 4, CM | CD), R(ASL, DPX, 6, CM2 | CD),
    /* 17 */ R(ORA, DPILY, 6, CM | CD),
    /* 18 */ R(CLC, IMP, 2, 0), R(ORA, ABY, 4, CM | CP), R(INC, ACC, 2, 0), R(TCS, IMP, 2, 0),
    /* 1C */ R(TRB, ABS, 6, CM2), R(ORA, ABX, 4, CM | CP), R(ASL, ABX, 7, CM2),
    /* 1F */ R(ORA, LONGX, 5, CM),
    /* 20 */ R(JSR, ABS, 6, 0), R(AND, DPIX, 6, CM | CD), R(JSL, LONG, 8, 0), R(AND, SR, 4, CM),
    /* 24 */ R(BIT, DP, 3, CM | CD), R(AND, DP, 3, CM | CD), R(ROL, DP, 5, CM2 | CD),
    /* 27 */ R(AND, DPIL, 6, CM | CD),
    /* 28 */ R(PLP, IMP, 4, 0), R(AND, IMM_M, 2, CM), R(ROL, ACC, 2, 0), R(PLD, IMP, 5, 0),
    /* 2C */ R(BIT, ABS, 4, CM), R(AND, ABS, 4, CM), R(ROL, ABS, 6, CM2), R(AND, LONG, 5, CM),
    /* 30 */ R(BMI, REL, 2, CT | CE), R(AND, DPIY, 5, CM | CD | CP), R(AND, DPI, 5, CM | CD),
    /* 33 */ R(AND, SRIY, 7, CM),
    /* 34 */ R(BIT, DPX, 4, CM | CD), R(AND, DPX, 4, CM | CD), R(ROL, DPX, 6, CM2 | CD),
    /* 37 */ R(AND, DPILY, 6, CM | CD),
    /* 38 */ R(SEC, IMP, 2, 0), R(AND, ABY, 4, CM | CP), R(DEC, ACC, 2, 0), R(TSC, IMP, 2, 0),
    /* 3C */ R(BIT, ABX, 4, CM | CP), R(AND, ABX, 4, CM | CP), R(ROL, ABX, 7, CM2),
    /* 3F */ R(AND, LONGX, 5, CM),
    /* 40 */ R(RTI, IMP, 6, CN), R(EOR, DPIX, 6, CM | CD), R(WDM, IMM8, 2, 0), R(EOR, SR, 4, CM),
    /* 44 */ R(MVP, MOVE, 7, CV), R(EOR, DP, 3, CM | CD), R(LSR, DP, 5, CM2 | CD),
    /* 47 */ R(EOR, DPIL, 6, CM | CD),
    /* 48 */ R(PHA, IMP, 3, CM), R(EOR, IMM_M, 2, CM), R(LSR, ACC, 2, 0), R(PHK, IMP, 3, 0),
    /* 4C */ R(JMP, ABS, 3, 0), R(EOR, ABS, 4, CM), R(LSR, ABS, 6, CM2), R(EOR, LONG, 5, CM),
    /* 50 */ R(BVC, REL, 2, CT | CE), R(EOR, DPIY, 5, CM | CD | CP), R(EOR, DPI, 5, CM | CD),
    /* 53 */ R(EOR, SRIY, 7, CM),
    /* 54 */ R(MVN, MOVE, 7, CV), R(EOR, DPX, 4, CM | CD), R(LSR, DPX, 6, CM2 | CD),
    /* 57 */ R(EOR, DPILY, 6, CM | CD),
    /* 58 */ R(CLI, IMP, 2, 0), R(EOR, ABY, 4, CM | CP), R(PHY, IMP, 3, CX), R(TCD, IMP, 2, 0),
    /* 5C */ R(JML, LONG, 4, 0), R(EOR, ABX, 4, CM | CP), R(LSR, ABX, 7, CM2), R(EOR, LONGX, 5, CM),
    /* 60 */ R(RTS, IMP, 6, 0), R(ADC, DPIX, 6, CM | CD), R(PER, RELL, 6, 0), R(ADC, SR, 4, CM),
    /* 64 */ R(STZ, DP, 3, CM | CD), R(ADC, DP, 3, CM | CD), R(ROR, DP, 5, CM2 | CD),
    /* 67 */ R(ADC, DPIL, 6, CM | CD),
    /* 68 */ R(PLA, IMP, 4, CM), R(ADC, IMM_M, 2, CM), R(ROR, ACC, 2, 0), R(RTL, IMP, 6, 0),
    /* 6C */ R(JMP, IND, 5, 0), R(ADC, ABS, 4, CM), R(ROR, ABS, 6, CM2), R(ADC, LONG, 5, CM),
    /* 70 */ R(BVS, REL, 2, CT | CE), R(ADC, DPIY, 5, CM | CD | CP), R(ADC, DPI, 5, CM | CD),
    /* 73 */ R(ADC, SRIY, 7, CM),
    /* 74 */ R(STZ, DPX, 4, CM | CD), R(ADC, DPX, 4, CM | CD), R(ROR, DPX, 6, CM2 | CD),
    /* 77 */ R(ADC, DPILY, 6, CM | CD),
    /* 78 */ R(SEI, IMP, 2, 0), R(ADC, ABY, 4, CM | CP), R(PLY, IMP, 4, CX), R(TDC, IMP, 2, 0),
    /* 7C */ R(JMP, INDX, 6, 0), R(ADC, ABX, 4, CM | CP), R(ROR, ABX, 7, CM2), R(ADC, LONGX, 5, CM),
    /* 80 */ R(BRA, REL, 3, CE), R(STA, DPIX, 6, CM | CD), R(BRL, RELL, 4, 0), R(STA, SR, 4, CM),
    /* 84 */ R(STY, DP, 3, CX | CD), R(STA, DP, 3, CM | CD), R(STX, DP, 3, CX | CD),
    /* 87 */ R(STA, DPIL, 6, CM | CD),
    /* 88 */ R(DEY, IMP, 2, 0), R(BIT, IMM_M, 2, CM), R(TXA, IMP, 2, 0), R(PHB, IMP, 3, 0),
    /* 8C */ R(STY, ABS, 4, CX), R(STA, ABS, 4, CM), R(STX, ABS, 4, CX), R(STA, LONG, 5, CM),
    /* 90 */ R(BCC, REL, 2, CT | CE), R(STA, DPIY, 6, CM | CD), R(STA, DPI, 5, CM | CD),
    /* 93 */ R(STA, SRIY, 7, CM),
    /* 94 */ R(STY, DPX, 4, CX | CD), R(STA, DPX, 4, CM | CD), R(STX, DPY, 4, CX | CD),
    /* 97 */ R(STA, DPILY, 6, CM | CD),
    /* 98 */ R(TYA, IMP, 2, 0), R(STA, ABY, 5, CM), R(TXS, IMP, 2, 0), R(TXY, IMP, 2, 0),
    /* 9C */ R(STZ, ABS, 4, CM), R(STA, ABX, 5, CM), R(STZ, ABX, 5, CM), R(STA, LONGX, 5, CM),
    /* A0 */ R(LDY, IMM_X, 2, CX), R(LDA, DPIX, 6, CM | CD), R(LDX, IMM_X, 2, CX),
    /* A3 */ R(LDA, SR, 4, CM),
    /* A4 */ R(LDY, DP, 3, CX | CD), R(LDA, DP, 3, CM | CD), R(LDX, DP, 3, CX | CD),
    /* A7 */ R(LDA, DPIL, 6, CM | CD),
    /* A8 */ R(TAY, IMP, 2, 0), R(LDA, IMM_M, 2, CM), R(TAX, IMP, 2, 0), R(PLB, IMP, 4, 0),
    /* AC */ R(LDY, ABS, 4, CX), R(LDA, ABS, 4, CM), R(LDX, ABS, 4, CX), R(LDA, LONG, 5, CM),
    /* B0 */ R(BCS, REL, 2, CT | CE), R(LDA, DPIY, 5, CM | CD | CP), R(LDA, DPI, 5, CM | CD),
    /* B3 */ R(LDA, SRIY, 7, CM),
    /* B4 */ R(LDY, DPX, 4, CX | CD), R(LDA, DPX, 4, CM | CD), R(LDX, DPY, 4, CX | CD),
    /* B7 */ R(LDA, DPILY, 6, CM | CD),
    /* B8 */ R(CLV, IMP, 2, 0), R(LDA, ABY, 4, CM | CP), R(TSX, IMP, 2, 0), R(TYX, IMP, 2, 0),
    /* BC */ R(LDY, ABX, 4, CX | CP), R(LDA, ABX, 4, CM | CP), R(LDX, ABY, 4, CX | CP),
    /* BF */ R(LDA, LONGX, 5, CM),
    /* C0 */ R(CPY, IMM_X, 2, CX), R(CMP, DPIX, 6, CM | CD), R(REP, IMM8, 3, 0), R(CMP, SR, 4, CM),
    /* C4 */ R(CPY, DP, 3, CX | CD), R(CMP, DP, 3, CM | CD), R(DEC, DP, 5, CM2 | CD),
    /* C7 */ R(CMP, DPIL, 6, CM | CD),
    /* C8 */ R(INY, IMP, 2, 0), R(CMP, IMM_M, 2, CM), R(DEX, IMP, 2, 0), R(WAI, IMP, 3, 0),
    /* CC */ R(CPY, ABS, 4, CX), R(CMP, ABS, 4, CM), R(DEC, ABS, 6, CM2), R(CMP, LONG, 5, CM),
    /* D0 */ R(BNE, REL, 2, CT | CE), R(CMP, DPIY, 5, CM | CD | CP), R(CMP, DPI, 5, CM | CD),
    /* D3 */ R(CMP, SRIY, 7, CM),
    /* D4 */ R(PEI, DPI, 6, CD), R(CMP, DPX, 4, CM | CD), R(DEC, DPX, 6, CM2 | CD),
    /* D7 */ R(CMP, DPILY, 6, CM | CD),
    /* D8 */ R(CLD, IMP, 2, 0), R(CMP, ABY, 4, CM | CP), R(PHX, IMP, 3, CX), R(STP, IMP, 3, 0),
    /* DC */ R(JML, INDL, 6, 0), R(CMP, ABX, 4, CM | CP), R(DEC, ABX, 7, CM2), R(CMP, LONGX, 5, CM),
    /* E0 */ R(CPX, IMM_X, 2, CX), R(SBC, DPIX, 6, CM | CD), R(SEP, IMM8, 3, 0), R(SBC, SR, 4, CM),
    /* E4 */ R(CPX, DP, 3, CX | CD), R(SBC, DP, 3, CM | CD), R(INC, DP, 5, CM2 | CD),
    /* E7 */ R(SBC, DPIL, 6, CM | CD),
    /* E8 */ R(INX, IMP, 2, 0), R(SBC, IMM_M, 2, CM), R(NOP, IMP, 2, 0), R(XBA, IMP, 3, 0),
    /* EC */ R(CPX, ABS, 4, CX), R(SBC, ABS, 4, CM), R(INC, ABS, 6, CM2), R(SBC, LONG, 5, CM),
    /* F0 */ R(BEQ, REL, 2, CT | CE), R(SBC, DPIY, 5, CM | CD | CP), R(SBC, DPI, 5, CM | CD),
    /* F3 */ R(SBC, SRIY, 7, CM),
    /* F4 */ R(PEA, ABS, 5, 0), R(SBC, DPX, 4, CM | CD), R(INC, DPX, 6, CM2 | CD),
    /* F7 */ R(SBC, DPILY, 6, CM | CD),
    /* F8 */ R(SED, IMP, 2, 0), R(SBC, ABY, 4, CM | CP), R(PLX, IMP, 4, CX), R(XCE, IMP, 2, 0),
    /* FC */ R(JSR, INDX, 8, 0), R(SBC, ABX, 4, CM | CP), R(INC, ABX, 7, CM2), R(SBC, LONGX, 5, CM),
};

#undef R
#undef CM
#undef CM2
#undef CX
#undef CD
#undef CP
#undef CN
#undef CT
#undef CE
#undef CV

/* Each mode's operand: its size (an immediate's 8-bit size; IMM_M and IMM_X one more at 16
 * bits) and its text around the number, with the number's digits. In W65816IsaMode's
 * order. */
static const struct {
    uint8_t     size, digits;
    const char *before, *after;
} MODES[W65816ISA_MODE_COUNT] = {
    { 0, 0, "", "" },          /* IMP */
    { 0, 0, "a", "" },         /* ACC */
    { 1, 2, "#$", "" },        /* IMM_M */
    { 1, 2, "#$", "" },        /* IMM_X */
    { 1, 2, "#$", "" },        /* IMM8 */
    { 1, 2, "$", "" },         /* DP */
    { 1, 2, "$", ",x" },       /* DPX */
    { 1, 2, "$", ",y" },       /* DPY */
    { 1, 2, "($", ")" },       /* DPI */
    { 1, 2, "($", ",x)" },     /* DPIX */
    { 1, 2, "($", "),y" },     /* DPIY */
    { 1, 2, "[$", "]" },       /* DPIL */
    { 1, 2, "[$", "],y" },     /* DPILY */
    { 1, 2, "$", ",s" },       /* SR */
    { 1, 2, "($", ",s),y" },   /* SRIY */
    { 2, 4, "$", "" },         /* ABS */
    { 2, 4, "$", ",x" },       /* ABX */
    { 2, 4, "$", ",y" },       /* ABY */
    { 3, 6, "$", "" },         /* LONG */
    { 3, 6, "$", ",x" },       /* LONGX */
    { 2, 4, "($", ")" },       /* IND */
    { 2, 4, "($", ",x)" },     /* INDX */
    { 2, 4, "[$", "]" },       /* INDL */
    { 1, 4, "$", "" },         /* REL: the target */
    { 2, 4, "$", "" },         /* RELL: the target */
    { 2, 2, "", "" },          /* MOVE: two banks */
};

/* ---- Decoding --------------------------------------------------------------------------- */

unsigned w65816isa_mode_operand_size(W65816IsaMode mode, unsigned widths)
{
    unsigned size = MODES[mode].size;
    if ((mode == W65816ISA_IMM_M && !(widths & W65816ISA_M8)) ||
        (mode == W65816ISA_IMM_X && !(widths & W65816ISA_X8))) {
        size++;
    }
    return size;
}

size_t w65816isa_decode(const uint8_t *code, size_t avail, uint32_t address, unsigned widths,
                        W65816IsaInsn *out)
{
    const Opcode *o;
    uint32_t bank = address & 0xFF0000u, value = 0;
    size_t length, i;
    memset(out, 0, sizeof *out);
    if (avail == 0) {
        return 0;
    }
    o = &OPCODES[code[0]];
    length = 1u + w65816isa_mode_operand_size((W65816IsaMode)o->mode, widths);
    if (avail < length) {
        return 0;
    }
    for (i = length - 1u; i >= 1u; i--) {
        value = value << 8 | code[i];
    }
    out->op = o->op;
    out->mode = o->mode;
    out->length = (uint8_t)length;
    out->flow = OPS[o->op].flow;
    out->cycles = o->cycles;
    out->cycle_adds = o->adds;
    /* BIT's immediate has no memory's bits 7 and 6 to copy: it changes Z only */
    out->flags = o->op == W65816ISA_BIT && o->mode == W65816ISA_IMM_M ? W65816ISA_FLAG_Z
                                                                      : OPS[o->op].flags;
    switch (o->mode) {
    case W65816ISA_REL:
        value = (address + 2u + (uint32_t)(int32_t)(int8_t)value) & 0xFFFFu;
        break;
    case W65816ISA_RELL:
        value = (address + 3u + value) & 0xFFFFu;
        break;
    default:
        break;
    }
    out->value = value;
    if (o->mode == W65816ISA_LONG && out->flow != W65816ISA_FLOW_NEXT) {   /* jml, jsl */
        out->has_target = true;
        out->target = value;
    } else if ((o->mode == W65816ISA_ABS || o->mode == W65816ISA_REL ||
                o->mode == W65816ISA_RELL) && out->flow != W65816ISA_FLOW_NEXT) {
        out->has_target = true;   /* jmp, jsr, a branch, brl: in the bank */
        out->target = bank | value;
    }
    return length;
}

/* ---- Encoding --------------------------------------------------------------------------- */

W65816IsaEncodeResult w65816isa_encode(const W65816IsaInsn *insn, uint32_t address,
                                       unsigned widths, uint8_t *out, size_t *length)
{
    unsigned code, size, i;
    uint32_t value = insn->value;
    for (code = 0; code < 256u; code++) {
        if (OPCODES[code].op == insn->op && OPCODES[code].mode == insn->mode) {
            break;
        }
    }
    if (code == 256u) {
        return W65816ISA_ENCODE_NO_FORM;
    }
    size = w65816isa_mode_operand_size((W65816IsaMode)insn->mode, widths);
    if (insn->mode == W65816ISA_REL || insn->mode == W65816ISA_RELL) {   /* the target's */
        uint32_t next = (address + 1u + size) & 0xFFFFu;
        int32_t offset = (int32_t)((value & 0xFFFFu) - next);
        if (insn->mode == W65816ISA_REL) {
            offset = offset > 0x7FFF ? offset - 0x10000 : offset < -0x8000 ? offset + 0x10000
                                                                            : offset;
            if (offset < -128 || offset > 127) {
                return W65816ISA_ENCODE_RANGE;
            }
        }
        value = (uint32_t)offset & (insn->mode == W65816ISA_REL ? 0xFFu : 0xFFFFu);
    } else if (size < 4u && value >> (8u * size) != 0) {
        return W65816ISA_ENCODE_RANGE;
    }
    out[0] = (uint8_t)code;
    for (i = 0; i < size; i++) {
        out[1u + i] = (uint8_t)(value >> (8u * i));
    }
    *length = 1u + size;
    return W65816ISA_ENCODE_OK;
}

/* ---- Text ------------------------------------------------------------------------------- */

const char *w65816isa_op_name(W65816IsaOp op)
{
    return OPS[op].name;
}

int w65816isa_op_by_name(const char *name, size_t length)
{
    int lo = 0, hi = W65816ISA_OP_COUNT - 1;
    char lower[4];
    size_t i;
    if (length != 3) {
        return -1;
    }
    for (i = 0; i < 3; i++) {
        lower[i] = (char)tolower((unsigned char)name[i]);
    }
    lower[3] = '\0';
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int cmp = strcmp(lower, OPS[mid].name);
        if (cmp == 0) {
            return mid;
        }
        if (cmp < 0) {
            hi = mid - 1;
        } else {
            lo = mid + 1;
        }
    }
    return -1;
}

void w65816isa_format(const W65816IsaInsn *insn, char *out, size_t size)
{
    const char *name = OPS[insn->op].name;
    unsigned digits = MODES[insn->mode].digits;
    if (insn->length == 0) {
        snprintf(out, size, "??");
    } else if (insn->mode == W65816ISA_IMP) {
        snprintf(out, size, "%s", name);
    } else if (insn->mode == W65816ISA_ACC) {
        snprintf(out, size, "%s a", name);
    } else if (insn->mode == W65816ISA_MOVE) {
        snprintf(out, size, "%s #$%02X,#$%02X", name, (unsigned)(insn->value >> 8),
                 (unsigned)(insn->value & 0xFFu));
    } else {
        if (insn->mode == W65816ISA_IMM_M || insn->mode == W65816ISA_IMM_X) {
            digits = insn->length == 3 ? 4u : 2u;
        }
        snprintf(out, size, "%s %s%0*X%s", name, MODES[insn->mode].before, (int)digits,
                 (unsigned)insn->value, MODES[insn->mode].after);
    }
}
