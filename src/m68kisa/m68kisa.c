/*
 * m68kisa/m68kisa.c - The 68000's opcodes, their decoding and their text in Motorola's
 * syntax (see m68kisa.h).
 */
#include "m68kisa/m68kisa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---- Operations ------------------------------------------------------------------ */

typedef struct OpInfo {
    const char *name;
    uint8_t     flow;    /* M68kIsaFlow */
} OpInfo;

#define NEXT   M68KISA_FLOW_NEXT
#define JUMP   M68KISA_FLOW_JUMP
#define BRANCH M68KISA_FLOW_BRANCH
#define CALL   M68KISA_FLOW_CALL
#define RETURN M68KISA_FLOW_RETURN

/* In M68kIsaOp's order. */
static const OpInfo OPS[M68KISA_OP_COUNT] = {
    { "dc.w", M68KISA_FLOW_TRAP },
    { "abcd", NEXT },  { "add", NEXT },   { "adda", NEXT },  { "addi", NEXT },
    { "addq", NEXT },  { "addx", NEXT },  { "and", NEXT },   { "andi", NEXT },
    { "asl", NEXT },   { "asr", NEXT },   { "bcc", BRANCH }, { "bchg", NEXT },
    { "bclr", NEXT },  { "bra", JUMP },   { "bset", NEXT },  { "bsr", CALL },
    { "btst", NEXT },  { "chk", NEXT },   { "clr", NEXT },   { "cmp", NEXT },
    { "cmpa", NEXT },  { "cmpi", NEXT },  { "cmpm", NEXT },  { "dbcc", BRANCH },
    { "divs", NEXT },  { "divu", NEXT },  { "eor", NEXT },   { "eori", NEXT },
    { "exg", NEXT },   { "ext", NEXT },   { "illegal", M68KISA_FLOW_TRAP },
    { "jmp", JUMP },   { "jsr", CALL },   { "lea", NEXT },   { "link", NEXT },
    { "lsl", NEXT },   { "lsr", NEXT },   { "move", NEXT },  { "movea", NEXT },
    { "movem", NEXT }, { "movep", NEXT }, { "moveq", NEXT }, { "muls", NEXT },
    { "mulu", NEXT },  { "nbcd", NEXT },  { "neg", NEXT },   { "negx", NEXT },
    { "nop", NEXT },   { "not", NEXT },   { "or", NEXT },    { "ori", NEXT },
    { "pea", NEXT },   { "reset", NEXT }, { "rol", NEXT },   { "ror", NEXT },
    { "roxl", NEXT },  { "roxr", NEXT },  { "rte", RETURN }, { "rtr", RETURN },
    { "rts", RETURN }, { "sbcd", NEXT },  { "scc", NEXT },   { "stop", M68KISA_FLOW_STOP },
    { "sub", NEXT },   { "suba", NEXT },  { "subi", NEXT },  { "subq", NEXT },
    { "subx", NEXT },  { "swap", NEXT },  { "tas", NEXT },   { "trap", CALL },
    { "trapv", NEXT }, { "tst", NEXT },   { "unlk", NEXT },
};

int m68kisa_op_by_name(const char *name, size_t length)
{
    int op;
    for (op = 1; op < M68KISA_OP_COUNT; op++) {
        const char *s = OPS[op].name;
        size_t i = 0;
        while (i < length && s[i] != '\0' &&
               tolower((unsigned char)name[i]) == (unsigned char)s[i]) {
            i++;
        }
        if (i == length && s[i] == '\0') {
            return op;
        }
    }
    return -1;
}

/* The conditions by their bits (Bcc's 0 and 1 are BRA and BSR, DBcc's 1 "dbra"). */
static const char CONDITIONS[16][3] = {
    "t", "f", "hi", "ls", "cc", "cs", "ne", "eq", "vc", "vs", "pl", "mi", "ge", "lt", "gt", "le"
};

const char *m68kisa_condition_name(unsigned cond)
{
    return CONDITIONS[cond & 15u];
}

const char *m68kisa_op_name(M68kIsaOp op)
{
    return (unsigned)op < M68KISA_OP_COUNT ? OPS[op].name : "";
}

/* ---- Opcodes ----------------------------------------------------------------------- */

/* The effective-address modes allowed: bit n for M68kIsaKind n (DN-IMM). */
#define EA_DN        (1u << M68KISA_DN)
#define EA_AN        (1u << M68KISA_AN)
#define EA_PI        (1u << M68KISA_PI)
#define EA_PD        (1u << M68KISA_PD)
#define EA_IMM       (1u << M68KISA_IMM)
#define EA_ALL       0x0FFFu
#define EA_DATA      (EA_ALL & ~EA_AN)
#define EA_MEM       (EA_DATA & ~EA_DN)
#define EA_CONTROL   0x07E4u   /* (An), d16(An), d8(An,Xn), abs, PC-relative */
#define EA_ALTERABLE 0x01FFu
#define EA_DATA_ALT  (EA_ALTERABLE & ~EA_AN)
#define EA_MEM_ALT   (EA_DATA_ALT & ~EA_DN)
#define EA_CTRL_ALT  (EA_CONTROL & EA_ALTERABLE)

/* A row's operands, in the order their extension words come (MOVEM's list first). */
enum {
    X_NONE,
    X_EA,       /* bits 5-0 */
    X_EA2,      /* MOVE's destination, bits 11-6 */
    X_DN9, X_AN9, X_PD9, X_PI9,   /* the register in bits 11-9 */
    X_DN0, X_AN0, X_PD0, X_PI0,   /* ... in bits 2-0 */
    X_DI0,      /* MOVEP's d16(An) */
    X_IMM,      /* an immediate of the size */
    X_QUICK,    /* ADDQ's and SUBQ's 1-8 in bits 11-9 */
    X_MOVEQ,    /* bits 7-0, signed */
    X_TRAP,     /* bits 3-0 */
    X_COUNT,    /* a shift's count: #1-8 in bits 11-9, or Dn by bit 5 */
    X_LINK,     /* a 16-bit signed immediate */
    X_BRANCH,   /* Bcc's: 8 bits, or the next word when 0 */
    X_DISP,     /* DBcc's: the next word */
    X_LIST,     /* MOVEM's mask */
    X_CCR, X_SR, X_USP
};

#define Z76 4u          /* the size in bits 7-6 (11: another instruction) */
#define SUF 1u          /* the size written */
#define B   M68KISA_SIZE_B
#define W   M68KISA_SIZE_W
#define L   M68KISA_SIZE_L
#define N   M68KISA_SIZE_NONE

typedef struct Row {
    uint16_t mask, match, ea, ea2;   /* ea, ea2: the modes allowed (0: no operand there) */
    uint8_t  op, size, a1, a2, flags;
} Row;

#define OP(name) M68KISA_##name

/* The first row that matches decodes; none: M68KISA_DC. The 68000's own: the encodings
 * of later CPUs are left out. */
static const Row ROWS[] = {
    /* 0000 */
    { 0xFFFF, 0x003C, 0, 0, OP(ORI), B, X_IMM, X_CCR, 0 },
    { 0xFFFF, 0x007C, 0, 0, OP(ORI), W, X_IMM, X_SR, 0 },
    { 0xFFFF, 0x023C, 0, 0, OP(ANDI), B, X_IMM, X_CCR, 0 },
    { 0xFFFF, 0x027C, 0, 0, OP(ANDI), W, X_IMM, X_SR, 0 },
    { 0xFFFF, 0x0A3C, 0, 0, OP(EORI), B, X_IMM, X_CCR, 0 },
    { 0xFFFF, 0x0A7C, 0, 0, OP(EORI), W, X_IMM, X_SR, 0 },
    { 0xFF00, 0x0000, EA_DATA_ALT, 0, OP(ORI), Z76, X_IMM, X_EA, SUF },
    { 0xFF00, 0x0200, EA_DATA_ALT, 0, OP(ANDI), Z76, X_IMM, X_EA, SUF },
    { 0xFF00, 0x0400, EA_DATA_ALT, 0, OP(SUBI), Z76, X_IMM, X_EA, SUF },
    { 0xFF00, 0x0600, EA_DATA_ALT, 0, OP(ADDI), Z76, X_IMM, X_EA, SUF },
    { 0xFF00, 0x0A00, EA_DATA_ALT, 0, OP(EORI), Z76, X_IMM, X_EA, SUF },
    { 0xFF00, 0x0C00, EA_DATA_ALT, 0, OP(CMPI), Z76, X_IMM, X_EA, SUF },
    { 0xF1F8, 0x0108, 0, 0, OP(MOVEP), W, X_DI0, X_DN9, SUF },
    { 0xF1F8, 0x0148, 0, 0, OP(MOVEP), L, X_DI0, X_DN9, SUF },
    { 0xF1F8, 0x0188, 0, 0, OP(MOVEP), W, X_DN9, X_DI0, SUF },
    { 0xF1F8, 0x01C8, 0, 0, OP(MOVEP), L, X_DN9, X_DI0, SUF },
    { 0xF1C0, 0x0100, EA_DATA, 0, OP(BTST), B, X_DN9, X_EA, 0 },
    { 0xF1C0, 0x0140, EA_DATA_ALT, 0, OP(BCHG), B, X_DN9, X_EA, 0 },
    { 0xF1C0, 0x0180, EA_DATA_ALT, 0, OP(BCLR), B, X_DN9, X_EA, 0 },
    { 0xF1C0, 0x01C0, EA_DATA_ALT, 0, OP(BSET), B, X_DN9, X_EA, 0 },
    { 0xFFC0, 0x0800, EA_DATA & ~EA_IMM, 0, OP(BTST), B, X_IMM, X_EA, 0 },
    { 0xFFC0, 0x0840, EA_DATA_ALT, 0, OP(BCHG), B, X_IMM, X_EA, 0 },
    { 0xFFC0, 0x0880, EA_DATA_ALT, 0, OP(BCLR), B, X_IMM, X_EA, 0 },
    { 0xFFC0, 0x08C0, EA_DATA_ALT, 0, OP(BSET), B, X_IMM, X_EA, 0 },
    /* 0001-0011 */
    { 0xF1C0, 0x2040, EA_ALL, 0, OP(MOVEA), L, X_EA, X_AN9, SUF },
    { 0xF1C0, 0x3040, EA_ALL, 0, OP(MOVEA), W, X_EA, X_AN9, SUF },
    { 0xF000, 0x1000, EA_DATA, EA_DATA_ALT, OP(MOVE), B, X_EA, X_EA2, SUF },
    { 0xF000, 0x2000, EA_ALL, EA_DATA_ALT, OP(MOVE), L, X_EA, X_EA2, SUF },
    { 0xF000, 0x3000, EA_ALL, EA_DATA_ALT, OP(MOVE), W, X_EA, X_EA2, SUF },
    /* 0100 */
    { 0xFF00, 0x4000, EA_DATA_ALT, 0, OP(NEGX), Z76, X_EA, X_NONE, SUF },
    { 0xFFC0, 0x40C0, EA_DATA_ALT, 0, OP(MOVE), W, X_SR, X_EA, SUF },
    { 0xF1C0, 0x4180, EA_DATA, 0, OP(CHK), W, X_EA, X_DN9, SUF },
    { 0xF1C0, 0x41C0, EA_CONTROL, 0, OP(LEA), L, X_EA, X_AN9, 0 },
    { 0xFF00, 0x4200, EA_DATA_ALT, 0, OP(CLR), Z76, X_EA, X_NONE, SUF },
    { 0xFF00, 0x4400, EA_DATA_ALT, 0, OP(NEG), Z76, X_EA, X_NONE, SUF },
    { 0xFFC0, 0x44C0, EA_DATA, 0, OP(MOVE), W, X_EA, X_CCR, SUF },
    { 0xFF00, 0x4600, EA_DATA_ALT, 0, OP(NOT), Z76, X_EA, X_NONE, SUF },
    { 0xFFC0, 0x46C0, EA_DATA, 0, OP(MOVE), W, X_EA, X_SR, SUF },
    { 0xFFC0, 0x4800, EA_DATA_ALT, 0, OP(NBCD), B, X_EA, X_NONE, 0 },
    { 0xFFF8, 0x4840, 0, 0, OP(SWAP), W, X_DN0, X_NONE, 0 },
    { 0xFFC0, 0x4840, EA_CONTROL, 0, OP(PEA), L, X_EA, X_NONE, 0 },
    { 0xFFF8, 0x4880, 0, 0, OP(EXT), W, X_DN0, X_NONE, SUF },
    { 0xFFF8, 0x48C0, 0, 0, OP(EXT), L, X_DN0, X_NONE, SUF },
    { 0xFFC0, 0x4880, EA_CTRL_ALT | EA_PD, 0, OP(MOVEM), W, X_LIST, X_EA, SUF },
    { 0xFFC0, 0x48C0, EA_CTRL_ALT | EA_PD, 0, OP(MOVEM), L, X_LIST, X_EA, SUF },
    { 0xFFFF, 0x4AFC, 0, 0, OP(ILLEGAL), N, X_NONE, X_NONE, 0 },
    { 0xFF00, 0x4A00, EA_DATA_ALT, 0, OP(TST), Z76, X_EA, X_NONE, SUF },
    { 0xFFC0, 0x4AC0, EA_DATA_ALT, 0, OP(TAS), B, X_EA, X_NONE, 0 },
    { 0xFFC0, 0x4C80, EA_CONTROL | EA_PI, 0, OP(MOVEM), W, X_EA, X_LIST, SUF },
    { 0xFFC0, 0x4CC0, EA_CONTROL | EA_PI, 0, OP(MOVEM), L, X_EA, X_LIST, SUF },
    { 0xFFF0, 0x4E40, 0, 0, OP(TRAP), N, X_TRAP, X_NONE, 0 },
    { 0xFFF8, 0x4E50, 0, 0, OP(LINK), N, X_AN0, X_LINK, 0 },
    { 0xFFF8, 0x4E58, 0, 0, OP(UNLK), N, X_AN0, X_NONE, 0 },
    { 0xFFF8, 0x4E60, 0, 0, OP(MOVE), L, X_AN0, X_USP, SUF },
    { 0xFFF8, 0x4E68, 0, 0, OP(MOVE), L, X_USP, X_AN0, SUF },
    { 0xFFFF, 0x4E70, 0, 0, OP(RESET), N, X_NONE, X_NONE, 0 },
    { 0xFFFF, 0x4E71, 0, 0, OP(NOP), N, X_NONE, X_NONE, 0 },
    { 0xFFFF, 0x4E72, 0, 0, OP(STOP), W, X_IMM, X_NONE, 0 },
    { 0xFFFF, 0x4E73, 0, 0, OP(RTE), N, X_NONE, X_NONE, 0 },
    { 0xFFFF, 0x4E75, 0, 0, OP(RTS), N, X_NONE, X_NONE, 0 },
    { 0xFFFF, 0x4E76, 0, 0, OP(TRAPV), N, X_NONE, X_NONE, 0 },
    { 0xFFFF, 0x4E77, 0, 0, OP(RTR), N, X_NONE, X_NONE, 0 },
    { 0xFFC0, 0x4E80, EA_CONTROL, 0, OP(JSR), N, X_EA, X_NONE, 0 },
    { 0xFFC0, 0x4EC0, EA_CONTROL, 0, OP(JMP), N, X_EA, X_NONE, 0 },
    /* 0101 */
    { 0xF0F8, 0x50C8, 0, 0, OP(DBCC), N, X_DN0, X_DISP, 0 },
    { 0xF0C0, 0x50C0, EA_DATA_ALT, 0, OP(SCC), B, X_EA, X_NONE, 0 },
    { 0xF100, 0x5000, EA_ALTERABLE, 0, OP(ADDQ), Z76, X_QUICK, X_EA, SUF },
    { 0xF100, 0x5100, EA_ALTERABLE, 0, OP(SUBQ), Z76, X_QUICK, X_EA, SUF },
    /* 0110, 0111 */
    { 0xFF00, 0x6000, 0, 0, OP(BRA), N, X_BRANCH, X_NONE, 0 },
    { 0xFF00, 0x6100, 0, 0, OP(BSR), N, X_BRANCH, X_NONE, 0 },
    { 0xF000, 0x6000, 0, 0, OP(BCC), N, X_BRANCH, X_NONE, 0 },
    { 0xF100, 0x7000, 0, 0, OP(MOVEQ), L, X_MOVEQ, X_DN9, 0 },
    /* 1000 */
    { 0xF1C0, 0x80C0, EA_DATA, 0, OP(DIVU), W, X_EA, X_DN9, SUF },
    { 0xF1C0, 0x81C0, EA_DATA, 0, OP(DIVS), W, X_EA, X_DN9, SUF },
    { 0xF1F8, 0x8100, 0, 0, OP(SBCD), B, X_DN0, X_DN9, 0 },
    { 0xF1F8, 0x8108, 0, 0, OP(SBCD), B, X_PD0, X_PD9, 0 },
    { 0xF100, 0x8000, EA_DATA, 0, OP(OR), Z76, X_EA, X_DN9, SUF },
    { 0xF100, 0x8100, EA_MEM_ALT, 0, OP(OR), Z76, X_DN9, X_EA, SUF },
    /* 1001 */
    { 0xF1C0, 0x90C0, EA_ALL, 0, OP(SUBA), W, X_EA, X_AN9, SUF },
    { 0xF1C0, 0x91C0, EA_ALL, 0, OP(SUBA), L, X_EA, X_AN9, SUF },
    { 0xF138, 0x9100, 0, 0, OP(SUBX), Z76, X_DN0, X_DN9, SUF },
    { 0xF138, 0x9108, 0, 0, OP(SUBX), Z76, X_PD0, X_PD9, SUF },
    { 0xF100, 0x9000, EA_ALL, 0, OP(SUB), Z76, X_EA, X_DN9, SUF },
    { 0xF100, 0x9100, EA_MEM_ALT, 0, OP(SUB), Z76, X_DN9, X_EA, SUF },
    /* 1011 */
    { 0xF1C0, 0xB0C0, EA_ALL, 0, OP(CMPA), W, X_EA, X_AN9, SUF },
    { 0xF1C0, 0xB1C0, EA_ALL, 0, OP(CMPA), L, X_EA, X_AN9, SUF },
    { 0xF138, 0xB108, 0, 0, OP(CMPM), Z76, X_PI0, X_PI9, SUF },
    { 0xF100, 0xB000, EA_ALL, 0, OP(CMP), Z76, X_EA, X_DN9, SUF },
    { 0xF100, 0xB100, EA_DATA_ALT, 0, OP(EOR), Z76, X_DN9, X_EA, SUF },
    /* 1100 */
    { 0xF1C0, 0xC0C0, EA_DATA, 0, OP(MULU), W, X_EA, X_DN9, SUF },
    { 0xF1C0, 0xC1C0, EA_DATA, 0, OP(MULS), W, X_EA, X_DN9, SUF },
    { 0xF1F8, 0xC100, 0, 0, OP(ABCD), B, X_DN0, X_DN9, 0 },
    { 0xF1F8, 0xC108, 0, 0, OP(ABCD), B, X_PD0, X_PD9, 0 },
    { 0xF1F8, 0xC140, 0, 0, OP(EXG), L, X_DN9, X_DN0, 0 },
    { 0xF1F8, 0xC148, 0, 0, OP(EXG), L, X_AN9, X_AN0, 0 },
    { 0xF1F8, 0xC188, 0, 0, OP(EXG), L, X_DN9, X_AN0, 0 },
    { 0xF100, 0xC000, EA_DATA, 0, OP(AND), Z76, X_EA, X_DN9, SUF },
    { 0xF100, 0xC100, EA_MEM_ALT, 0, OP(AND), Z76, X_DN9, X_EA, SUF },
    /* 1101 */
    { 0xF1C0, 0xD0C0, EA_ALL, 0, OP(ADDA), W, X_EA, X_AN9, SUF },
    { 0xF1C0, 0xD1C0, EA_ALL, 0, OP(ADDA), L, X_EA, X_AN9, SUF },
    { 0xF138, 0xD100, 0, 0, OP(ADDX), Z76, X_DN0, X_DN9, SUF },
    { 0xF138, 0xD108, 0, 0, OP(ADDX), Z76, X_PD0, X_PD9, SUF },
    { 0xF100, 0xD000, EA_ALL, 0, OP(ADD), Z76, X_EA, X_DN9, SUF },
    { 0xF100, 0xD100, EA_MEM_ALT, 0, OP(ADD), Z76, X_DN9, X_EA, SUF },
    /* 1110 */
    { 0xFFC0, 0xE0C0, EA_MEM_ALT, 0, OP(ASR), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE1C0, EA_MEM_ALT, 0, OP(ASL), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE2C0, EA_MEM_ALT, 0, OP(LSR), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE3C0, EA_MEM_ALT, 0, OP(LSL), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE4C0, EA_MEM_ALT, 0, OP(ROXR), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE5C0, EA_MEM_ALT, 0, OP(ROXL), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE6C0, EA_MEM_ALT, 0, OP(ROR), W, X_EA, X_NONE, SUF },
    { 0xFFC0, 0xE7C0, EA_MEM_ALT, 0, OP(ROL), W, X_EA, X_NONE, SUF },
    { 0xF118, 0xE000, 0, 0, OP(ASR), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE100, 0, 0, OP(ASL), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE008, 0, 0, OP(LSR), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE108, 0, 0, OP(LSL), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE010, 0, 0, OP(ROXR), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE110, 0, 0, OP(ROXL), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE018, 0, 0, OP(ROR), Z76, X_COUNT, X_DN0, SUF },
    { 0xF118, 0xE118, 0, 0, OP(ROL), Z76, X_COUNT, X_DN0, SUF },
};

/* An effective-address field (mode in bits 5-3, register in 2-0) as a kind (DN-IMM), or -1
 * for the modes the 68000 does not have. */
static int ea_kind(unsigned field)
{
    unsigned mode = (field >> 3) & 7u, reg = field & 7u;
    if (mode < 7u) {
        return (int)mode;
    }
    return reg <= 4u ? (int)(M68KISA_AW + reg) : -1;
}

/* MOVE's destination as an effective-address field. */
static unsigned move_destination(unsigned opcode)
{
    return ((opcode >> 3) & 0x38u) | ((opcode >> 9) & 7u);
}

/* ADDQ's, SUBQ's and a shift's 1-8 in bits 11-9. */
static int32_t quick(unsigned opcode)
{
    return (int32_t)(((opcode >> 9) - 1u) & 7u) + 1;
}

static bool ea_allowed(unsigned allowed, unsigned field)
{
    int kind = ea_kind(field);
    return allowed == 0 || (kind >= 0 && (allowed & (1u << kind)) != 0);
}

/* The row of `opcode` and its size, or NULL. */
static const Row *find_row(unsigned opcode, uint8_t *size)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(ROWS); i++) {
        const Row *r = &ROWS[i];
        unsigned allowed = r->ea;
        *size = r->size;
        if ((opcode & r->mask) != r->match) {
            continue;
        }
        if (r->size == Z76) {
            if (((opcode >> 6) & 3u) == 3u) {
                continue;
            }
            *size = (uint8_t)(M68KISA_SIZE_B + ((opcode >> 6) & 3u));
        }
        if (*size == M68KISA_SIZE_B) {
            allowed &= ~EA_AN;   /* no byte operation on an address register */
        }
        if (ea_allowed(allowed, opcode & 0x3Fu) &&
            ea_allowed(r->ea2, move_destination(opcode))) {
            return r;
        }
    }
    return NULL;
}

/* ---- Decoding -------------------------------------------------------------------- */

typedef struct Reader {
    const uint8_t *code;
    size_t         size;
    uint32_t       address;
    unsigned       at;   /* bytes read */
} Reader;

static unsigned next_word(Reader *r)
{
    unsigned hi = r->at < r->size ? r->code[r->at] : 0u;
    unsigned lo = r->at + 1u < r->size ? r->code[r->at + 1u] : 0u;
    r->at += 2u;
    return hi << 8 | lo;
}

static int32_t next_long(Reader *r)
{
    uint32_t hi = next_word(r);
    return (int32_t)(hi << 16 | next_word(r));
}

/* The address of the next word to read. */
static uint32_t here(const Reader *r)
{
    return (r->address + r->at) & 0xFFFFFFu;
}

/* A brief extension word: its index register and displacement. */
static void brief(Reader *r, M68kIsaOperand *o)
{
    unsigned ext = next_word(r);
    o->index = (uint8_t)((ext >> 12) & 0xFu);
    if (ext & 0x0800u) {
        o->index |= M68KISA_INDEX_LONG;
    }
    o->value = (int8_t)(ext & 0xFFu);
}

static int32_t immediate(Reader *r, uint8_t size)
{
    return size == M68KISA_SIZE_L ? next_long(r) :
           size == M68KISA_SIZE_W ? (int32_t)next_word(r) : (int32_t)(next_word(r) & 0xFFu);
}

static void effective(Reader *r, unsigned field, uint8_t size, M68kIsaOperand *o)
{
    uint32_t base;
    o->kind = (uint8_t)ea_kind(field);
    o->reg = (uint8_t)(field & 7u);
    switch (o->kind) {
    case M68KISA_DI:   o->value = (int16_t)next_word(r); break;
    case M68KISA_IX:   brief(r, o); break;
    case M68KISA_AW:   o->value = (int16_t)next_word(r); break;
    case M68KISA_AL:   o->value = next_long(r); break;
    case M68KISA_PCDI:
        base = here(r);
        o->value = (int32_t)((base + (uint32_t)(int16_t)next_word(r)) & 0xFFFFFFu);
        break;
    case M68KISA_PCIX:
        base = here(r);
        brief(r, o);
        o->value = (int32_t)((base + (uint32_t)o->value) & 0xFFFFFFu);
        break;
    case M68KISA_IMM:
        o->reg = size;
        o->value = immediate(r, size);
        break;
    default: break;
    }
}

static void reg_operand(M68kIsaOperand *o, uint8_t kind, unsigned reg)
{
    o->kind = kind;
    o->reg = (uint8_t)(reg & 7u);
}

/* An immediate written as `form` (M68KISA_SIZE_*: its width; NONE: a small number). */
static void imm_operand(M68kIsaOperand *o, uint8_t form, int32_t value)
{
    o->kind = M68KISA_IMM;
    o->reg = form;
    o->value = value;
}

/* MOVEM's mask in d0-d7, a0-a7 order (to -(An) it comes reversed). */
static int32_t list_of(unsigned mask, bool reversed)
{
    unsigned out = 0, i;
    if (!reversed) {
        return (int32_t)mask;
    }
    for (i = 0; i < 16u; i++) {
        if (mask & (1u << i)) {
            out |= 1u << (15u - i);
        }
    }
    return (int32_t)out;
}

static void operand(Reader *r, unsigned opcode, unsigned arg, M68kIsaInsn *in,
                    M68kIsaOperand *o)
{
    uint32_t start = here(r);
    switch (arg) {
    case X_EA:  effective(r, opcode & 0x3Fu, in->size, o); break;
    case X_EA2: effective(r, move_destination(opcode), in->size, o); break;
    case X_DN9: reg_operand(o, M68KISA_DN, opcode >> 9); break;
    case X_AN9: reg_operand(o, M68KISA_AN, opcode >> 9); break;
    case X_PD9: reg_operand(o, M68KISA_PD, opcode >> 9); break;
    case X_PI9: reg_operand(o, M68KISA_PI, opcode >> 9); break;
    case X_DN0: reg_operand(o, M68KISA_DN, opcode); break;
    case X_AN0: reg_operand(o, M68KISA_AN, opcode); break;
    case X_PD0: reg_operand(o, M68KISA_PD, opcode); break;
    case X_PI0: reg_operand(o, M68KISA_PI, opcode); break;
    case X_DI0:
        reg_operand(o, M68KISA_DI, opcode);
        o->value = (int16_t)next_word(r);
        break;
    case X_IMM:   imm_operand(o, in->size, immediate(r, in->size)); break;
    case X_QUICK: imm_operand(o, M68KISA_SIZE_NONE, quick(opcode)); break;
    case X_MOVEQ: imm_operand(o, M68KISA_SIZE_NONE, (int8_t)(opcode & 0xFFu)); break;
    case X_TRAP:  imm_operand(o, M68KISA_SIZE_NONE, (int32_t)(opcode & 0xFu)); break;
    case X_LINK:  imm_operand(o, M68KISA_SIZE_NONE, (int16_t)next_word(r)); break;
    case X_COUNT:
        if (opcode & 0x20u) {
            reg_operand(o, M68KISA_DN, opcode >> 9);
        } else {
            imm_operand(o, M68KISA_SIZE_NONE, quick(opcode));
        }
        break;
    case X_BRANCH:
        o->kind = M68KISA_TARGET;
        in->size = (opcode & 0xFFu) != 0 ? M68KISA_SIZE_B : M68KISA_SIZE_W;
        in->suffix = true;
        o->value = (opcode & 0xFFu) != 0 ? (int8_t)(opcode & 0xFFu) : (int16_t)next_word(r);
        o->value = (int32_t)((start + (uint32_t)o->value) & 0xFFFFFFu);
        break;
    case X_DISP:
        o->kind = M68KISA_TARGET;
        o->value = (int32_t)((start + (uint32_t)(int16_t)next_word(r)) & 0xFFFFFFu);
        break;
    case X_LIST:  o->kind = M68KISA_LIST; o->value = (int32_t)next_word(r); break;
    case X_CCR:   o->kind = M68KISA_CCR; break;
    case X_SR:    o->kind = M68KISA_SR; break;
    default:      o->kind = M68KISA_USP; break;
    }
}

/* A jump's or branch's fixed target: a TARGET operand, or JMP's and JSR's absolute or
 * PC-relative address. */
static void find_target(M68kIsaInsn *in)
{
    const M68kIsaOperand *o = &in->operands[0];
    if (in->flow != M68KISA_FLOW_JUMP && in->flow != M68KISA_FLOW_BRANCH &&
        in->flow != M68KISA_FLOW_CALL) {
        return;
    }
    if (in->op == M68KISA_DBCC) {
        o = &in->operands[1];
    }
    if (o->kind == M68KISA_TARGET || o->kind == M68KISA_AW || o->kind == M68KISA_AL ||
        o->kind == M68KISA_PCDI) {
        in->has_target = true;
        in->target = (uint32_t)o->value & 0xFFFFFFu;
    }
}

void m68kisa_decode(const uint8_t *code, size_t size, uint32_t address, M68kIsaInsn *out)
{
    Reader r;
    const Row *row;
    uint8_t row_size;
    unsigned opcode, i;
    memset(out, 0, sizeof *out);
    r.code = code;
    r.size = size < M68KISA_MAX_LENGTH ? size : M68KISA_MAX_LENGTH;
    r.address = address;
    r.at = 0;
    opcode = next_word(&r);
    out->address = address & 0xFFFFFFu;
    out->opcode = (uint16_t)opcode;
    row = find_row(opcode, &row_size);
    out->form = (uint8_t)(row != NULL ? row - ROWS : 0);
    if (row == NULL) {
        out->op = M68KISA_DC;
        out->flow = M68KISA_FLOW_TRAP;
        out->length = 2;
        out->operand_count = 1;
        imm_operand(&out->operands[0], M68KISA_SIZE_W, (int32_t)opcode);
        return;
    }
    out->op = row->op;
    out->size = row_size;
    out->suffix = (row->flags & SUF) != 0;
    out->flow = OPS[row->op].flow;
    out->cond = (uint8_t)((opcode >> 8) & 0xFu);
    out->operand_count = (uint8_t)((row->a1 != X_NONE) + (row->a2 != X_NONE));
    if (row->a2 == X_LIST) {   /* its mask comes before the effective address's words */
        operand(&r, opcode, X_LIST, out, &out->operands[1]);
    }
    for (i = 0; i < out->operand_count; i++) {
        unsigned arg = i == 0 ? row->a1 : row->a2;
        if (arg != X_LIST || i == 0) {
            operand(&r, opcode, arg, out, &out->operands[i]);
        }
    }
    if (out->op == M68KISA_MOVEM) {
        M68kIsaOperand *list = &out->operands[row->a1 == X_LIST ? 0 : 1];
        list->value = list_of((unsigned)list->value, out->operands[1].kind == M68KISA_PD);
    }
    out->length = (uint8_t)r.at;
    find_target(out);
}

/* ---- Cycles and flags ---------------------------------------------------------------- */

#define ANY 0xFFu

/* The cycles and flags of the rows of `op` whose operands are `a1` and `a2` (ANY: any). */
typedef struct Time {
    uint8_t     op, a1, a2, timing;
    uint8_t     reg[2], mem[2], an[2];   /* [0] .b and .w, [1] .l (M68kIsaTiming) */
    const char *flags;                   /* X N Z V C */
} Time;

#define T(name) M68KISA_TIME_##name

/* The first that matches a row is its. Checked against the core (test_m68k m68k_isa). */
static const Time TIMES[] = {
    { OP(ORI), X_IMM, X_CCR, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ORI), X_IMM, X_SR, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ANDI), X_IMM, X_CCR, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ANDI), X_IMM, X_SR, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(EORI), X_IMM, X_CCR, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(EORI), X_IMM, X_SR, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ORI), ANY, ANY, T(EA), { 8, 16 }, { 12, 20 }, { 0, 0 }, "-**00" },
    { OP(ANDI), ANY, ANY, T(EA), { 8, 16 }, { 12, 20 }, { 0, 0 }, "-**00" },
    { OP(EORI), ANY, ANY, T(EA), { 8, 16 }, { 12, 20 }, { 0, 0 }, "-**00" },
    { OP(SUBI), ANY, ANY, T(EA), { 8, 16 }, { 12, 20 }, { 0, 0 }, "*****" },
    { OP(ADDI), ANY, ANY, T(EA), { 8, 16 }, { 12, 20 }, { 0, 0 }, "*****" },
    { OP(CMPI), ANY, ANY, T(EA), { 8, 14 }, { 8, 12 }, { 0, 0 }, "-****" },
    { OP(MOVEP), ANY, ANY, T(FIXED), { 16, 24 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(BTST), X_DN9, ANY, T(EA), { 6, 6 }, { 4, 4 }, { 0, 0 }, "--*--" },
    { OP(BTST), X_IMM, ANY, T(EA), { 10, 10 }, { 8, 8 }, { 0, 0 }, "--*--" },
    { OP(BCHG), X_DN9, ANY, T(BIT), { 6, 6 }, { 8, 8 }, { 0, 0 }, "--*--" },
    { OP(BCHG), X_IMM, ANY, T(BIT), { 10, 10 }, { 12, 12 }, { 0, 0 }, "--*--" },
    { OP(BSET), X_DN9, ANY, T(BIT), { 6, 6 }, { 8, 8 }, { 0, 0 }, "--*--" },
    { OP(BSET), X_IMM, ANY, T(BIT), { 10, 10 }, { 12, 12 }, { 0, 0 }, "--*--" },
    { OP(BCLR), X_DN9, ANY, T(BIT), { 8, 8 }, { 8, 8 }, { 0, 0 }, "--*--" },
    { OP(BCLR), X_IMM, ANY, T(BIT), { 12, 12 }, { 12, 12 }, { 0, 0 }, "--*--" },
    { OP(MOVEA), ANY, ANY, T(EA), { 4, 4 }, { 4, 4 }, { 0, 0 }, "-----" },
    { OP(MOVE), X_EA, X_EA2, T(MOVE), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-**00" },
    { OP(MOVE), X_SR, X_EA, T(EA), { 6, 6 }, { 8, 8 }, { 0, 0 }, "-----" },
    { OP(MOVE), X_EA, X_CCR, T(EA), { 12, 12 }, { 12, 12 }, { 0, 0 }, "*****" },
    { OP(MOVE), X_EA, X_SR, T(EA), { 12, 12 }, { 12, 12 }, { 0, 0 }, "*****" },
    { OP(MOVE), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-----" },   /* USP */
    { OP(NEGX), ANY, ANY, T(EA), { 4, 6 }, { 8, 12 }, { 0, 0 }, "*****" },
    { OP(NEG), ANY, ANY, T(EA), { 4, 6 }, { 8, 12 }, { 0, 0 }, "*****" },
    { OP(CLR), ANY, ANY, T(EA), { 4, 6 }, { 8, 12 }, { 0, 0 }, "-0100" },
    { OP(NOT), ANY, ANY, T(EA), { 4, 6 }, { 8, 12 }, { 0, 0 }, "-**00" },
    { OP(CHK), ANY, ANY, T(EA), { 10, 10 }, { 10, 10 }, { 0, 0 }, "-*UUU" },
    { OP(LEA), ANY, ANY, T(LEA), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(PEA), ANY, ANY, T(LEA), { 12, 12 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(NBCD), ANY, ANY, T(EA), { 6, 6 }, { 8, 8 }, { 0, 0 }, "*U*U*" },
    { OP(SWAP), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-**00" },
    { OP(EXT), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-**00" },
    { OP(MOVEM), X_LIST, ANY, T(STOREM), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(MOVEM), ANY, ANY, T(LOADM), { 8, 8 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(ILLEGAL), ANY, ANY, T(FIXED), { 34, 34 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(TST), ANY, ANY, T(EA), { 4, 4 }, { 4, 4 }, { 0, 0 }, "-**00" },
    { OP(TAS), ANY, ANY, T(EA), { 4, 4 }, { 10, 10 }, { 0, 0 }, "-**00" },
    { OP(TRAP), ANY, ANY, T(FIXED), { 34, 34 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(LINK), ANY, ANY, T(FIXED), { 16, 16 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(UNLK), ANY, ANY, T(FIXED), { 12, 12 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(RESET), ANY, ANY, T(FIXED), { 132, 132 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(NOP), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(STOP), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(RTE), ANY, ANY, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(RTS), ANY, ANY, T(FIXED), { 16, 16 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(TRAPV), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(RTR), ANY, ANY, T(FIXED), { 20, 20 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(JSR), ANY, ANY, T(JUMP), { 16, 16 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(JMP), ANY, ANY, T(JUMP), { 8, 8 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(DBCC), ANY, ANY, T(DBCC), { 10, 10 }, { 12, 12 }, { 14, 14 }, "-----" },
    { OP(SCC), ANY, ANY, T(SCC), { 4, 4 }, { 8, 8 }, { 6, 6 }, "-----" },
    { OP(ADDQ), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 8, 6 }, "*****" },
    { OP(SUBQ), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 8, 6 }, "*****" },
    { OP(BRA), ANY, ANY, T(FIXED), { 10, 10 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(BSR), ANY, ANY, T(FIXED), { 18, 18 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(BCC), ANY, ANY, T(BRANCH), { 10, 10 }, { 8, 8 }, { 12, 12 }, "-----" },
    { OP(MOVEQ), ANY, ANY, T(FIXED), { 4, 4 }, { 0, 0 }, { 0, 0 }, "-**00" },
    { OP(DIVU), ANY, ANY, T(DIV), { 140, 140 }, { 140, 140 }, { 0, 0 }, "-***0" },
    { OP(DIVS), ANY, ANY, T(DIV), { 158, 158 }, { 158, 158 }, { 0, 0 }, "-***0" },
    { OP(SBCD), X_DN0, ANY, T(FIXED), { 6, 6 }, { 0, 0 }, { 0, 0 }, "*U*U*" },
    { OP(SBCD), ANY, ANY, T(FIXED), { 18, 18 }, { 0, 0 }, { 0, 0 }, "*U*U*" },
    { OP(ABCD), X_DN0, ANY, T(FIXED), { 6, 6 }, { 0, 0 }, { 0, 0 }, "*U*U*" },
    { OP(ABCD), ANY, ANY, T(FIXED), { 18, 18 }, { 0, 0 }, { 0, 0 }, "*U*U*" },
    { OP(OR), X_EA, ANY, T(EA), { 4, 8 }, { 4, 6 }, { 0, 0 }, "-**00" },
    { OP(OR), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 0, 0 }, "-**00" },
    { OP(AND), X_EA, ANY, T(EA), { 4, 8 }, { 4, 6 }, { 0, 0 }, "-**00" },
    { OP(AND), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 0, 0 }, "-**00" },
    { OP(EOR), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 0, 0 }, "-**00" },
    { OP(SUBA), ANY, ANY, T(EA), { 8, 8 }, { 8, 6 }, { 0, 0 }, "-----" },
    { OP(ADDA), ANY, ANY, T(EA), { 8, 8 }, { 8, 6 }, { 0, 0 }, "-----" },
    { OP(CMPA), ANY, ANY, T(EA), { 6, 6 }, { 6, 6 }, { 0, 0 }, "-****" },
    { OP(SUBX), X_DN0, ANY, T(FIXED), { 4, 8 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(SUBX), ANY, ANY, T(FIXED), { 18, 30 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ADDX), X_DN0, ANY, T(FIXED), { 4, 8 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ADDX), ANY, ANY, T(FIXED), { 18, 30 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(CMPM), ANY, ANY, T(FIXED), { 12, 20 }, { 0, 0 }, { 0, 0 }, "-****" },
    { OP(CMP), ANY, ANY, T(EA), { 4, 6 }, { 4, 6 }, { 0, 0 }, "-****" },
    { OP(SUB), X_EA, ANY, T(EA), { 4, 8 }, { 4, 6 }, { 0, 0 }, "*****" },
    { OP(SUB), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 0, 0 }, "*****" },
    { OP(ADD), X_EA, ANY, T(EA), { 4, 8 }, { 4, 6 }, { 0, 0 }, "*****" },
    { OP(ADD), ANY, ANY, T(EA), { 4, 8 }, { 8, 12 }, { 0, 0 }, "*****" },
    { OP(MULU), ANY, ANY, T(MUL), { 38, 38 }, { 38, 38 }, { 0, 0 }, "-**00" },
    { OP(MULS), ANY, ANY, T(MUL), { 38, 38 }, { 38, 38 }, { 0, 0 }, "-**00" },
    { OP(EXG), ANY, ANY, T(FIXED), { 6, 6 }, { 0, 0 }, { 0, 0 }, "-----" },
    { OP(ASR), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "*****" },
    { OP(ASL), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "*****" },
    { OP(LSR), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "***0*" },
    { OP(LSL), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "***0*" },
    { OP(ROXR), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "***0*" },
    { OP(ROXL), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "***0*" },
    { OP(ROR), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "-**0*" },
    { OP(ROL), X_EA, ANY, T(EA), { 8, 8 }, { 8, 8 }, { 0, 0 }, "-**0*" },
    { OP(ASR), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(ASL), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "*****" },
    { OP(LSR), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "***0*" },
    { OP(LSL), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "***0*" },
    { OP(ROXR), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "***0*" },
    { OP(ROXL), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "***0*" },
    { OP(ROR), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "-**0*" },
    { OP(ROL), ANY, ANY, T(SHIFT), { 6, 8 }, { 0, 0 }, { 0, 0 }, "-**0*" },
};

static const Time *time_of(const Row *r)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(TIMES); i++) {
        const Time *t = &TIMES[i];
        if (t->op == r->op && (t->a1 == ANY || t->a1 == r->a1) &&
            (t->a2 == ANY || t->a2 == r->a2)) {
            return t;
        }
    }
    return NULL;
}

/* An effective address's own cycles, by M68kIsaKind (DN-IMM): [0] .b and .w, [1] .l. */
static const uint8_t EA_CYCLES[2][12] = {
    { 0, 0, 4, 4, 6, 8, 10, 8, 12, 8, 10, 4 },
    { 0, 0, 8, 8, 10, 12, 14, 12, 16, 12, 14, 8 },
};
/* A destination's (MOVE's, MOVEM's): -(An) as (An). */
static const uint8_t TO_CYCLES[2][9] = {
    { 0, 0, 4, 4, 4, 8, 10, 8, 12 },
    { 0, 0, 8, 8, 8, 12, 14, 12, 16 },
};
/* JMP's and JSR's, LEA's and PEA's addresses, by kind from (An). */
static const uint8_t JUMP_CYCLES[10] = { 0, 0, 0, 0, 0, 2, 6, 2, 4, 2 };
static const uint8_t LEA_CYCLES[10] = { 0, 0, 0, 0, 0, 4, 8, 4, 8, 4 };

unsigned m68kisa_ea_cycles(unsigned kind, bool is_long)
{
    return kind < 12u ? EA_CYCLES[is_long][kind] : 0u;
}

/* What a run of an instruction is figured from. */
typedef struct Figure {
    const M68kIsaInsn *in;
    const M68kIsaRun  *run;
    const Time        *t;
    unsigned           l;      /* 1: a long */
    unsigned           kind;   /* the effective address's (M68KISA_DN when none) */
} Figure;

static unsigned kind_index(unsigned kind)
{
    return kind == M68KISA_PCIX ? 6u : kind == M68KISA_PCDI ? 5u : kind;   /* as d16, d8 */
}

static unsigned ea_rule(const Figure *f)
{
    switch (f->kind) {
    case M68KISA_DN:  return f->t->reg[f->l];
    case M68KISA_AN:  return f->t->an[f->l] != 0 ? f->t->an[f->l] : f->t->reg[f->l];
    case M68KISA_IMM: return f->t->reg[f->l] + EA_CYCLES[f->l][M68KISA_IMM];
    default:          return f->t->mem[f->l] + EA_CYCLES[f->l][f->kind];
    }
}

static unsigned fig_fixed(const Figure *f) { return f->t->reg[f->l]; }
static unsigned fig_ea(const Figure *f) { return ea_rule(f); }

static unsigned fig_move(const Figure *f)
{
    unsigned to = f->in->operands[1].kind;
    return f->t->reg[f->l] + EA_CYCLES[f->l][f->in->operands[0].kind] +
           (to < 9u ? TO_CYCLES[f->l][to] : 0u);
}

/* MOVEM's registers. */
static unsigned registers(const Figure *f)
{
    unsigned list = (unsigned)f->in->operands[f->in->operands[0].kind == M68KISA_LIST ? 0 : 1]
                        .value, n = 0;
    for (; list != 0; list &= list - 1u) {
        n++;
    }
    return n * (f->l ? 8u : 4u);
}

static unsigned fig_loadm(const Figure *f)
{
    return f->t->reg[f->l] + EA_CYCLES[0][f->kind] + registers(f);
}

static unsigned fig_storem(const Figure *f)
{
    return f->t->reg[f->l] + TO_CYCLES[0][f->kind] + registers(f);
}

static unsigned fig_jump(const Figure *f)
{
    return f->t->reg[f->l] + JUMP_CYCLES[kind_index(f->kind)];
}

static unsigned fig_lea(const Figure *f)
{
    return f->t->reg[f->l] + LEA_CYCLES[kind_index(f->kind)];
}

static unsigned fig_shift(const Figure *f)
{
    const M68kIsaOperand *count = &f->in->operands[0];
    unsigned n = count->kind == M68KISA_DN ? f->run->count : (unsigned)count->value;
    return f->t->reg[f->l] + 2u * n;
}

static unsigned fig_branch(const Figure *f)
{
    return f->run->cond ? f->t->reg[0]
                        : f->in->size == M68KISA_SIZE_B ? f->t->mem[0] : f->t->an[0];
}

static unsigned fig_dbcc(const Figure *f)
{
    return f->run->cond ? f->t->mem[0] : f->run->expired ? f->t->an[0] : f->t->reg[0];
}

static unsigned fig_scc(const Figure *f)
{
    if (f->kind == M68KISA_DN) {
        return f->run->cond ? f->t->an[0] : f->t->reg[0];
    }
    return f->t->mem[0] + EA_CYCLES[0][f->kind];
}

static unsigned fig_mul(const Figure *f)
{
    unsigned bits = f->in->op == M68KISA_MULS
                        ? ((unsigned)f->run->multiplier << 1 ^ f->run->multiplier) & 0xFFFFu
                        : f->run->multiplier, n = 0;
    for (; bits != 0; bits &= bits - 1u) {
        n++;
    }
    return f->t->reg[0] + 2u * n + EA_CYCLES[0][f->kind];
}

static unsigned fig_div(const Figure *f)
{
    return f->t->reg[0] + EA_CYCLES[0][f->kind];
}

static unsigned fig_bit(const Figure *f)
{
    return ea_rule(f) + (f->kind == M68KISA_DN && f->run->bit >= 16u ? 2u : 0u);
}

/* By M68kIsaTiming. */
static unsigned (*const FIGURES[])(const Figure *) = {
    fig_fixed, fig_ea, fig_move, fig_loadm, fig_storem, fig_jump, fig_lea, fig_shift,
    fig_branch, fig_dbcc, fig_scc, fig_mul, fig_div, fig_bit,
};

unsigned m68kisa_cycles(const M68kIsaInsn *insn, const M68kIsaRun *run)
{
    Figure f;
    const Row *r;
    unsigned i;
    if (insn->op == M68KISA_DC || insn->form >= CORE_ARRAY_COUNT(ROWS)) {
        return 0;
    }
    r = &ROWS[insn->form];
    f.in = insn;
    f.run = run;
    f.t = time_of(r);
    f.l = insn->size == M68KISA_SIZE_L;
    f.kind = M68KISA_DN;
    for (i = 0; i < insn->operand_count; i++) {   /* the operand of the effective address */
        unsigned arg = i == 0 ? r->a1 : r->a2;
        if (arg == X_EA) {
            f.kind = insn->operands[i].kind;
        }
    }
    return f.t != NULL ? FIGURES[f.t->timing](&f) : 0u;
}

/* ---- Forms ----------------------------------------------------------------------------- */

/* Each X_ operand as the help writes it. */
static const uint8_t ARGS[] = {
    M68KISA_ARG_NONE, M68KISA_ARG_EA, M68KISA_ARG_EA,
    M68KISA_ARG_DN, M68KISA_ARG_AN, M68KISA_ARG_PD, M68KISA_ARG_PI,
    M68KISA_ARG_DN, M68KISA_ARG_AN, M68KISA_ARG_PD, M68KISA_ARG_PI,
    M68KISA_ARG_DI, M68KISA_ARG_IMM, M68KISA_ARG_QUICK, M68KISA_ARG_MOVEQ, M68KISA_ARG_TRAP,
    M68KISA_ARG_COUNT, M68KISA_ARG_LINK, M68KISA_ARG_LABEL, M68KISA_ARG_LABEL,
    M68KISA_ARG_LIST, M68KISA_ARG_CCR, M68KISA_ARG_SR, M68KISA_ARG_USP,
};

size_t m68kisa_form_count(void)
{
    return CORE_ARRAY_COUNT(ROWS);
}

void m68kisa_form(size_t i, M68kIsaForm *out)
{
    const Row  *r = &ROWS[i < CORE_ARRAY_COUNT(ROWS) ? i : 0];
    const Time *t = time_of(r);
    memset(out, 0, sizeof *out);
    out->op = r->op;
    out->sizes = (uint8_t)(r->size == Z76 ? 0x0Eu : (r->flags & SUF) || r->op == M68KISA_BCC ||
                                                     r->op == M68KISA_BRA ||
                                                     r->op == M68KISA_BSR
                                                         ? (r->size == N ? 0x06u
                                                                         : 1u << r->size)
                                                         : 0u);
    out->args[0] = ARGS[r->a1];
    out->args[1] = ARGS[r->a2];
    out->modes[0] = r->a1 == X_EA ? r->ea : r->a1 == X_EA2 ? r->ea2 : 0;
    out->modes[1] = r->a2 == X_EA ? r->ea : r->a2 == X_EA2 ? r->ea2 : 0;
    out->opcode = r->match;
    out->mask = r->mask;
    if (t != NULL) {
        out->timing = t->timing;
        memcpy(out->reg, t->reg, 2);
        memcpy(out->mem, t->mem, 2);
        memcpy(out->an, t->an, 2);
        out->flags = t->flags;
    }
}

/* ---- Text ---------------------------------------------------------------------------- */

typedef struct Text {
    char  *out;
    size_t size, at;
} Text;

static void put(Text *t, const char *s)
{
    while (*s != '\0') {
        if (t->at + 1u < t->size) {
            t->out[t->at++] = *s;
        }
        s++;
    }
    if (t->size > 0) {
        t->out[t->at < t->size ? t->at : t->size - 1u] = '\0';
    }
}

static void putf_hex(Text *t, const char *format, uint32_t value)
{
    char buf[24];
    snprintf(buf, sizeof buf, format, (unsigned long)value);
    put(t, buf);
}

/* A signed number: below 10 in decimal (the same digits), else in hexadecimal. */
static void put_signed(Text *t, int32_t value)
{
    uint32_t magnitude = value < 0 ? (uint32_t)-(int64_t)value : (uint32_t)value;
    put(t, value < 0 ? "-" : "");
    putf_hex(t, magnitude < 10u ? "%lu" : "0x%lx", magnitude);
}

static void put_reg(Text *t, bool address, unsigned reg)
{
    char buf[4];
    if (address && reg == 7u) {
        put(t, "sp");
        return;
    }
    buf[0] = address ? 'a' : 'd';
    buf[1] = (char)('0' + reg);
    buf[2] = '\0';
    put(t, buf);
}

static void put_index(Text *t, unsigned index)
{
    put(t, ",");
    put_reg(t, (index & M68KISA_INDEX_A) != 0, index & 7u);
    put(t, (index & M68KISA_INDEX_LONG) ? ".l)" : ".w)");
}

/* MOVEM's registers: runs of a group joined, "d0-d3/d5/a0-a7". */
static void put_list(Text *t, unsigned mask)
{
    static const char NAMES[16][3] = {
        "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7",
        "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7"
    };
    unsigned i = 0;
    bool first = true;
    while (i < 16u) {
        unsigned end = i;
        if (!(mask & (1u << i))) {
            i++;
            continue;
        }
        while (end + 1u < 16u && (end + 1u) % 8u != 0 && (mask & (1u << (end + 1u)))) {
            end++;
        }
        put(t, first ? "" : "/");
        put(t, NAMES[i]);
        if (end != i) {
            put(t, "-");
            put(t, NAMES[end]);
        }
        first = false;
        i = end + 1u;
    }
}

static const char *const IMM_FORMATS[4] = { "", "#0x%02lx", "#0x%04lx", "#0x%08lx" };

static void put_operand(Text *t, const M68kIsaOperand *o)
{
    switch (o->kind) {
    case M68KISA_DN: put_reg(t, false, o->reg); break;
    case M68KISA_AN: put_reg(t, true, o->reg); break;
    case M68KISA_AI: put(t, "("); put_reg(t, true, o->reg); put(t, ")"); break;
    case M68KISA_PI: put(t, "("); put_reg(t, true, o->reg); put(t, ")+"); break;
    case M68KISA_PD: put(t, "-("); put_reg(t, true, o->reg); put(t, ")"); break;
    case M68KISA_DI:
        put_signed(t, o->value);
        put(t, "(");
        put_reg(t, true, o->reg);
        put(t, ")");
        break;
    case M68KISA_IX:
        put_signed(t, o->value);
        put(t, "(");
        put_reg(t, true, o->reg);
        put_index(t, o->index);
        break;
    case M68KISA_AW:
        putf_hex(t, o->value >= 0 ? "(0x%04lx).w" : "(0x%08lx).w", (uint32_t)o->value);
        break;
    case M68KISA_AL:   putf_hex(t, "(0x%08lx).l", (uint32_t)o->value); break;
    case M68KISA_PCDI: putf_hex(t, "0x%06lx(pc)", (uint32_t)o->value); break;
    case M68KISA_PCIX:
        putf_hex(t, "0x%06lx(pc", (uint32_t)o->value);
        put_index(t, o->index);
        break;
    case M68KISA_IMM:
        if (o->reg == M68KISA_SIZE_NONE) {
            put(t, "#");
            put_signed(t, o->value);
        } else {
            putf_hex(t, IMM_FORMATS[o->reg & 3u], (uint32_t)o->value);
        }
        break;
    case M68KISA_CCR:    put(t, "ccr"); break;
    case M68KISA_SR:     put(t, "sr"); break;
    case M68KISA_USP:    put(t, "usp"); break;
    case M68KISA_LIST:   put_list(t, (unsigned)o->value); break;
    default:             putf_hex(t, "0x%06lx", (uint32_t)o->value); break;
    }
}

static void put_name(Text *t, const M68kIsaInsn *in)
{
    static const char *const SUFFIXES[4] = { "", ".b", ".w", ".l" };
    switch (in->op) {
    case M68KISA_BCC:  put(t, "b"); put(t, CONDITIONS[in->cond]); break;
    case M68KISA_SCC:  put(t, "s"); put(t, CONDITIONS[in->cond]); break;
    case M68KISA_DBCC:
        put(t, "db");
        put(t, in->cond == 1u ? "ra" : CONDITIONS[in->cond]);
        break;
    default: put(t, OPS[in->op].name); break;
    }
    if (!in->suffix) {
        return;
    }
    if (in->op == M68KISA_BCC || in->op == M68KISA_BRA || in->op == M68KISA_BSR) {
        put(t, in->size == M68KISA_SIZE_B ? ".s" : ".w");
    } else {
        put(t, SUFFIXES[in->size & 3u]);
    }
}

void m68kisa_format(const M68kIsaInsn *in, char *out, size_t size)
{
    Text t;
    unsigned i;
    t.out = out;
    t.size = size;
    t.at = 0;
    if (size > 0) {
        out[0] = '\0';
    }
    put_name(&t, in);
    if (in->op == M68KISA_DC) {
        putf_hex(&t, " 0x%04lx", in->opcode);
        return;
    }
    for (i = 0; i < in->operand_count; i++) {
        put(&t, i == 0 ? " " : ",");
        put_operand(&t, &in->operands[i]);
    }
}

/* The 68000 user's manual's table 8-14 (CHK above its bound 38, as the chip: the core's
 * SingleStepTests), checked against the core (test_m68k m68k_isa). */
static const M68kIsaException EXCEPTIONS[] = {
    { "Reset", 0, 2, 40, false },
    { "Bus error", 2, 1, 50, false },      /* not raised by the core: Motorola's */
    { "Address error", 3, 1, 50, false },
    { "Illegal instruction", 4, 1, 34, false },
    { "Division by zero", 5, 1, 38, true },
    { "CHK, below 0", 6, 1, 40, true },
    { "CHK, above its bound", 6, 1, 38, true },
    { "TRAPV", 7, 1, 34, false },
    { "Privilege violation", 8, 1, 34, false },
    { "Trace", 9, 1, 34, false },
    { "Line A, line F", 10, 2, 34, false },
    { "Interrupt", 25, 7, 44, false },
    { "TRAP #n", 32, 16, 34, false },
};

size_t m68kisa_exception_count(void)
{
    return CORE_ARRAY_COUNT(EXCEPTIONS);
}

const M68kIsaException *m68kisa_exception(size_t i)
{
    return i < CORE_ARRAY_COUNT(EXCEPTIONS) ? &EXCEPTIONS[i] : NULL;
}
