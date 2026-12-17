#include "ide/help/IDEHelpSm83.h"

#include "ide/help/IDEHelpForms.h"
#include "sm83isa/sm83isa.h"

#include <stdio.h>
#include <string.h>

/* The flags, as RGBDS's manual lists them. */
static const IDEHelpFlag FLAGS[] = {
    { SM83ISA_FLAG_Z, 'Z' }, { SM83ISA_FLAG_N, 'N' }, { SM83ISA_FLAG_H, 'H' },
    { SM83ISA_FLAG_C, 'C' },
};

/* An operand as written, and the letter that stands for it ("" none). */
static void argText(const Sm83IsaArg &a, char *exact, char *letter, size_t size)
{
    char name[8];
    IDEHelpForms::upper(a.kind == SM83ISA_ARG_COND ? sm83isa_cond_name((Sm83IsaCond)a.value)
                                                   : sm83isa_reg_name((Sm83IsaReg)a.reg),
                        name, sizeof(name));
    letter[0] = 0;
    switch (a.kind) {
    case SM83ISA_ARG_REG:
        snprintf(exact, size, "%s", name);
        if (a.reg >= SM83ISA_REG_A && a.reg <= SM83ISA_REG_L) {
            snprintf(letter, 8, "r8");
        }
        break;
    case SM83ISA_ARG_IMM8: snprintf(exact, size, "n8"); break;
    case SM83ISA_ARG_IMM16: snprintf(exact, size, "n16"); break;
    case SM83ISA_ARG_REL:
    case SM83ISA_ARG_OFFSET: snprintf(exact, size, "e8"); break;
    case SM83ISA_ARG_SP_OFFSET: snprintf(exact, size, "SP+e8"); break;
    case SM83ISA_ARG_IND_REG: snprintf(exact, size, "[%s]", name); break;
    case SM83ISA_ARG_IND_IMM:
    case SM83ISA_ARG_HIGH_IMM: snprintf(exact, size, "[n16]"); break;
    case SM83ISA_ARG_HIGH_C: snprintf(exact, size, "[C]"); break;
    case SM83ISA_ARG_COND:
        snprintf(exact, size, "%s", name);
        snprintf(letter, 8, "cc");
        break;
    case SM83ISA_ARG_NUMBER:
        snprintf(exact, size, "%d", (int)a.value);
        snprintf(letter, 8, "u3");
        break;
    case SM83ISA_ARG_VECTOR:
        snprintf(exact, size, "$%02X", (unsigned)a.value);
        snprintf(letter, 8, "vec");
        break;
    default: exact[0] = 0; break;
    }
}

/* Every instruction's form, in the order of the opcodes (then the CB opcodes). */
static void allForms(CoreArray *out)
{
    for (int code = 0; code < 0x200; code++) {
        const uint8_t bytes[SM83ISA_MAX_LENGTH] = {
            (uint8_t)(code < 0x100 ? code : 0xCB), (uint8_t)(code & 0xFF), 0
        };
        Sm83IsaInsn    insn;
        Sm83IsaEffects fx;
        IDEHelpForm    f;
        if (code == 0xCB || sm83isa_decode(bytes, sizeof(bytes), 0, &insn) == 0 ||
            insn.op == SM83ISA_DB) {
            continue;
        }
        memset(&f, 0, sizeof(f));
        f.op = insn.op;
        for (int i = 0; i < 2 && insn.arg[i].kind != SM83ISA_ARG_NONE; i++) {
            argText(insn.arg[i], f.exact[i + 1], f.letter[i + 1], sizeof(f.exact[0]));
        }
        sm83isa_effects(&insn, &fx);
        f.flags = fx.flags_written;
        f.length = insn.length;
        f.time = insn.cycles;
        f.taken = insn.cycles_taken;
        core_array_append(out, &f);
    }
}

static const char *opName(int op)
{
    return sm83isa_op_name((Sm83IsaOp)op);
}

static int opByName(const char *name, size_t length)
{
    return sm83isa_op_by_name(name, length);
}

void IDEHelpSm83::addForms(IDEHelpBook *book)
{
    static const IDEHelpFormStyle STYLE = {
        opName, opByName, SM83ISA_DB, NULL, "cycles", FLAGS, CORE_ARRAY_COUNT(FLAGS), NULL
    };
    CoreArray forms;
    core_array_init(&forms, sizeof(IDEHelpForm));
    allForms(&forms);
    IDEHelpForms::addForms(book, forms, STYLE);
    core_array_fini(&forms);
}
