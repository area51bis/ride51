/*
 * sm83isa/sm83isa.h - The SM83's instruction set as data (23 §2, D-147).
 *
 * One description of every opcode and CB opcode of the SM83, the Game Boy's CPU, shared by
 * the emulator's debugger, the IDE's help and later Z51's SM83 backend, as z80isa is for
 * the Z80:
 *
 *   - sm83isa_decode: bytes to an Sm83IsaInsn (operation, operands, length, machine
 *     cycles, flow);
 *   - sm83isa_format: an Sm83IsaInsn to text, in RGBDS's syntax;
 *   - sm83isa_encode: an Sm83IsaInsn back to bytes. The encoder is the decoder inverted
 *     (sm83isa_encoder_create decodes every opcode once), so the two cannot disagree;
 *   - sm83isa_effects: the registers, flags and memory an instruction reads and writes.
 *
 * test_sm83 checks lengths, cycles, flow and effects against the executor of emu/sm83;
 * test_sm83isa checks that every instruction encodes back to its bytes.
 *
 * Text: lowercase, ", " between operands, numbers in hexadecimal with '$' and uppercase
 * digits ("ld a, $FF", "ld [$C000], a"), memory in brackets ("[hl+]", "[hl-]"), LDH by
 * its full address ("ldh [$FF44], a", "ldh a, [c]"), a relative jump's operand as its
 * target, SP's signed offset as "add sp, -$02" and "ld hl, sp+$05", STOP alone (its
 * second byte is the next instruction, as the CPU runs it), the 11 opcodes that lock the
 * CPU as "db $D3".
 *
 * Thread-safety: constant data and pure functions; an encoder is read-only once created.
 */
#ifndef SM83ISA_SM83ISA_H
#define SM83ISA_SM83ISA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SM83ISA_MAX_LENGTH 3
#define SM83ISA_TEXT_SIZE  24

/* Operations, in the order of their names (sm83isa_op_name). */
typedef enum Sm83IsaOp {
    SM83ISA_ADC, SM83ISA_ADD, SM83ISA_AND, SM83ISA_BIT, SM83ISA_CALL, SM83ISA_CCF,
    SM83ISA_CP, SM83ISA_CPL, SM83ISA_DAA, SM83ISA_DB, SM83ISA_DEC, SM83ISA_DI, SM83ISA_EI,
    SM83ISA_HALT, SM83ISA_INC, SM83ISA_JP, SM83ISA_JR, SM83ISA_LD, SM83ISA_LDH, SM83ISA_NOP,
    SM83ISA_OR, SM83ISA_POP, SM83ISA_PUSH, SM83ISA_RES, SM83ISA_RET, SM83ISA_RETI,
    SM83ISA_RL, SM83ISA_RLA, SM83ISA_RLC, SM83ISA_RLCA, SM83ISA_RR, SM83ISA_RRA, SM83ISA_RRC,
    SM83ISA_RRCA, SM83ISA_RST, SM83ISA_SBC, SM83ISA_SCF, SM83ISA_SET, SM83ISA_SLA,
    SM83ISA_SRA, SM83ISA_SRL, SM83ISA_STOP, SM83ISA_SUB, SM83ISA_SWAP, SM83ISA_XOR,
    SM83ISA_OP_COUNT
} Sm83IsaOp;

/* Registers, in the order of their names (sm83isa_reg_name); HLI and HLD only in
 * brackets: [hl+] and [hl-]. */
typedef enum Sm83IsaReg {
    SM83ISA_REG_NONE,
    SM83ISA_REG_A, SM83ISA_REG_B, SM83ISA_REG_C, SM83ISA_REG_D, SM83ISA_REG_E,
    SM83ISA_REG_H, SM83ISA_REG_L,
    SM83ISA_REG_AF, SM83ISA_REG_BC, SM83ISA_REG_DE, SM83ISA_REG_HL, SM83ISA_REG_SP,
    SM83ISA_REG_HLI, SM83ISA_REG_HLD,
    SM83ISA_REG_COUNT
} Sm83IsaReg;

/* Conditions, as the cc field encodes them. */
typedef enum Sm83IsaCond {
    SM83ISA_COND_NZ, SM83ISA_COND_Z, SM83ISA_COND_NC, SM83ISA_COND_C,
    SM83ISA_COND_COUNT
} Sm83IsaCond;

typedef enum Sm83IsaArgKind {
    SM83ISA_ARG_NONE,
    SM83ISA_ARG_REG,        /* reg */
    SM83ISA_ARG_IMM8,       /* n8: value */
    SM83ISA_ARG_IMM16,      /* n16: value */
    SM83ISA_ARG_REL,        /* jr: value is the absolute target */
    SM83ISA_ARG_IND_REG,    /* [bc] [de] [hl] [hl+] [hl-]: reg */
    SM83ISA_ARG_IND_IMM,    /* [n16]: value */
    SM83ISA_ARG_HIGH_IMM,   /* ldh's [n16]: value FF00h-FFFFh */
    SM83ISA_ARG_HIGH_C,     /* ldh's [c] */
    SM83ISA_ARG_SP_OFFSET,  /* sp+e8 of ld hl: value -128..127 */
    SM83ISA_ARG_OFFSET,     /* e8 of add sp: value -128..127 */
    SM83ISA_ARG_COND,       /* value: Sm83IsaCond */
    SM83ISA_ARG_NUMBER,     /* a bit's number, 0-7 */
    SM83ISA_ARG_VECTOR,     /* rst's address: $00, $08, ... $38 */
    SM83ISA_ARG_BYTE        /* db's byte: the opcode itself */
} Sm83IsaArgKind;

typedef struct Sm83IsaArg {
    uint8_t kind;           /* Sm83IsaArgKind */
    uint8_t reg;            /* Sm83IsaReg */
    int32_t value;
} Sm83IsaArg;

typedef enum Sm83IsaFlow {
    SM83ISA_FLOW_NEXT,      /* goes on after it */
    SM83ISA_FLOW_JUMP,      /* jp, jr: may go elsewhere */
    SM83ISA_FLOW_CALL,      /* call, rst: comes back after it */
    SM83ISA_FLOW_RETURN,    /* ret, reti */
    SM83ISA_FLOW_HALT       /* halt waits for an interrupt; db locks the CPU */
} Sm83IsaFlow;

typedef struct Sm83IsaInsn {
    uint8_t    op;             /* Sm83IsaOp */
    Sm83IsaArg arg[2];         /* kind NONE where it has fewer */
    uint8_t    length;         /* bytes */
    uint8_t    cycles;         /* machine cycles: not taken, or once */
    uint8_t    cycles_taken;   /* taken; = cycles if it has one timing */
    uint8_t    flow;           /* Sm83IsaFlow */
    bool       has_target;     /* a jump or call to a fixed address */
    uint16_t   target;
} Sm83IsaInsn;

/* Decodes the instruction at `address` from `code` (`avail` bytes there).
 * Returns its length, or 0 if the bytes end first. */
size_t sm83isa_decode(const uint8_t *code, size_t avail, uint16_t address, Sm83IsaInsn *out);

/* Its text (SM83ISA_TEXT_SIZE is always enough); "??" for a length of 0. */
void sm83isa_format(const Sm83IsaInsn *insn, char *out, size_t size);

/* Names: lowercase. The lookups take any case and return -1 when unknown. */
const char *sm83isa_op_name(Sm83IsaOp op);
const char *sm83isa_reg_name(Sm83IsaReg reg);
const char *sm83isa_cond_name(Sm83IsaCond cond);
int sm83isa_op_by_name(const char *name, size_t length);
int sm83isa_reg_by_name(const char *name, size_t length);
int sm83isa_cond_by_name(const char *name, size_t length);

/* ---- Encoding -------------------------------------------------------------------- */

typedef enum Sm83IsaEncodeResult {
    SM83ISA_ENCODE_OK,
    SM83ISA_ENCODE_NO_FORM,     /* no instruction has these operands */
    SM83ISA_ENCODE_RANGE        /* a value does not fit (n8, e8, ldh's address, jr) */
} Sm83IsaEncodeResult;

typedef struct Sm83IsaEncoder Sm83IsaEncoder;

Sm83IsaEncoder *sm83isa_encoder_create(void);
void sm83isa_encoder_destroy(Sm83IsaEncoder *e);

/* Encodes `insn` (op and args; a REL's value is its target) as the instruction at
 * `address`: `out` holds `*length` bytes. With SM83ISA_ENCODE_RANGE the bytes and length
 * are there too, the values cut to their bytes (an assembler's early passes go on with
 * them); with NO_FORM `*length` is 0. Only op and arg are read. */
Sm83IsaEncodeResult sm83isa_encode(const Sm83IsaEncoder *e, const Sm83IsaInsn *insn,
                                   uint16_t address, uint8_t out[SM83ISA_MAX_LENGTH],
                                   size_t *length);

/* ---- Effects --------------------------------------------------------------------- */

/* Units an instruction reads or writes (F is in flags_read/flags_written). */
#define SM83ISA_UNIT_A   0x01u
#define SM83ISA_UNIT_B   0x02u
#define SM83ISA_UNIT_C   0x04u
#define SM83ISA_UNIT_D   0x08u
#define SM83ISA_UNIT_E   0x10u
#define SM83ISA_UNIT_H   0x20u
#define SM83ISA_UNIT_L   0x40u
#define SM83ISA_UNIT_SP  0x80u
#define SM83ISA_UNIT_IME 0x100u

/* Flags: the bits of F (C H N Z from bit 4). */
#define SM83ISA_FLAG_C 0x10u
#define SM83ISA_FLAG_H 0x20u
#define SM83ISA_FLAG_N 0x40u
#define SM83ISA_FLAG_Z 0x80u
#define SM83ISA_FLAGS  0xF0u

#define SM83ISA_MEM_READ  0x01u
#define SM83ISA_MEM_WRITE 0x02u

typedef struct Sm83IsaEffects {
    uint16_t reads, writes;           /* SM83ISA_UNIT_* */
    uint8_t  flags_read, flags_written;
    uint8_t  access;                  /* SM83ISA_MEM_* besides fetching it (the stack too) */
} Sm83IsaEffects;

/* What `insn` reads and writes, whichever way a condition goes (a register written only
 * when a branch is taken counts as written). PC is the flow's business (insn->flow). */
void sm83isa_effects(const Sm83IsaInsn *insn, Sm83IsaEffects *out);

/* The units of a register (a pair gives both halves; AF gives A, its F is flags; HLI and
 * HLD give H and L). */
uint16_t sm83isa_reg_units(Sm83IsaReg reg);

CORE_EXTERN_C_END

#endif /* SM83ISA_SM83ISA_H */
