/*
 * spc700isa/spc700isa.h - The SPC700's instruction set as data (D-141).
 *
 * One description of every opcode of the Sony SPC700 (the SNES's sound CPU), shared by Z51's
 * assembler (its `CPU SPC700`) and later the SNES's debugger, as w65816isa is the 65816's:
 *
 *   - spc700isa_decode: bytes to a Spc700IsaInsn (operation, its operands' kinds and values,
 *     length, flow, cycles);
 *   - spc700isa_encode: a Spc700IsaInsn back to bytes;
 *   - spc700isa_format: a Spc700IsaInsn to text, in Sony's syntax.
 *
 * test_spc700 (suite spc700_isa) checks every opcode's length, fixed target and cycles against
 * the executor of emu/spc700.
 *
 * Text: lowercase, numbers in hexadecimal with '$': the direct page with two digits ("mov
 * a,$12"), absolute addresses with four after '!' ("mov a,!$1234"), `d+x`, `!a+y`, `[d+x]`,
 * `[d]+y`, `(x)`, `(x)+`, `(y)`, a bit of the direct page `d.n`, of an absolute address `m.b`
 * (`/m.b` its complement); the destination first ("mov $12,#$34", "mov $12,$34" from $34); a
 * branch's operand as its target.
 *
 * Limitations: no flags or effects on registers yet.
 *
 * Thread-safety: constant data and pure functions.
 */
#ifndef SPC700ISA_SPC700ISA_H
#define SPC700ISA_SPC700ISA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SPC700ISA_MAX_LENGTH 3
#define SPC700ISA_TEXT_SIZE  32

/* Operations, in the order of their names (spc700isa_op_name). */
typedef enum Spc700IsaOp {
    SPC700ISA_ADC, SPC700ISA_ADDW, SPC700ISA_AND, SPC700ISA_AND1, SPC700ISA_ASL,
    SPC700ISA_BBC, SPC700ISA_BBS, SPC700ISA_BCC, SPC700ISA_BCS, SPC700ISA_BEQ,
    SPC700ISA_BMI, SPC700ISA_BNE, SPC700ISA_BPL, SPC700ISA_BRA, SPC700ISA_BRK,
    SPC700ISA_BVC, SPC700ISA_BVS, SPC700ISA_CALL, SPC700ISA_CBNE, SPC700ISA_CLR1,
    SPC700ISA_CLRC, SPC700ISA_CLRP, SPC700ISA_CLRV, SPC700ISA_CMP, SPC700ISA_CMPW,
    SPC700ISA_DAA, SPC700ISA_DAS, SPC700ISA_DBNZ, SPC700ISA_DEC, SPC700ISA_DECW,
    SPC700ISA_DI, SPC700ISA_DIV, SPC700ISA_EI, SPC700ISA_EOR, SPC700ISA_EOR1,
    SPC700ISA_INC, SPC700ISA_INCW, SPC700ISA_JMP, SPC700ISA_LSR, SPC700ISA_MOV,
    SPC700ISA_MOV1, SPC700ISA_MOVW, SPC700ISA_MUL, SPC700ISA_NOP, SPC700ISA_NOT1,
    SPC700ISA_NOTC, SPC700ISA_OR, SPC700ISA_OR1, SPC700ISA_PCALL, SPC700ISA_POP,
    SPC700ISA_PUSH, SPC700ISA_RET, SPC700ISA_RETI, SPC700ISA_ROL, SPC700ISA_ROR,
    SPC700ISA_SBC, SPC700ISA_SET1, SPC700ISA_SETC, SPC700ISA_SETP, SPC700ISA_SLEEP,
    SPC700ISA_STOP, SPC700ISA_SUBW, SPC700ISA_TCALL, SPC700ISA_TCLR1, SPC700ISA_TSET1,
    SPC700ISA_XCN,
    SPC700ISA_OP_COUNT
} Spc700IsaOp;

/* An operand's kind, with what it has (its bytes). */
typedef enum Spc700IsaArg {
    SPC700ISA_NONE,
    SPC700ISA_A, SPC700ISA_X, SPC700ISA_Y, SPC700ISA_YA, SPC700ISA_SP, SPC700ISA_PSW,
    SPC700ISA_C,        /* the carry: and1 c,m.b */
    SPC700ISA_IX,       /* (x) */
    SPC700ISA_IXP,      /* (x)+ */
    SPC700ISA_IY,       /* (y) */
    SPC700ISA_IMM,      /* #n: a byte */
    SPC700ISA_DP,       /* d: a byte */
    SPC700ISA_DPX,      /* d+x */
    SPC700ISA_DPY,      /* d+y */
    SPC700ISA_ABS,      /* !a: a word */
    SPC700ISA_ABSX,     /* !a+x */
    SPC700ISA_ABSY,     /* !a+y */
    SPC700ISA_DPXI,     /* [d+x] */
    SPC700ISA_DPIY,     /* [d]+y */
    SPC700ISA_ABSXI,    /* [!a+x]: jmp */
    SPC700ISA_REL,      /* a branch: value is its target */
    SPC700ISA_DPBIT,    /* d.n: the bit in the opcode */
    SPC700ISA_MBIT,     /* m.b: a word, the address's 13 bits and the bit's 3 */
    SPC700ISA_NMBIT,    /* /m.b: its complement */
    SPC700ISA_UPAGE,    /* pcall u: FF00h + u */
    SPC700ISA_TN,       /* tcall n: n in the opcode */
    SPC700ISA_ARG_COUNT
} Spc700IsaArg;

typedef enum Spc700IsaFlow {
    SPC700ISA_FLOW_NEXT,     /* goes on after it */
    SPC700ISA_FLOW_JUMP,     /* jmp, a branch: may go elsewhere */
    SPC700ISA_FLOW_CALL,     /* call, pcall, tcall, brk: comes back after it */
    SPC700ISA_FLOW_RETURN,   /* ret, reti */
    SPC700ISA_FLOW_HALT      /* sleep, stop */
} Spc700IsaFlow;

typedef struct Spc700IsaInsn {
    uint8_t  op;           /* Spc700IsaOp */
    uint8_t  arg[2];       /* Spc700IsaArg, as written (the destination first) */
    uint16_t value[2];     /* each operand's: n, an address, a branch's target */
    uint8_t  bit[2];       /* DPBIT's, MBIT's and NMBIT's bit; TN's n (in value too) */
    uint8_t  length;       /* bytes */
    uint8_t  flow;         /* Spc700IsaFlow */
    bool     has_target;   /* a jump, branch or call to a fixed address */
    uint16_t target;
    uint8_t  cycles;       /* not taken, for a branch */
    uint8_t  taken;        /* what a taken branch adds */
} Spc700IsaInsn;

/* Decodes the instruction at `address` from `code` (`avail` bytes there). Returns its length,
 * or 0 if the bytes end first. */
size_t spc700isa_decode(const uint8_t *code, size_t avail, uint16_t address,
                        Spc700IsaInsn *out);

typedef enum Spc700IsaEncodeResult {
    SPC700ISA_ENCODE_OK,
    SPC700ISA_ENCODE_NO_FORM,   /* the operation has no such operands */
    SPC700ISA_ENCODE_RANGE      /* an operand does not fit (a branch too far, a bit over 7) */
} Spc700IsaEncodeResult;

/* `insn`'s op, operands' kinds, values and bits as bytes into `out` (SPC700ISA_MAX_LENGTH) at
 * `address`; `*length` its length. */
Spc700IsaEncodeResult spc700isa_encode(const Spc700IsaInsn *insn, uint16_t address,
                                       uint8_t *out, size_t *length);

/* Its text (SPC700ISA_TEXT_SIZE is always enough); "??" for a length of 0. */
void spc700isa_format(const Spc700IsaInsn *insn, char *out, size_t size);

/* An operand kind's bytes (0, 1 or 2). */
unsigned spc700isa_arg_bytes(Spc700IsaArg arg);

/* Names: lowercase. The lookup takes any case and returns -1 when unknown. */
const char *spc700isa_op_name(Spc700IsaOp op);
int spc700isa_op_by_name(const char *name, size_t length);

CORE_EXTERN_C_END

#endif /* SPC700ISA_SPC700ISA_H */
