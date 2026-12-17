/*
 * sm83isa/sm83isa_ops.c - Every operation as data (see sm83isa_internal.h).
 *
 * Effects follow the SM83 as emu/sm83 runs it; EI reads IME too, as IME stays what it was
 * until after the next instruction. Operands add their own effects
 * (sm83isa_effects.c); the cases by operand (INC and DEC of a pair, ADD HL, ADD SP and
 * LD HL,SP+e8, PUSH and POP AF) are there too.
 */
#include "sm83isa/sm83isa_internal.h"

#define R   SM83ISA_ROLE_R
#define W   SM83ISA_ROLE_W
#define RW  SM83ISA_ROLE_RW
#define ROLES SM83ISA_ROLES

#define U_A   SM83ISA_UNIT_A
#define U_SP  SM83ISA_UNIT_SP
#define U_IME SM83ISA_UNIT_IME

#define F_ALL SM83ISA_FLAGS
#define F_C   SM83ISA_FLAG_C
#define F_NHC (SM83ISA_FLAG_N | SM83ISA_FLAG_H | SM83ISA_FLAG_C)
#define F_ZNH (SM83ISA_FLAG_Z | SM83ISA_FLAG_N | SM83ISA_FLAG_H)
#define F_NH  (SM83ISA_FLAG_N | SM83ISA_FLAG_H)
#define F_ZHC (SM83ISA_FLAG_Z | SM83ISA_FLAG_H | SM83ISA_FLAG_C)

#define MR SM83ISA_MEM_READ
#define MW SM83ISA_MEM_WRITE

#define NEXT   SM83ISA_FLOW_NEXT
#define JUMP   SM83ISA_FLOW_JUMP
#define CALL   SM83ISA_FLOW_CALL
#define RETURN SM83ISA_FLOW_RETURN
#define HALT   SM83ISA_FLOW_HALT

/* name, flow, roles, reads, writes, flags read, flags written, access */
const Sm83IsaOpInfo sm83isa_ops[SM83ISA_OP_COUNT] = {
    [SM83ISA_ADC]  = { "adc",  NEXT,   ROLES(RW, R), 0, 0, F_C, F_ALL, 0 },
    [SM83ISA_ADD]  = { "add",  NEXT,   ROLES(RW, R), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_AND]  = { "and",  NEXT,   ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
    [SM83ISA_BIT]  = { "bit",  NEXT,   ROLES(R, R), 0, 0, 0, F_ZNH, 0 },
    [SM83ISA_CALL] = { "call", CALL,   ROLES(R, R), U_SP, U_SP, 0, 0, MW },
    [SM83ISA_CCF]  = { "ccf",  NEXT,   0, 0, 0, F_C, F_NHC, 0 },
    [SM83ISA_CP]   = { "cp",   NEXT,   ROLES(R, 0), U_A, 0, 0, F_ALL, 0 },
    [SM83ISA_CPL]  = { "cpl",  NEXT,   0, U_A, U_A, 0, F_NH, 0 },
    [SM83ISA_DAA]  = { "daa",  NEXT,   0, U_A, U_A, F_NHC, F_ZHC, 0 },
    [SM83ISA_DB]   = { "db",   HALT,   ROLES(R, 0), 0, 0, 0, 0, 0 },
    [SM83ISA_DEC]  = { "dec",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ZNH, 0 },
    [SM83ISA_DI]   = { "di",   NEXT,   0, 0, U_IME, 0, 0, 0 },
    [SM83ISA_EI]   = { "ei",   NEXT,   0, U_IME, U_IME, 0, 0, 0 },   /* IME kept a step */
    [SM83ISA_HALT] = { "halt", HALT,   0, 0, 0, 0, 0, 0 },
    [SM83ISA_INC]  = { "inc",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ZNH, 0 },
    [SM83ISA_JP]   = { "jp",   JUMP,   ROLES(R, R), 0, 0, 0, 0, 0 },
    [SM83ISA_JR]   = { "jr",   JUMP,   ROLES(R, R), 0, 0, 0, 0, 0 },
    [SM83ISA_LD]   = { "ld",   NEXT,   ROLES(W, R), 0, 0, 0, 0, 0 },
    [SM83ISA_LDH]  = { "ldh",  NEXT,   ROLES(W, R), 0, 0, 0, 0, 0 },
    [SM83ISA_NOP]  = { "nop",  NEXT,   0, 0, 0, 0, 0, 0 },
    [SM83ISA_OR]   = { "or",   NEXT,   ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
    [SM83ISA_POP]  = { "pop",  NEXT,   ROLES(W, 0), U_SP, U_SP, 0, 0, MR },
    [SM83ISA_PUSH] = { "push", NEXT,   ROLES(R, 0), U_SP, U_SP, 0, 0, MW },
    [SM83ISA_RES]  = { "res",  NEXT,   ROLES(R, RW), 0, 0, 0, 0, 0 },
    [SM83ISA_RET]  = { "ret",  RETURN, ROLES(R, 0), U_SP, U_SP, 0, 0, MR },
    [SM83ISA_RETI] = { "reti", RETURN, 0, U_SP, U_SP | U_IME, 0, 0, MR },
    [SM83ISA_RL]   = { "rl",   NEXT,   ROLES(RW, 0), 0, 0, F_C, F_ALL, 0 },
    [SM83ISA_RLA]  = { "rla",  NEXT,   0, U_A, U_A, F_C, F_ALL, 0 },
    [SM83ISA_RLC]  = { "rlc",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_RLCA] = { "rlca", NEXT,   0, U_A, U_A, 0, F_ALL, 0 },
    [SM83ISA_RR]   = { "rr",   NEXT,   ROLES(RW, 0), 0, 0, F_C, F_ALL, 0 },
    [SM83ISA_RRA]  = { "rra",  NEXT,   0, U_A, U_A, F_C, F_ALL, 0 },
    [SM83ISA_RRC]  = { "rrc",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_RRCA] = { "rrca", NEXT,   0, U_A, U_A, 0, F_ALL, 0 },
    [SM83ISA_RST]  = { "rst",  CALL,   ROLES(R, 0), U_SP, U_SP, 0, 0, MW },
    [SM83ISA_SBC]  = { "sbc",  NEXT,   ROLES(RW, R), 0, 0, F_C, F_ALL, 0 },
    [SM83ISA_SCF]  = { "scf",  NEXT,   0, 0, 0, 0, F_NHC, 0 },
    [SM83ISA_SET]  = { "set",  NEXT,   ROLES(R, RW), 0, 0, 0, 0, 0 },
    [SM83ISA_SLA]  = { "sla",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_SRA]  = { "sra",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_SRL]  = { "srl",  NEXT,   ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_STOP] = { "stop", NEXT,   0, 0, 0, 0, 0, 0 },
    [SM83ISA_SUB]  = { "sub",  NEXT,   ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
    [SM83ISA_SWAP] = { "swap", NEXT,   ROLES(RW, 0), 0, 0, 0, F_ALL, 0 },
    [SM83ISA_XOR]  = { "xor",  NEXT,   ROLES(R, 0), U_A, U_A, 0, F_ALL, 0 },
};
