/*
 * w65816isa/w65816isa.h - The 65816's instruction set as data (20 §11 step 7, D-138).
 *
 * One description of every opcode of the WDC 65816, shared by the SNES's debugger and later
 * the IDE and Z51's 65816 backend (D-129), as m6502isa is the 6502's:
 *
 *   - w65816isa_decode: bytes to a W65816IsaInsn (operation, addressing mode, operand,
 *     length, flow), the immediates' widths by M and X as the caller gives them;
 *   - w65816isa_encode: a W65816IsaInsn back to bytes (Z51's assembler, D-141);
 *   - w65816isa_format: a W65816IsaInsn to text, in ca65's syntax.
 *
 * Each instruction also has its cycles (a base and what adds to it, as WDC's datasheet
 * lists them) and the flags it may change, for the IDE's help.
 *
 * test_w65816 (suite w65816_isa) checks every opcode's length, fixed target, cycles and
 * flags against the executor of emu/w65816, in emulation mode and with each width.
 *
 * Text: lowercase, numbers in hexadecimal with '$' ("lda #$12", "lda #$1234", "sta $12,s",
 * "lda [$12],y", "jml [$1234]"): the direct page with two digits, absolute addresses with
 * four, long ones with six; a branch's operand as its target in the bank; BRK, COP and WDM
 * with their signature byte ("brk #$00"); MVN and MVP with the source's bank first, each
 * an immediate ("mvn #$7e,#$7f": ca65 takes a bare number as an address, its bank 0).
 *
 * Limitations: no effects on registers yet.
 *
 * Thread-safety: constant data and pure functions.
 */
#ifndef W65816ISA_W65816ISA_H
#define W65816ISA_W65816ISA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define W65816ISA_MAX_LENGTH 4
#define W65816ISA_TEXT_SIZE  24

/* The widths the decoder takes (emulation mode: both). */
#define W65816ISA_M8 0x01u   /* the accumulator's immediates 8-bit (P's M) */
#define W65816ISA_X8 0x02u   /* the index registers' immediates 8-bit (P's X) */

/* P's flags. */
#define W65816ISA_FLAG_N 0x80u
#define W65816ISA_FLAG_V 0x40u
#define W65816ISA_FLAG_M 0x20u   /* the accumulator 8-bit */
#define W65816ISA_FLAG_X 0x10u   /* the index registers 8-bit */
#define W65816ISA_FLAG_D 0x08u
#define W65816ISA_FLAG_I 0x04u
#define W65816ISA_FLAG_Z 0x02u
#define W65816ISA_FLAG_C 0x01u

/* What adds to an instruction's base cycles (W65816IsaInsn::cycle_adds); the base is its
 * cycles with M and X 8-bit, D's low byte 0, no page crossed, a branch not taken, in
 * emulation mode. Cycles are the CPU's: each a memory access or an internal cycle. */
#define W65816ISA_ADD_M        0x001u   /* +1 with the accumulator 16-bit */
#define W65816ISA_ADD_M2       0x002u   /* +2 with the accumulator 16-bit (read-modify-write) */
#define W65816ISA_ADD_X        0x004u   /* +1 with the index registers 16-bit */
#define W65816ISA_ADD_DL       0x008u   /* +1 when D's low byte is not 0 */
#define W65816ISA_ADD_PAGE     0x010u   /* +1 when the index crosses a page, or X 16-bit */
#define W65816ISA_ADD_NATIVE   0x020u   /* +1 in native mode (the pushed or pulled bank) */
#define W65816ISA_ADD_TAKEN    0x040u   /* +1 when the branch is taken */
#define W65816ISA_ADD_EMU_PAGE 0x080u   /* +1 when a taken branch crosses a page in emulation */
#define W65816ISA_ADD_MOVE     0x100u   /* the cycles are each byte's (MVN, MVP repeat) */

/* Operations, in the order of their names (w65816isa_op_name). */
typedef enum W65816IsaOp {
    W65816ISA_ADC, W65816ISA_AND, W65816ISA_ASL, W65816ISA_BCC, W65816ISA_BCS, W65816ISA_BEQ,
    W65816ISA_BIT, W65816ISA_BMI, W65816ISA_BNE, W65816ISA_BPL, W65816ISA_BRA, W65816ISA_BRK,
    W65816ISA_BRL, W65816ISA_BVC, W65816ISA_BVS, W65816ISA_CLC, W65816ISA_CLD, W65816ISA_CLI,
    W65816ISA_CLV, W65816ISA_CMP, W65816ISA_COP, W65816ISA_CPX, W65816ISA_CPY, W65816ISA_DEC,
    W65816ISA_DEX, W65816ISA_DEY, W65816ISA_EOR, W65816ISA_INC, W65816ISA_INX, W65816ISA_INY,
    W65816ISA_JML, W65816ISA_JMP, W65816ISA_JSL, W65816ISA_JSR, W65816ISA_LDA, W65816ISA_LDX,
    W65816ISA_LDY, W65816ISA_LSR, W65816ISA_MVN, W65816ISA_MVP, W65816ISA_NOP, W65816ISA_ORA,
    W65816ISA_PEA, W65816ISA_PEI, W65816ISA_PER, W65816ISA_PHA, W65816ISA_PHB, W65816ISA_PHD,
    W65816ISA_PHK, W65816ISA_PHP, W65816ISA_PHX, W65816ISA_PHY, W65816ISA_PLA, W65816ISA_PLB,
    W65816ISA_PLD, W65816ISA_PLP, W65816ISA_PLX, W65816ISA_PLY, W65816ISA_REP, W65816ISA_ROL,
    W65816ISA_ROR, W65816ISA_RTI, W65816ISA_RTL, W65816ISA_RTS, W65816ISA_SBC, W65816ISA_SEC,
    W65816ISA_SED, W65816ISA_SEI, W65816ISA_SEP, W65816ISA_STA, W65816ISA_STP, W65816ISA_STX,
    W65816ISA_STY, W65816ISA_STZ, W65816ISA_TAX, W65816ISA_TAY, W65816ISA_TCD, W65816ISA_TCS,
    W65816ISA_TDC, W65816ISA_TRB, W65816ISA_TSB, W65816ISA_TSC, W65816ISA_TSX, W65816ISA_TXA,
    W65816ISA_TXS, W65816ISA_TXY, W65816ISA_TYA, W65816ISA_TYX, W65816ISA_WAI, W65816ISA_WDM,
    W65816ISA_XBA, W65816ISA_XCE,
    W65816ISA_OP_COUNT
} W65816IsaOp;

/* Addressing modes, with the operand each has. */
typedef enum W65816IsaMode {
    W65816ISA_IMP,       /* none */
    W65816ISA_ACC,       /* A: asl a */
    W65816ISA_IMM_M,     /* #n, 8 or 16 bits by M */
    W65816ISA_IMM_X,     /* #n, 8 or 16 bits by X */
    W65816ISA_IMM8,      /* #n: REP, SEP; BRK's, COP's and WDM's signature */
    W65816ISA_DP,        /* dp */
    W65816ISA_DPX,       /* dp,x */
    W65816ISA_DPY,       /* dp,y */
    W65816ISA_DPI,       /* (dp) */
    W65816ISA_DPIX,      /* (dp,x) */
    W65816ISA_DPIY,      /* (dp),y */
    W65816ISA_DPIL,      /* [dp] */
    W65816ISA_DPILY,     /* [dp],y */
    W65816ISA_SR,        /* sr,s */
    W65816ISA_SRIY,      /* (sr,s),y */
    W65816ISA_ABS,       /* abs; PEA's immediate */
    W65816ISA_ABX,       /* abs,x */
    W65816ISA_ABY,       /* abs,y */
    W65816ISA_LONG,      /* long */
    W65816ISA_LONGX,     /* long,x */
    W65816ISA_IND,       /* (abs): jmp */
    W65816ISA_INDX,      /* (abs,x): jmp, jsr */
    W65816ISA_INDL,      /* [abs]: jml */
    W65816ISA_REL,       /* a branch: value is the target in the bank */
    W65816ISA_RELL,      /* BRL, PER: the same, 16-bit offset */
    W65816ISA_MOVE,      /* MVN, MVP: value is the source's bank << 8 | the target's */
    W65816ISA_MODE_COUNT
} W65816IsaMode;

typedef enum W65816IsaFlow {
    W65816ISA_FLOW_NEXT,     /* goes on after it */
    W65816ISA_FLOW_JUMP,     /* jmp, jml, a branch: may go elsewhere */
    W65816ISA_FLOW_CALL,     /* jsr, jsl, brk, cop: comes back after it */
    W65816ISA_FLOW_RETURN,   /* rts, rtl, rti */
    W65816ISA_FLOW_HALT      /* stp */
} W65816IsaFlow;

typedef struct W65816IsaInsn {
    uint8_t  op;           /* W65816IsaOp */
    uint8_t  mode;         /* W65816IsaMode */
    uint8_t  length;       /* bytes */
    uint8_t  flow;         /* W65816IsaFlow */
    uint32_t value;        /* the operand: n, an address, a branch's target (16 bits) */
    bool     has_target;   /* a jump, branch or call to a fixed address */
    uint32_t target;       /* with its bank */
    uint8_t  cycles;       /* its base cycles (W65816ISA_ADD_*) */
    uint16_t cycle_adds;   /* W65816ISA_ADD_*: what adds to them */
    uint8_t  flags;        /* W65816ISA_FLAG_*: those it may change (XCE also E) */
} W65816IsaInsn;

/* Decodes the instruction at the 24-bit `address` from `code` (`avail` bytes there), its
 * immediates by `widths` (W65816ISA_M8 | W65816ISA_X8). Returns its length, or 0 if the bytes
 * end first. */
size_t w65816isa_decode(const uint8_t *code, size_t avail, uint32_t address, unsigned widths,
                        W65816IsaInsn *out);

typedef enum W65816IsaEncodeResult {
    W65816ISA_ENCODE_OK,
    W65816ISA_ENCODE_NO_FORM,   /* the operation has no such addressing mode */
    W65816ISA_ENCODE_RANGE      /* the operand does not fit (a branch too far) */
} W65816IsaEncodeResult;

/* `insn`'s op, mode and value (as w65816isa_decode gives them: a branch's target in the
 * bank, MVN's banks) as bytes into `out` (W65816ISA_MAX_LENGTH), at the 24-bit `address`,
 * its immediates by `widths`; `*length` its length. */
W65816IsaEncodeResult w65816isa_encode(const W65816IsaInsn *insn, uint32_t address,
                                       unsigned widths, uint8_t *out, size_t *length);

/* Its text (W65816ISA_TEXT_SIZE is always enough); "??" for a length of 0. */
void w65816isa_format(const W65816IsaInsn *insn, char *out, size_t size);

/* Names: lowercase. The lookup takes any case and returns -1 when unknown. */
const char *w65816isa_op_name(W65816IsaOp op);
int w65816isa_op_by_name(const char *name, size_t length);

/* An addressing mode's operand length in bytes (0 to 3; an immediate's by `widths`). */
unsigned w65816isa_mode_operand_size(W65816IsaMode mode, unsigned widths);

CORE_EXTERN_C_END

#endif /* W65816ISA_W65816ISA_H */
