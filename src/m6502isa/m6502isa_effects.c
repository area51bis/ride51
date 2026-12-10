/*
 * m6502isa/m6502isa_effects.c - What an instruction reads and writes: its
 * operation's units and flags, its mode's index register and memory.
 */
#include "m6502isa/m6502isa_internal.h"

void m6502isa_effects(const M6502IsaInsn *insn, M6502IsaEffects *out)
{
    static const uint8_t ACCESS[] = {
        0,                                              /* NONE */
        M6502ISA_MEM_READ,                              /* READ */
        M6502ISA_MEM_WRITE,                             /* WRITE */
        M6502ISA_MEM_READ | M6502ISA_MEM_WRITE          /* RMW */
    };
    const M6502IsaOpInfo *o = &m6502isa_ops[insn->op];
    const M6502IsaModeInfo *mode = &m6502isa_modes[insn->mode];
    out->reads = (uint8_t)(o->reads | mode->index);
    out->writes = o->writes;
    out->flags_read = o->flags_read;
    out->flags_written = o->flags_written;
    out->access = o->memory;
    if (mode->memory) {
        out->access |= ACCESS[o->access];
    } else if (insn->mode == M6502ISA_IND) {
        out->access |= M6502ISA_MEM_READ;              /* jmp (abs): its pointer */
    } else if (insn->mode == M6502ISA_ACC) {
        out->reads |= M6502ISA_UNIT_A;                 /* asl a ...: A, not memory */
        out->writes |= M6502ISA_UNIT_A;
    } else if (insn->op == M6502ISA_LAX && insn->mode == M6502ISA_IMM) {
        out->reads |= M6502ISA_UNIT_A;                 /* LXA: (A | constant) & n */
    }
}
