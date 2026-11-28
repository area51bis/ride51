/*
 * z80isa/z80isa_ops.c - Every operation as data (see z80isa_internal.h).
 *
 * Effects follow the NMOS Z80 as emu/z80 runs it, the undocumented bits 3
 * and 5 of F included (written wherever the CPU writes them; SCF and CCF
 * read A and F's bits 3 and 5 for them, the block instructions read A for
 * them). Operands add their own effects (z80isa_effects.c); the special
 * cases by operand size (INC HL, ADD HL,rr, LD A,I, IN r,(C)) are there too.
 */
#include "z80isa/z80isa_internal.h"

#define R   Z80ISA_ROLE_R
#define W   Z80ISA_ROLE_W
#define RW  Z80ISA_ROLE_RW
#define ROLES Z80ISA_ROLES

#define U_A   Z80ISA_UNIT_A
#define U_B   Z80ISA_UNIT_B
#define U_C   Z80ISA_UNIT_C
#define U_BC  (Z80ISA_UNIT_B | Z80ISA_UNIT_C)
#define U_DE  (Z80ISA_UNIT_D | Z80ISA_UNIT_E)
#define U_HL  (Z80ISA_UNIT_H | Z80ISA_UNIT_L)
#define U_SP  Z80ISA_UNIT_SP
#define U_IFF Z80ISA_UNIT_IFF
#define U_ALT (Z80ISA_UNIT_BC2 | Z80ISA_UNIT_DE2 | Z80ISA_UNIT_HL2)

#define F_ALL   0xFFu
#define F_NOT_C 0xFEu                                   /* S Z Y H X P N */
#define F_C     Z80ISA_FLAG_C
#define F_XY    (Z80ISA_FLAG_X | Z80ISA_FLAG_Y)
#define F_ROT   (F_XY | Z80ISA_FLAG_H | Z80ISA_FLAG_N | Z80ISA_FLAG_C)   /* RLCA, SCF, ADD HL */
#define F_CPL   (F_XY | Z80ISA_FLAG_H | Z80ISA_FLAG_N)
#define F_BLOCK (F_XY | Z80ISA_FLAG_H | Z80ISA_FLAG_P | Z80ISA_FLAG_N)   /* LDI */
#define F_DAA   (Z80ISA_FLAG_H | Z80ISA_FLAG_N | Z80ISA_FLAG_C)

#define MR Z80ISA_MEM_READ
#define MW Z80ISA_MEM_WRITE
#define IR Z80ISA_IO_READ
#define IW Z80ISA_IO_WRITE

#define NEXT   Z80ISA_FLOW_NEXT
#define JUMP   Z80ISA_FLOW_JUMP
#define CALL   Z80ISA_FLOW_CALL
#define RETURN Z80ISA_FLOW_RETURN
#define REPEAT Z80ISA_FLOW_REPEAT
#define HALT   Z80ISA_FLOW_HALT

/* name, flow, roles, reads, writes, flags read, flags written, access */
const Z80IsaOpInfo z80isa_ops[Z80ISA_OP_COUNT] = {
    [Z80ISA_ADC]  = { "adc",  NEXT, ROLES(RW, R), 0, 0, F_C, F_ALL, 0 },
    [Z80ISA_ADD]  = { "add",  NEXT, ROLES(RW, R), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_AND]  = { "and",  NEXT, ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
    [Z80ISA_BIT]  = { "bit",  NEXT, ROLES(0, R), 0, 0, 0, F_NOT_C, 0 },
    [Z80ISA_CALL] = { "call", CALL, ROLES(R, R), U_SP, U_SP, 0, 0, MW },
    [Z80ISA_CCF]  = { "ccf",  NEXT, 0, U_A, 0, F_C | F_XY, F_ROT, 0 },
    [Z80ISA_CP]   = { "cp",   NEXT, ROLES(R, 0), U_A, 0, 0, F_ALL, 0 },
    [Z80ISA_CPD]  = { "cpd",  NEXT, 0, U_A | U_BC | U_HL, U_BC | U_HL, 0, F_NOT_C, MR },
    [Z80ISA_CPDR] = { "cpdr", REPEAT, 0, U_A | U_BC | U_HL, U_BC | U_HL, 0, F_NOT_C, MR },
    [Z80ISA_CPI]  = { "cpi",  NEXT, 0, U_A | U_BC | U_HL, U_BC | U_HL, 0, F_NOT_C, MR },
    [Z80ISA_CPIR] = { "cpir", REPEAT, 0, U_A | U_BC | U_HL, U_BC | U_HL, 0, F_NOT_C, MR },
    [Z80ISA_CPL]  = { "cpl",  NEXT, 0, U_A, U_A, 0, F_CPL, 0 },
    [Z80ISA_DAA]  = { "daa",  NEXT, 0, U_A, U_A, F_DAA, F_ALL, 0 },
    [Z80ISA_DB]   = { "db",   NEXT, 0, 0, 0, 0, 0, 0 },
    [Z80ISA_DEC]  = { "dec",  NEXT, ROLES(RW, 0), 0, 0, 0, F_NOT_C, 0 },
    [Z80ISA_DI]   = { "di",   NEXT, 0, 0, U_IFF, 0, 0, 0 },
    [Z80ISA_DJNZ] = { "djnz", JUMP, ROLES(R, 0), U_B, U_B, 0, 0, 0 },
    [Z80ISA_EI]   = { "ei",   NEXT, 0, 0, U_IFF, 0, 0, 0 },
    [Z80ISA_EX]   = { "ex",   NEXT, ROLES(RW, RW), 0, 0, 0, 0, 0 },
    [Z80ISA_EXX]  = { "exx",  NEXT, 0, U_BC | U_DE | U_HL | U_ALT, U_BC | U_DE | U_HL | U_ALT,
                      0, 0, 0 },
    [Z80ISA_HALT] = { "halt", HALT, 0, 0, 0, 0, 0, 0 },
    [Z80ISA_IM]   = { "im",   NEXT, 0, 0, Z80ISA_UNIT_IM, 0, 0, 0 },
    [Z80ISA_IN]   = { "in",   NEXT, ROLES(W, R), 0, 0, 0, 0, 0 },
    [Z80ISA_INC]  = { "inc",  NEXT, ROLES(RW, 0), 0, 0, 0, F_NOT_C, 0 },
    [Z80ISA_IND]  = { "ind",  NEXT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, IR | MW },
    [Z80ISA_INDR] = { "indr", REPEAT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, IR | MW },
    [Z80ISA_INI]  = { "ini",  NEXT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, IR | MW },
    [Z80ISA_INIR] = { "inir", REPEAT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, IR | MW },
    [Z80ISA_JP]   = { "jp",   JUMP, ROLES(R, R), 0, 0, 0, 0, 0 },
    [Z80ISA_JR]   = { "jr",   JUMP, ROLES(R, R), 0, 0, 0, 0, 0 },
    [Z80ISA_LD]   = { "ld",   NEXT, ROLES(W, R), 0, 0, 0, 0, 0 },
    [Z80ISA_LDD]  = { "ldd",  NEXT, 0, U_A | U_BC | U_DE | U_HL, U_BC | U_DE | U_HL, 0, F_BLOCK,
                      MR | MW },
    [Z80ISA_LDDR] = { "lddr", REPEAT, 0, U_A | U_BC | U_DE | U_HL, U_BC | U_DE | U_HL, 0, F_BLOCK,
                      MR | MW },
    [Z80ISA_LDI]  = { "ldi",  NEXT, 0, U_A | U_BC | U_DE | U_HL, U_BC | U_DE | U_HL, 0, F_BLOCK,
                      MR | MW },
    [Z80ISA_LDIR] = { "ldir", REPEAT, 0, U_A | U_BC | U_DE | U_HL, U_BC | U_DE | U_HL, 0, F_BLOCK,
                      MR | MW },
    [Z80ISA_NEG]  = { "neg",  NEXT, 0, U_A, U_A, 0, F_ALL, 0 },
    [Z80ISA_NOP]  = { "nop",  NEXT, 0, 0, 0, 0, 0, 0 },
    [Z80ISA_OR]   = { "or",   NEXT, ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
    [Z80ISA_OTDR] = { "otdr", REPEAT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, MR | IW },
    [Z80ISA_OTIR] = { "otir", REPEAT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, MR | IW },
    [Z80ISA_OUT]  = { "out",  NEXT, ROLES(W, R), 0, 0, 0, 0, 0 },
    [Z80ISA_OUTD] = { "outd", NEXT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, MR | IW },
    [Z80ISA_OUTI] = { "outi", NEXT, 0, U_BC | U_HL, U_B | U_HL, 0, F_ALL, MR | IW },
    [Z80ISA_POP]  = { "pop",  NEXT, ROLES(W, 0), U_SP, U_SP, 0, 0, MR },
    [Z80ISA_PUSH] = { "push", NEXT, ROLES(R, 0), U_SP, U_SP, 0, 0, MW },
    [Z80ISA_RES]  = { "res",  NEXT, ROLES(0, RW), 0, 0, 0, 0, 0 },
    [Z80ISA_RET]  = { "ret",  RETURN, ROLES(R, 0), U_SP, U_SP, 0, 0, MR },
    [Z80ISA_RETI] = { "reti", RETURN, 0, U_SP | U_IFF, U_SP | U_IFF, 0, 0, MR },
    [Z80ISA_RETN] = { "retn", RETURN, 0, U_SP | U_IFF, U_SP | U_IFF, 0, 0, MR },
    [Z80ISA_RL]   = { "rl",   NEXT, ROLES(RW, 0), 0, 0, F_C, F_ALL, 0 },
    [Z80ISA_RLA]  = { "rla",  NEXT, 0, U_A, U_A, F_C, F_ROT, 0 },
    [Z80ISA_RLC]  = { "rlc",  NEXT, ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_RLCA] = { "rlca", NEXT, 0, U_A, U_A, 0, F_ROT, 0 },
    [Z80ISA_RLD]  = { "rld",  NEXT, 0, U_A | U_HL, U_A, 0, F_NOT_C, MR | MW },
    [Z80ISA_RR]   = { "rr",   NEXT, ROLES(RW, 0), 0, 0, F_C, F_ALL, 0 },
    [Z80ISA_RRA]  = { "rra",  NEXT, 0, U_A, U_A, F_C, F_ROT, 0 },
    [Z80ISA_RRC]  = { "rrc",  NEXT, ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_RRCA] = { "rrca", NEXT, 0, U_A, U_A, 0, F_ROT, 0 },
    [Z80ISA_RRD]  = { "rrd",  NEXT, 0, U_A | U_HL, U_A, 0, F_NOT_C, MR | MW },
    [Z80ISA_RST]  = { "rst",  CALL, 0, U_SP, U_SP, 0, 0, MW },
    [Z80ISA_SBC]  = { "sbc",  NEXT, ROLES(RW, R), 0, 0, F_C, F_ALL, 0 },
    [Z80ISA_SCF]  = { "scf",  NEXT, 0, U_A, 0, F_XY, F_ROT, 0 },
    [Z80ISA_SET]  = { "set",  NEXT, ROLES(0, RW), 0, 0, 0, 0, 0 },
    [Z80ISA_SLA]  = { "sla",  NEXT, ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_SLL]  = { "sll",  NEXT, ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_SRA]  = { "sra",  NEXT, ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_SRL]  = { "srl",  NEXT, ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [Z80ISA_SUB]  = { "sub",  NEXT, ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
    [Z80ISA_XOR]  = { "xor",  NEXT, ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 }
};
