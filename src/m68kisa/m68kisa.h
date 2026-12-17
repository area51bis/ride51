/*
 * m68kisa/m68kisa.h - The 68000's instruction set as data (21 §10 step 7, D-149).
 *
 * One description of every opcode of the Motorola 68000, shared by the debuggers of the
 * machines with one (the Mega Drive; later the Atari ST and the Amiga 500) and later the
 * IDE, as w65816isa is the 65816's:
 *
 *   - m68kisa_decode: words to an M68kIsaInsn (operation, condition, size, operands,
 *     length, flow, a fixed target);
 *   - m68kisa_format: an M68kIsaInsn to text, in Motorola's syntax as GNU as takes it
 *     (with --register-prefix-optional, as SGDK assembles);
 *   - m68kisa_cycles: its cycles, from what it depends on when it runs (M68kIsaRun);
 *   - the forms (m68kisa_form): each encoding's operation, sizes, operands, the addressing
 *     modes it takes, its cycles as Motorola's tables give them and the flags it changes,
 *     for the help.
 *
 * Opcodes the 68000 does not have (its illegal instruction, lines A and F, the encodings
 * of later CPUs) decode as M68KISA_DC: a word of data ("dc.w 0x4e7a"); ILLEGAL (4AFCh) as
 * itself.
 *
 * test_m68k (suite m68k_isa) checks every opcode against the core of emu/m68k: which are
 * instructions, their lengths, their fixed targets, their cycles and the flags they leave.
 *
 * Cycles (the CPU's clock, 4 to a bus access): an effective address adds its own
 * (m68kisa_ea_cycles): 0 for a register, (An) 4, -(An) 6, d16(An) 8 ... (8 more for a long);
 * MOVE's destination its own (-(An) as (An)); JMP, JSR, LEA, PEA and MOVEM theirs. What
 * depends on the values: a shift's count (2 a bit), MOVEM's registers (4, a long 8), MULU's
 * ones and MULS's changes between bits of the multiplier (2 each), DIVU and DIVS (the most
 * given), a branch taken or not, a bit of BCHG, BCLR or BSET 16-31 in a register (2 more).
 *
 * Text: lowercase, numbers in hexadecimal with "0x"; immediates as wide as the size
 * ("#0x12", "#0x1234", "#0x12345678"); the others (ADDQ's, MOVEQ's, LINK's, TRAP's) and
 * displacements signed, below 10 in decimal ("#-1", "#0x7f", "-0x10(a6)", "0(a0,d1.w)");
 * a branch as its target ("bra.s 0x000204") and a PC-relative operand as the address it
 * reaches, for the reader ("0x000204(pc)": GNU as reads a displacement there); absolute
 * short addresses as the CPU extends them ("(0x1234).w", "(0xffff8000).w"), long ones as
 * written ("(0x00ff0000).l"); A7 as "sp";
 * MOVEM's registers as ranges ("d0-d7/a0-a6"). The size's suffix where the assembler
 * takes one (BTST, LEA, MOVEQ and others have none), a branch's ".s" or ".w"; DBF as
 * "dbra".
 *
 * The core's cycles are a real 68000's (SingleStepTests' vectors), where they differ from
 * Motorola's tables too: ADDQ and SUBQ to An take 8 (.w) and 6 (.l).
 *
 * Limitations: exceptions' cycles (TRAP and ILLEGAL's 34 aside) are not given.
 *
 * Thread-safety: constant data and pure functions.
 */
#ifndef M68KISA_M68KISA_H
#define M68KISA_M68KISA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define M68KISA_MAX_LENGTH 10   /* MOVE.L #imm,(abs).l */
#define M68KISA_TEXT_SIZE  48

typedef enum M68kIsaOp {
    M68KISA_DC,   /* not an instruction: a word of data */
    M68KISA_ABCD, M68KISA_ADD, M68KISA_ADDA, M68KISA_ADDI, M68KISA_ADDQ, M68KISA_ADDX,
    M68KISA_AND, M68KISA_ANDI, M68KISA_ASL, M68KISA_ASR, M68KISA_BCC, M68KISA_BCHG,
    M68KISA_BCLR, M68KISA_BRA, M68KISA_BSET, M68KISA_BSR, M68KISA_BTST, M68KISA_CHK,
    M68KISA_CLR, M68KISA_CMP, M68KISA_CMPA, M68KISA_CMPI, M68KISA_CMPM, M68KISA_DBCC,
    M68KISA_DIVS, M68KISA_DIVU, M68KISA_EOR, M68KISA_EORI, M68KISA_EXG, M68KISA_EXT,
    M68KISA_ILLEGAL, M68KISA_JMP, M68KISA_JSR, M68KISA_LEA, M68KISA_LINK, M68KISA_LSL,
    M68KISA_LSR, M68KISA_MOVE, M68KISA_MOVEA, M68KISA_MOVEM, M68KISA_MOVEP, M68KISA_MOVEQ,
    M68KISA_MULS, M68KISA_MULU, M68KISA_NBCD, M68KISA_NEG, M68KISA_NEGX, M68KISA_NOP,
    M68KISA_NOT, M68KISA_OR, M68KISA_ORI, M68KISA_PEA, M68KISA_RESET, M68KISA_ROL,
    M68KISA_ROR, M68KISA_ROXL, M68KISA_ROXR, M68KISA_RTE, M68KISA_RTR, M68KISA_RTS,
    M68KISA_SBCD, M68KISA_SCC, M68KISA_STOP, M68KISA_SUB, M68KISA_SUBA, M68KISA_SUBI,
    M68KISA_SUBQ, M68KISA_SUBX, M68KISA_SWAP, M68KISA_TAS, M68KISA_TRAP, M68KISA_TRAPV,
    M68KISA_TST, M68KISA_UNLK,
    M68KISA_OP_COUNT
} M68kIsaOp;

typedef enum M68kIsaSize {
    M68KISA_SIZE_NONE, M68KISA_SIZE_B, M68KISA_SIZE_W, M68KISA_SIZE_L
} M68kIsaSize;

/* What an instruction does to the flow of the program. */
typedef enum M68kIsaFlow {
    M68KISA_FLOW_NEXT,     /* on to the next instruction */
    M68KISA_FLOW_JUMP,     /* BRA, JMP */
    M68KISA_FLOW_BRANCH,   /* Bcc, DBcc: the target or the next */
    M68KISA_FLOW_CALL,     /* BSR, JSR, TRAP: back to the next */
    M68KISA_FLOW_RETURN,   /* RTS, RTR, RTE */
    M68KISA_FLOW_STOP,     /* STOP: until an interrupt */
    M68KISA_FLOW_TRAP      /* not an instruction, ILLEGAL: an exception */
} M68kIsaFlow;

/* An operand's kind: the effective-address modes, then the others. */
typedef enum M68kIsaKind {
    M68KISA_DN,       /* d0 */
    M68KISA_AN,       /* a0 */
    M68KISA_AI,       /* (a0) */
    M68KISA_PI,       /* (a0)+ */
    M68KISA_PD,       /* -(a0) */
    M68KISA_DI,       /* d16(a0): value the displacement */
    M68KISA_IX,       /* d8(a0,d0.w): value the displacement, index its register */
    M68KISA_AW,       /* (abs).w: value the address, sign-extended */
    M68KISA_AL,       /* (abs).l */
    M68KISA_PCDI,     /* d16(pc): value the address */
    M68KISA_PCIX,     /* d8(pc,d0.w): value the base address (PC + d8) */
    M68KISA_IMM,      /* #value */
    M68KISA_CCR, M68KISA_SR, M68KISA_USP,
    M68KISA_LIST,     /* MOVEM's registers: value bit n d0-d7, a0-a7 (always in this order) */
    M68KISA_TARGET    /* a branch's: value the address */
} M68kIsaKind;

#define M68KISA_INDEX_A    0x08u   /* M68kIsaOperand.index: an address register */
#define M68KISA_INDEX_LONG 0x10u   /* ... used whole (.l), not its low word (.w) */

typedef struct M68kIsaOperand {
    uint8_t kind;       /* M68kIsaKind */
    uint8_t reg;        /* DN-IX: the register (0-7) */
    uint8_t index;      /* IX, PCIX: the index register (0-7, | INDEX_A, | INDEX_LONG) */
    int32_t value;      /* see M68kIsaKind */
} M68kIsaOperand;

typedef struct M68kIsaInsn {
    uint32_t       address;
    uint16_t       opcode;
    uint8_t        op;           /* M68kIsaOp */
    uint8_t        cond;         /* BCC, DBCC, SCC: the condition (0-15, CC as the bits) */
    uint8_t        size;         /* M68kIsaSize */
    uint8_t        length;       /* in bytes, 2-10 */
    uint8_t        flow;         /* M68kIsaFlow */
    uint8_t        operand_count;
    bool           suffix;       /* the size written after the name */
    bool           has_target;   /* a branch or jump to a fixed address: `target` */
    uint8_t        form;         /* its form (m68kisa_form) */
    uint32_t       target;
    M68kIsaOperand operands[2];
} M68kIsaInsn;

/* The instruction at `address` from `code` (`size` bytes, at most M68KISA_MAX_LENGTH
 * used; missing words read as 0). */
void m68kisa_decode(const uint8_t *code, size_t size, uint32_t address, M68kIsaInsn *out);

/* A condition's name (0-15: "t", "f", "hi" ... "le"), as Bcc, DBcc and Scc write it. */
const char *m68kisa_condition_name(unsigned cond);

/* Its text in Motorola's syntax ("move.l d0,(a0)+"). */
void m68kisa_format(const M68kIsaInsn *insn, char *out, size_t size);

/* An operation's name ("move", "bcc"; "dc.w" for M68KISA_DC). */
const char *m68kisa_op_name(M68kIsaOp op);
/* The operation named `name` (`length` characters, any case; "bcc", "dbcc", "scc" for their
 * conditions'); -1 none. */
int m68kisa_op_by_name(const char *name, size_t length);

/* What an instruction's cycles depend on when it runs. */
typedef struct M68kIsaRun {
    bool     cond;         /* Bcc, DBcc, Scc: the condition holds */
    bool     expired;      /* DBcc: the counter was 0 (it ends at -1) */
    unsigned count;        /* a shift by a register: its count (the register mod 64) */
    unsigned bit;          /* BCHG, BCLR, BSET in a register: the bit (0-31) */
    uint16_t multiplier;   /* MULU, MULS: the source */
} M68kIsaRun;

/* Its cycles; DIVU's and DIVS's the most they take. */
unsigned m68kisa_cycles(const M68kIsaInsn *insn, const M68kIsaRun *run);

/* An effective address's own cycles (M68kIsaKind DN-IMM), a long's or not. */
unsigned m68kisa_ea_cycles(unsigned kind, bool is_long);

/* How a form's cycles are counted (M68kIsaForm.timing). */
typedef enum M68kIsaTiming {
    M68KISA_TIME_FIXED,    /* reg */
    M68KISA_TIME_EA,       /* reg with a register (An: an), else mem + the address's own
                              (#n: reg + its own) */
    M68KISA_TIME_MOVE,     /* reg + the source's own + the destination's own */
    M68KISA_TIME_LOADM,    /* reg + the address's own + 4 a register (8 a long) */
    M68KISA_TIME_STOREM,   /* reg + the destination's own + 4 a register (8 a long) */
    M68KISA_TIME_JUMP,     /* reg + JMP's and JSR's: (An) 0, d16 2, d8 6, .w 2, .l 4 */
    M68KISA_TIME_LEA,      /* reg + LEA's and PEA's: (An) 0, d16 4, d8 8, .w 4, .l 8 */
    M68KISA_TIME_SHIFT,    /* reg + 2 a bit shifted */
    M68KISA_TIME_BRANCH,   /* reg taken; not taken: mem (.s), an (.w) */
    M68KISA_TIME_DBCC,     /* the counter not expired: reg; the condition: mem; expired: an */
    M68KISA_TIME_SCC,      /* reg false, an true; mem + the address's own */
    M68KISA_TIME_MUL,      /* reg + 2 a bit (MULU: a 1, MULS: a change) + the address's */
    M68KISA_TIME_DIV,      /* at most reg + the address's own */
    M68KISA_TIME_BIT       /* as EA; a register's bit 16-31: 2 more */
} M68kIsaTiming;

/* What a form's operand stands for. */
typedef enum M68kIsaArg {
    M68KISA_ARG_NONE, M68KISA_ARG_EA, M68KISA_ARG_DN, M68KISA_ARG_AN, M68KISA_ARG_PD,
    M68KISA_ARG_PI, M68KISA_ARG_DI, M68KISA_ARG_IMM, M68KISA_ARG_QUICK, M68KISA_ARG_MOVEQ,
    M68KISA_ARG_TRAP, M68KISA_ARG_COUNT, M68KISA_ARG_LINK, M68KISA_ARG_LABEL,
    M68KISA_ARG_LIST, M68KISA_ARG_CCR, M68KISA_ARG_SR, M68KISA_ARG_USP
} M68kIsaArg;

/* An encoding of an operation. */
typedef struct M68kIsaForm {
    uint8_t     op;          /* M68kIsaOp */
    uint8_t     sizes;       /* bit n: M68kIsaSize n; 0: none written */
    uint8_t     args[2];     /* M68kIsaArg */
    uint16_t    modes[2];    /* an EA's modes: bit n for M68kIsaKind n */
    uint16_t    opcode;      /* its bits fixed (`mask` 1) */
    uint16_t    mask;
    uint8_t     timing;      /* M68kIsaTiming */
    uint8_t     reg[2], mem[2], an[2];   /* [0] .b and .w, [1] .l (see M68kIsaTiming) */
    const char *flags;       /* X N Z V C: '*' set by the result, '-' kept, '0', '1', 'U'
                                undefined */
} M68kIsaForm;

size_t m68kisa_form_count(void);
/* Form `i` (0 to m68kisa_form_count() - 1). */
void   m68kisa_form(size_t i, M68kIsaForm *out);

/* An exception: its vectors and its cycles from what starts it to the handler's first
 * instruction (Motorola's table: the stack's writes, the vector's read, the prefetch);
 * CHK's and a division's the instruction's whole, plus its effective address's. */
typedef struct M68kIsaException {
    const char *name;        /* "Address error" */
    uint8_t     vector;      /* its first */
    uint8_t     vectors;     /* how many */
    uint16_t    cycles;
    bool        plus_ea;     /* plus the effective address's cycles */
} M68kIsaException;

size_t                  m68kisa_exception_count(void);
/* Exception `i` (0 to m68kisa_exception_count() - 1), NULL past them. */
const M68kIsaException *m68kisa_exception(size_t i);

CORE_EXTERN_C_END

#endif /* M68KISA_M68KISA_H */
