/*
 * m6502isa/m6502isa.h - The 6502's instruction set as data (18 §2, D-109).
 *
 * One description of every opcode of the NMOS 6502 (the NES's 2A03 is
 * the same set), shared by the emulators' debuggers, the IDE and later
 * Z51's 6502 backend (14, Other CPUs), as z80isa is for the Z80:
 *
 *   - m6502isa_decode: bytes to an M6502IsaInsn (operation, addressing
 *     mode, operand, length, cycles, flow);
 *   - m6502isa_format: an M6502IsaInsn to text, in ca65's syntax;
 *   - m6502isa_encode: an M6502IsaInsn back to bytes. The encoder is the
 *     decoder inverted (m6502isa_encoder_create decodes every opcode
 *     once), so the two cannot disagree;
 *   - m6502isa_effects: the registers, flags and memory an instruction
 *     reads and writes.
 *
 * test_m6502 checks lengths, cycles, flow and effects against the
 * executor of emu/m6502; test_m6502isa checks that every instruction
 * encodes back to its bytes.
 *
 * Text: lowercase, numbers in hexadecimal with '$' ("lda #$12",
 * "sta $0400,x", "lda ($20),y"), absolute addresses with four digits, a
 * branch's operand as its target, the undocumented opcodes by ca65's
 * 6502X names (alr, anc, ane, arr, axs, dcp, isc, jam, las, lax, rla, rra,
 * sax, sha, shx, shy, slo, sre, tas; LXA is "lax #$12"), BRK with its
 * signature byte ("brk #$00": the CPU skips it).
 *
 * Thread-safety: constant data and pure functions; an encoder is
 * read-only once created.
 */
#ifndef M6502ISA_M6502ISA_H
#define M6502ISA_M6502ISA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define M6502ISA_MAX_LENGTH 3
#define M6502ISA_TEXT_SIZE  24

/* Operations, in the order of their names (m6502isa_op_name). */
typedef enum M6502IsaOp {
    M6502ISA_ADC, M6502ISA_ALR, M6502ISA_ANC, M6502ISA_AND, M6502ISA_ANE, M6502ISA_ARR,
    M6502ISA_ASL, M6502ISA_AXS, M6502ISA_BCC, M6502ISA_BCS, M6502ISA_BEQ, M6502ISA_BIT,
    M6502ISA_BMI, M6502ISA_BNE, M6502ISA_BPL, M6502ISA_BRK, M6502ISA_BVC, M6502ISA_BVS,
    M6502ISA_CLC, M6502ISA_CLD, M6502ISA_CLI, M6502ISA_CLV, M6502ISA_CMP, M6502ISA_CPX,
    M6502ISA_CPY, M6502ISA_DCP, M6502ISA_DEC, M6502ISA_DEX, M6502ISA_DEY, M6502ISA_EOR,
    M6502ISA_INC, M6502ISA_INX, M6502ISA_INY, M6502ISA_ISC, M6502ISA_JAM, M6502ISA_JMP,
    M6502ISA_JSR, M6502ISA_LAS, M6502ISA_LAX, M6502ISA_LDA, M6502ISA_LDX, M6502ISA_LDY,
    M6502ISA_LSR, M6502ISA_NOP, M6502ISA_ORA, M6502ISA_PHA, M6502ISA_PHP, M6502ISA_PLA,
    M6502ISA_PLP, M6502ISA_RLA, M6502ISA_ROL, M6502ISA_ROR, M6502ISA_RRA, M6502ISA_RTI,
    M6502ISA_RTS, M6502ISA_SAX, M6502ISA_SBC, M6502ISA_SEC, M6502ISA_SED, M6502ISA_SEI,
    M6502ISA_SHA, M6502ISA_SHX, M6502ISA_SHY, M6502ISA_SLO, M6502ISA_SRE, M6502ISA_STA,
    M6502ISA_STX, M6502ISA_STY, M6502ISA_TAS, M6502ISA_TAX, M6502ISA_TAY, M6502ISA_TSX,
    M6502ISA_TXA, M6502ISA_TXS, M6502ISA_TYA,
    M6502ISA_OP_COUNT
} M6502IsaOp;

/* Addressing modes, with the operand each has. */
typedef enum M6502IsaMode {
    M6502ISA_IMP,      /* none */
    M6502ISA_ACC,      /* A: asl a */
    M6502ISA_IMM,      /* #n */
    M6502ISA_ZP,       /* zp */
    M6502ISA_ZPX,      /* zp,x */
    M6502ISA_ZPY,      /* zp,y */
    M6502ISA_ABS,      /* abs */
    M6502ISA_ABX,      /* abs,x */
    M6502ISA_ABY,      /* abs,y */
    M6502ISA_IND,      /* (abs): jmp only */
    M6502ISA_IZX,      /* (zp,x) */
    M6502ISA_IZY,      /* (zp),y */
    M6502ISA_REL,      /* a branch: value is the absolute target */
    M6502ISA_MODE_COUNT
} M6502IsaMode;

typedef enum M6502IsaFlow {
    M6502ISA_FLOW_NEXT,      /* goes on after it */
    M6502ISA_FLOW_JUMP,      /* jmp, a branch: may go elsewhere */
    M6502ISA_FLOW_CALL,      /* jsr, brk: comes back after it */
    M6502ISA_FLOW_RETURN,    /* rts, rti */
    M6502ISA_FLOW_HALT       /* jam */
} M6502IsaFlow;

typedef struct M6502IsaInsn {
    uint8_t  op;           /* M6502IsaOp */
    uint8_t  mode;         /* M6502IsaMode */
    uint16_t value;        /* the operand: n, an address, a branch's target */
    uint8_t  length;       /* bytes */
    uint8_t  cycles;       /* without a page crossed or a branch taken; 0 for jam */
    uint8_t  cycles_max;   /* with them; = cycles if it has one timing */
    uint8_t  flow;         /* M6502IsaFlow */
    bool     documented;   /* one of the 151 documented opcodes */
    bool     has_target;   /* a jump, branch or call to a fixed address */
    uint16_t target;
} M6502IsaInsn;

/* Decodes the instruction at `address` from `code` (`avail` bytes there).
 * Returns its length, or 0 if the bytes end first. */
size_t m6502isa_decode(const uint8_t *code, size_t avail, uint16_t address, M6502IsaInsn *out);

/* Its text (M6502ISA_TEXT_SIZE is always enough); "??" for a length of 0. */
void m6502isa_format(const M6502IsaInsn *insn, char *out, size_t size);

/* Names: lowercase. The lookup takes any case and returns -1 when unknown. */
const char *m6502isa_op_name(M6502IsaOp op);
int m6502isa_op_by_name(const char *name, size_t length);

/* An addressing mode's operand length in bytes (0, 1 or 2). */
unsigned m6502isa_mode_operand_size(M6502IsaMode mode);

/* ---- Encoding -------------------------------------------------------------------- */

typedef enum M6502IsaEncodeResult {
    M6502ISA_ENCODE_OK,
    M6502ISA_ENCODE_NO_FORM,     /* no opcode has this operation and mode */
    M6502ISA_ENCODE_RANGE        /* the operand does not fit (n, zp, a branch) */
} M6502IsaEncodeResult;

typedef struct M6502IsaEncoder M6502IsaEncoder;

M6502IsaEncoder *m6502isa_encoder_create(void);
void m6502isa_encoder_destroy(M6502IsaEncoder *e);

/* Encodes `insn` (op, mode and value; a REL's value is its target) as the
 * instruction at `address`: `out` holds `*length` bytes. Where several
 * opcodes have the operation and mode, the documented one wins, then the
 * lowest (nop is EAh, sbc # is E9h, anc # is 0Bh). The mode is the
 * caller's: zero page is used only when asked. With RANGE the bytes and
 * length are there too, the value cut to its bytes (an assembler's early
 * passes go on with them); with NO_FORM `*length` is 0. */
M6502IsaEncodeResult m6502isa_encode(const M6502IsaEncoder *e, const M6502IsaInsn *insn,
                                     uint16_t address, uint8_t out[M6502ISA_MAX_LENGTH],
                                     size_t *length);

/* ---- Effects --------------------------------------------------------------------- */

#define M6502ISA_UNIT_A 0x01u
#define M6502ISA_UNIT_X 0x02u
#define M6502ISA_UNIT_Y 0x04u
#define M6502ISA_UNIT_S 0x08u

/* Flags: the bits of P (C Z I D - - V N from bit 0). */
#define M6502ISA_FLAG_C 0x01u
#define M6502ISA_FLAG_Z 0x02u
#define M6502ISA_FLAG_I 0x04u
#define M6502ISA_FLAG_D 0x08u
#define M6502ISA_FLAG_V 0x40u
#define M6502ISA_FLAG_N 0x80u
#define M6502ISA_FLAGS  0xCFu

#define M6502ISA_MEM_READ  0x01u
#define M6502ISA_MEM_WRITE 0x02u

typedef struct M6502IsaEffects {
    uint8_t reads, writes;              /* M6502ISA_UNIT_* */
    uint8_t flags_read, flags_written;
    uint8_t access;                     /* M6502ISA_MEM_* besides fetching it (the stack too) */
} M6502IsaEffects;

/* What `insn` reads and writes, whichever way a branch goes. PC is the
 * flow's business (insn->flow). ADC, SBC and their kin read D on every
 * variant (the 2A03 ignores it). */
void m6502isa_effects(const M6502IsaInsn *insn, M6502IsaEffects *out);

CORE_EXTERN_C_END

#endif /* M6502ISA_M6502ISA_H */
