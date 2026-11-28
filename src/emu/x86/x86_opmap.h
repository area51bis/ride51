/*
 * emu/x86/x86_opmap.h - The opcode map of the 386 and the 486, as data.
 *
 * One table describes every opcode the way Intel's opcode map does: a
 * mnemonic and its operands in the map's notation ("add Eb,Gb"), each
 * model's cycle counts for the register and memory forms, and the first
 * model that has it (the 486's BSWAP, CMPXCHG, XADD, INVD, WBINVD, INVLPG
 * and CPUID are invalid on a 386). The decoder derives
 * from it whether a ModR/M byte and which immediates follow, the executor
 * charges its cycles and the disassembler prints it, so nothing about an
 * opcode is written twice.
 *
 * Text of an entry:
 *   NULL              invalid opcode (#UD)
 *   "!kind"           a prefix: "!seg ES", "!opsize", "!adsize", "!lock",
 *                     "!rep", "!repne", "!two" (the 0F escape)
 *   "#n operands"     group n: the ModR/M reg field selects the entry in
 *                     x86_opmap_group[n]; an entry with only a mnemonic
 *                     takes the operands written here
 *   "name operands"   an instruction; "a|b" picks a for 16-bit operands
 *                     and b for 32-bit ones, "~a|b" by address size
 * Operands: E G M R (ModR/M r/m, reg, memory only, register only), S C D T
 * (segment, control, debug, test register in reg), I (immediate), J
 * (relative), O (offset of the address size), A (far pointer); sizes b w d
 * v (16/32 by operand size), p (far pointer), a (BOUND pair), s (table
 * register), x (byte sign-extended to v). Fixed operands are registers
 * (AL, eAX, CS, DX, ...) or "1".
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_X86_X86_OPMAP_H
#define EMU_X86_X86_OPMAP_H

#include "core/defs.h"
#include "emu/x86/x86_model.h"

CORE_EXTERN_C_BEGIN

typedef struct X86OpDef {
    const char *text;
    /* per model: the register form (or the only form), the memory form */
    uint8_t     cycles[X86_MODEL_COUNT][2];
    uint8_t     model;   /* the first X86Model that has it */
} X86OpDef;

#define X86_OPMAP_GROUPS 10

/* Index 0x000-0x0FF: one-byte opcodes; 0x100-0x1FF: 0F xx. */
extern const X86OpDef x86_opmap[512];
extern const X86OpDef x86_opmap_group[X86_OPMAP_GROUPS][8];

/* One operand of an entry: a kind of the map (`kind` 'E', 'G', 'I', ...,
 * `size` 'b', 'v', ... or 0) or a fixed operand (`kind` 0, `fixed` its
 * text: "AL", "eAX", "CS", "1"). */
typedef struct X86Operand {
    char        kind;
    char        size;
    const char *fixed;
    uint8_t     fixed_length;
} X86Operand;

#define X86_MAX_OPERANDS 3

/* Splits an entry's text into its mnemonic ("add", "#1", "!seg", "a|b")
 * and its operands. Returns the number of operands. */
size_t x86_opmap_parse(const char *text, const char **mnemonic, size_t *mnemonic_length,
                       X86Operand operands[X86_MAX_OPERANDS]);

/* The HLE trap instruction (0F 3F iw), not an x86 instruction (D-004). */
#define X86_OP_HLE_TRAP 0x13F

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_OPMAP_H */
