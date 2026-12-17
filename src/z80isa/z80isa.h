/*
 * z80isa/z80isa.h - The Z80's instruction set as data (14 §A, 06 §5).
 *
 * One description of every instruction, shared by the emulator's debugger,
 * the IDE, the Z51 assembler and the compiler's analysis of assembly:
 *
 *   - z80isa_decode: bytes to a Z80IsaInsn (operation, operands, length,
 *     T-states without contention, flow, where its variable bytes are);
 *   - z80isa_format: a Z80IsaInsn to text in Zilog's notation;
 *   - z80isa_encode: a Z80IsaInsn back to bytes. The encoder is the
 *     decoder inverted (z80isa_encoder_create decodes every opcode once),
 *     so the two cannot disagree;
 *   - z80isa_effects: the registers, flags, memory and ports an
 *     instruction reads and writes.
 *
 * test_z80 checks lengths, T-states, flow and effects against the
 * executor of emu/z80; test_z80isa checks that every instruction encodes
 * back to its bytes.
 *
 * Text: lowercase, Zilog's operand order, numbers in hexadecimal with an
 * 'h' suffix (and a leading 0 before a letter: 0FFh), relative jumps as
 * their absolute target, (ix+05h)/(iy-03h) for indexed operands, the
 * undocumented forms by their usual names (sll, ixh, in f,(c), out (c),0,
 * "ld b,rlc (ix+05h)"), ED opcodes that do nothing as "db 0EDh,xxh". A
 * DD/FD prefix before an opcode it does not change belongs to that
 * instruction, as the CPU runs them together.
 *
 * Thread-safety: constant data and pure functions; an encoder is read-only
 * once created.
 */
#ifndef Z80ISA_Z80ISA_H
#define Z80ISA_Z80ISA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define Z80ISA_MAX_LENGTH 4   /* without redundant DD/FD prefixes */
#define Z80ISA_TEXT_SIZE  32

/* Operations, in the order of their names (z80isa_op_name). */
typedef enum Z80IsaOp {
    Z80ISA_ADC, Z80ISA_ADD, Z80ISA_AND, Z80ISA_BIT, Z80ISA_CALL, Z80ISA_CCF, Z80ISA_CP,
    Z80ISA_CPD, Z80ISA_CPDR, Z80ISA_CPI, Z80ISA_CPIR, Z80ISA_CPL, Z80ISA_DAA, Z80ISA_DB,
    Z80ISA_DEC, Z80ISA_DI, Z80ISA_DJNZ, Z80ISA_EI, Z80ISA_EX, Z80ISA_EXX, Z80ISA_HALT,
    Z80ISA_IM, Z80ISA_IN, Z80ISA_INC, Z80ISA_IND, Z80ISA_INDR, Z80ISA_INI, Z80ISA_INIR,
    Z80ISA_JP, Z80ISA_JR, Z80ISA_LD, Z80ISA_LDD, Z80ISA_LDDR, Z80ISA_LDI, Z80ISA_LDIR,
    Z80ISA_NEG, Z80ISA_NOP, Z80ISA_OR, Z80ISA_OTDR, Z80ISA_OTIR, Z80ISA_OUT, Z80ISA_OUTD,
    Z80ISA_OUTI, Z80ISA_POP, Z80ISA_PUSH, Z80ISA_RES, Z80ISA_RET, Z80ISA_RETI, Z80ISA_RETN,
    Z80ISA_RL, Z80ISA_RLA, Z80ISA_RLC, Z80ISA_RLCA, Z80ISA_RLD, Z80ISA_RR, Z80ISA_RRA,
    Z80ISA_RRC, Z80ISA_RRCA, Z80ISA_RRD, Z80ISA_RST, Z80ISA_SBC, Z80ISA_SCF, Z80ISA_SET,
    Z80ISA_SLA, Z80ISA_SLL, Z80ISA_SRA, Z80ISA_SRL, Z80ISA_SUB, Z80ISA_XOR,
    Z80ISA_OP_COUNT
} Z80IsaOp;

/* Registers, in the order of their names (z80isa_reg_name). */
typedef enum Z80IsaReg {
    Z80ISA_REG_NONE,
    Z80ISA_REG_A, Z80ISA_REG_B, Z80ISA_REG_C, Z80ISA_REG_D, Z80ISA_REG_E,
    Z80ISA_REG_H, Z80ISA_REG_L, Z80ISA_REG_IXH, Z80ISA_REG_IXL, Z80ISA_REG_IYH,
    Z80ISA_REG_IYL, Z80ISA_REG_I, Z80ISA_REG_R, Z80ISA_REG_F,
    Z80ISA_REG_AF, Z80ISA_REG_AF_ALT, Z80ISA_REG_BC, Z80ISA_REG_DE, Z80ISA_REG_HL,
    Z80ISA_REG_SP, Z80ISA_REG_IX, Z80ISA_REG_IY,
    Z80ISA_REG_COUNT
} Z80IsaReg;

/* Conditions, as the cc field encodes them. */
typedef enum Z80IsaCond {
    Z80ISA_COND_NZ, Z80ISA_COND_Z, Z80ISA_COND_NC, Z80ISA_COND_C,
    Z80ISA_COND_PO, Z80ISA_COND_PE, Z80ISA_COND_P, Z80ISA_COND_M,
    Z80ISA_COND_COUNT
} Z80IsaCond;

typedef enum Z80IsaArgKind {
    Z80ISA_ARG_NONE,
    Z80ISA_ARG_REG,        /* reg */
    Z80ISA_ARG_IMM8,       /* n: value */
    Z80ISA_ARG_IMM16,      /* nn: value */
    Z80ISA_ARG_REL,        /* jr, djnz: value is the absolute target */
    Z80ISA_ARG_IND_REG,    /* (bc) (de) (hl) (sp), and (hl)/(ix)/(iy) of jp: reg */
    Z80ISA_ARG_INDEX,      /* (ix+d), (iy+d): reg, value is d (-128..127) */
    Z80ISA_ARG_IND_IMM,    /* (nn): value */
    Z80ISA_ARG_PORT_IMM,   /* (n) of in a,(n) / out (n),a: value */
    Z80ISA_ARG_PORT_C,     /* (c) */
    Z80ISA_ARG_COND,       /* value: Z80IsaCond */
    Z80ISA_ARG_NUMBER,     /* a number in the opcode: bit 0-7, im 0-2, the 0 of out (c),0 */
    Z80ISA_ARG_VECTOR      /* rst's address: 00h, 08h, ... 38h */
} Z80IsaArgKind;

typedef struct Z80IsaArg {
    uint8_t kind;          /* Z80IsaArgKind */
    uint8_t reg;           /* Z80IsaReg */
    int32_t value;
} Z80IsaArg;

typedef enum Z80IsaFlow {
    Z80ISA_FLOW_NEXT,      /* goes on after it */
    Z80ISA_FLOW_JUMP,      /* jp, jr, djnz: may go elsewhere */
    Z80ISA_FLOW_CALL,      /* call, rst: comes back after it */
    Z80ISA_FLOW_RETURN,    /* ret, reti, retn */
    Z80ISA_FLOW_REPEAT,    /* ldir, cpir, inir, otir...: runs again until done */
    Z80ISA_FLOW_HALT
} Z80IsaFlow;

typedef struct Z80IsaInsn {
    uint8_t   op;               /* Z80IsaOp */
    uint8_t   copy_to;          /* DDCB forms that also load a register: Z80IsaReg, or NONE */
    Z80IsaArg arg[2];           /* kind NONE where it has fewer */
    uint8_t   length;           /* bytes, prefixes included */
    uint8_t   tstates;          /* not taken, or once */
    uint8_t   tstates_taken;    /* taken or repeating; = tstates if it has one timing */
    uint8_t   flow;             /* Z80IsaFlow */
    bool      has_target;       /* a jump or call to a fixed address */
    uint16_t  target;
    uint8_t   disp_at;          /* offset of (ix+d)'s d; 0 if none */
    uint8_t   imm_at;           /* offset of n, nn or rel's byte; 0 if none */
} Z80IsaInsn;

/* Decodes the instruction at `address` from `code` (`avail` bytes there).
 * Returns its length, or 0 if the bytes end first. Redundant DD/FD prefixes
 * before another prefix are part of the instruction (4 T-states each). */
size_t z80isa_decode(const uint8_t *code, size_t avail, uint16_t address, Z80IsaInsn *out);

/* Its text (Z80ISA_TEXT_SIZE is always enough); "??" for a length of 0. */
void z80isa_format(const Z80IsaInsn *insn, char *out, size_t size);

/* Names: lowercase. The lookups take any case and return -1 when unknown; a register's lookup
 * takes the index registers' halves' other names too (xh, hx, yl, ly...). */
const char *z80isa_op_name(Z80IsaOp op);
const char *z80isa_reg_name(Z80IsaReg reg);
const char *z80isa_cond_name(Z80IsaCond cond);
int z80isa_op_by_name(const char *name, size_t length);
int z80isa_reg_by_name(const char *name, size_t length);
int z80isa_cond_by_name(const char *name, size_t length);

/* ---- Encoding -------------------------------------------------------------------- */

typedef enum Z80IsaEncodeResult {
    Z80ISA_ENCODE_OK,
    Z80ISA_ENCODE_NO_FORM,       /* no instruction has these operands */
    Z80ISA_ENCODE_RANGE          /* a value does not fit (d, n, a relative jump) */
} Z80IsaEncodeResult;

typedef struct Z80IsaEncoder Z80IsaEncoder;

Z80IsaEncoder *z80isa_encoder_create(void);
void z80isa_encoder_destroy(Z80IsaEncoder *e);

/* Encodes `insn` (op, copy_to and args; a REL's value is its target) as the
 * instruction at `address`: `out` holds `*length` bytes, the shortest form.
 * With Z80ISA_ENCODE_RANGE the bytes and length are there too, the values
 * cut to their bytes (an assembler's early passes go on with them); with
 * NO_FORM `*length` is 0. Only op, copy_to and arg are read. */
Z80IsaEncodeResult z80isa_encode(const Z80IsaEncoder *e, const Z80IsaInsn *insn,
                                 uint16_t address, uint8_t out[Z80ISA_MAX_LENGTH],
                                 size_t *length);

/* ---- Effects --------------------------------------------------------------------- */

/* Units an instruction reads or writes (F is in flags_read/flags_written). */
#define Z80ISA_UNIT_A    0x00000001u
#define Z80ISA_UNIT_B    0x00000002u
#define Z80ISA_UNIT_C    0x00000004u
#define Z80ISA_UNIT_D    0x00000008u
#define Z80ISA_UNIT_E    0x00000010u
#define Z80ISA_UNIT_H    0x00000020u
#define Z80ISA_UNIT_L    0x00000040u
#define Z80ISA_UNIT_IXH  0x00000080u
#define Z80ISA_UNIT_IXL  0x00000100u
#define Z80ISA_UNIT_IYH  0x00000200u
#define Z80ISA_UNIT_IYL  0x00000400u
#define Z80ISA_UNIT_SP   0x00000800u
#define Z80ISA_UNIT_I    0x00001000u
#define Z80ISA_UNIT_R    0x00002000u
#define Z80ISA_UNIT_AF2  0x00004000u   /* A' and F' */
#define Z80ISA_UNIT_BC2  0x00008000u
#define Z80ISA_UNIT_DE2  0x00010000u
#define Z80ISA_UNIT_HL2  0x00020000u
#define Z80ISA_UNIT_IFF  0x00040000u   /* IFF1 and IFF2 */
#define Z80ISA_UNIT_IM   0x00080000u

/* Flags: the bits of F (C N P X H Y Z S from bit 0). */
#define Z80ISA_FLAG_C 0x01u
#define Z80ISA_FLAG_N 0x02u
#define Z80ISA_FLAG_P 0x04u
#define Z80ISA_FLAG_X 0x08u
#define Z80ISA_FLAG_H 0x10u
#define Z80ISA_FLAG_Y 0x20u
#define Z80ISA_FLAG_Z 0x40u
#define Z80ISA_FLAG_S 0x80u

#define Z80ISA_MEM_READ  0x01u
#define Z80ISA_MEM_WRITE 0x02u
#define Z80ISA_IO_READ   0x04u
#define Z80ISA_IO_WRITE  0x08u

typedef struct Z80IsaEffects {
    uint32_t reads, writes;           /* Z80ISA_UNIT_* */
    uint8_t  flags_read, flags_written;
    uint8_t  access;                  /* Z80ISA_MEM_* / Z80ISA_IO_* besides fetching it */
} Z80IsaEffects;

/* What `insn` reads and writes, whichever way a condition goes (a register
 * written only when a branch is taken counts as written). PC is the flow's
 * business (insn->flow); R counts as written by every instruction and is
 * not listed. */
void z80isa_effects(const Z80IsaInsn *insn, Z80IsaEffects *out);

/* The units of a register (a pair gives both halves; AF gives A, its F is
 * flags). */
uint32_t z80isa_reg_units(Z80IsaReg reg);

CORE_EXTERN_C_END

#endif /* Z80ISA_Z80ISA_H */
