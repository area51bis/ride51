/*
 * emu/x86/x86_decode.h - Instruction decoder shared by execution and
 * disassembly.
 *
 * x86_decoder_init derives, from the opcode map (x86_opmap.h), what each
 * opcode needs: a ModR/M byte, which immediates, whether it is a prefix.
 * x86_decode then splits the bytes of one instruction into an X86Insn:
 * prefixes, the opcode (and its group entry), the parts of the effective
 * address and the immediates. It does not look at the CPU state beyond the
 * default operand and address size it is given.
 *
 * Thread-safety: a decoder is read-only after x86_decoder_init.
 */
#ifndef EMU_X86_X86_DECODE_H
#define EMU_X86_X86_DECODE_H

#include "core/defs.h"
#include "emu/x86/x86_opmap.h"

CORE_EXTERN_C_BEGIN

#define X86_MAX_INSN_LENGTH 15

#define X86_NO_REG 8      /* no base or index register */
#define X86_NO_SEG 0xFF   /* no segment override */

enum {
    X86_PREFIX_LOCK  = 0x01,
    X86_PREFIX_REP   = 0x02,   /* REP / REPE */
    X86_PREFIX_REPNE = 0x04
};

/* Immediate kinds. */
enum { X86_IMM_NONE, X86_IMM_B, X86_IMM_W, X86_IMM_V, X86_IMM_A };

/* What the decoder knows about an opcode or a group entry. */
enum {
    X86_INFO_MODRM    = 0x01,
    X86_INFO_GROUP    = 0x02,
    X86_INFO_MEM_ONLY = 0x04,   /* an M operand: the register form is invalid */
    X86_INFO_REG_ONLY = 0x08,   /* an R operand: mod is ignored (MOV CRn) */
    X86_INFO_OPERANDS = 0x10,   /* a group entry with its own operands */
    X86_INFO_SEXT     = 0x20    /* the first immediate is a byte to sign-extend (Ix, Jb) */
};

typedef struct X86OpInfo {
    uint8_t flags;
    uint8_t group;
    uint8_t imm1;
    uint8_t imm2;
} X86OpInfo;

typedef struct X86Decoder {
    uint8_t   model;         /* X86Model: opcodes of later models are invalid */
    X86OpInfo op[512];
    X86OpInfo group[X86_OPMAP_GROUPS][8];
    uint8_t   prefix[256];   /* what each byte is as a prefix (0: not one) */
} X86Decoder;

typedef struct X86Insn {
    const X86OpDef *def;       /* the entry, or the group entry; def->text NULL: invalid */
    uint16_t op;               /* 0x000-0x0FF, 0x100-0x1FF for 0F xx */
    uint8_t  length;
    uint8_t  prefixes;         /* X86_PREFIX_* */
    uint8_t  seg_override;     /* X86_NO_SEG when none */
    uint8_t  seg;              /* segment of the memory operand */
    bool     op32;             /* 32-bit operands */
    bool     addr32;           /* 32-bit addresses */
    bool     has_modrm;
    uint8_t  mod, reg, rm;
    uint8_t  base, index, scale;   /* memory operand: base + index << scale + disp */
    uint32_t disp;
    uint32_t imm;              /* sign-extended to 32 bits for Ix and Jb */
    uint32_t imm2;
} X86Insn;

typedef enum X86DecodeResult {
    X86_DECODE_OK,
    X86_DECODE_SHORT,      /* the bytes ran out before the instruction ended */
    X86_DECODE_TOO_LONG    /* more than 15 bytes */
} X86DecodeResult;

/* A decoder of `model`'s instructions (a disassembler takes the latest
 * model's, which holds every other). */
void x86_decoder_init(X86Decoder *decoder, X86Model model);

/* Decodes the instruction at `code` (`avail` bytes readable). `code32` is the
 * default operand and address size (the D bit of CS). */
X86DecodeResult x86_decode(const X86Decoder *decoder, const uint8_t *code, size_t avail,
                           bool code32, X86Insn *out);

/* True if the decoded instruction is not one of the decoder's model. */
CORE_INLINE bool x86_insn_invalid(const X86Insn *insn)
{
    return insn->def->text == NULL;
}

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_DECODE_H */
