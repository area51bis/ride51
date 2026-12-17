#include "ide/help/IDEHelpZ80.h"

#include "ide/help/IDEHelpForms.h"
#include "z80isa/z80isa.h"

#include <stdio.h>
#include <string.h>

/* The opcode spaces: the prefix bytes before the opcode (and a DDCB's displacement). */
static const struct {
    uint8_t bytes[3];
    int     count;
    bool    indexed;   /* only the forms of IX or IY (a DD/FD before another opcode is not one) */
} SPACES[] = {
    { { 0, 0, 0 }, 0, false },          { { 0xCB, 0, 0 }, 1, false },
    { { 0xED, 0, 0 }, 1, false },       { { 0xDD, 0, 0 }, 1, true },
    { { 0xFD, 0, 0 }, 1, true },        { { 0xDD, 0xCB, 0 }, 3, true },
    { { 0xFD, 0xCB, 0 }, 3, true },
};

/* The flags, as the manual lists them. */
static const IDEHelpFlag FLAGS[] = {
    { Z80ISA_FLAG_S, 'S' }, { Z80ISA_FLAG_Z, 'Z' }, { Z80ISA_FLAG_H, 'H' },
    { Z80ISA_FLAG_P, 'P' }, { Z80ISA_FLAG_N, 'N' }, { Z80ISA_FLAG_C, 'C' },
};

/* IY's registers as IX's. */
static Z80IsaReg asIx(Z80IsaReg r, bool *iy)
{
    static const Z80IsaReg FROM[] = { Z80ISA_REG_IY, Z80ISA_REG_IYH, Z80ISA_REG_IYL };
    static const Z80IsaReg TO[] = { Z80ISA_REG_IX, Z80ISA_REG_IXH, Z80ISA_REG_IXL };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(FROM); i++) {
        if (r == FROM[i]) {
            *iy = true;
            return TO[i];
        }
    }
    return r;
}

static bool isEightBit(Z80IsaReg r)
{
    return r >= Z80ISA_REG_A && r <= Z80ISA_REG_L;
}

/* An operand as written, and the letter that stands for it ("" none). */
static void argText(const Z80IsaInsn &insn, const Z80IsaArg &a, bool *iy, char *exact,
                    char *letter, size_t size)
{
    Z80IsaReg reg = asIx((Z80IsaReg)a.reg, iy);
    char      name[8], cond[8];
    bool      bitOp = insn.op == Z80ISA_BIT || insn.op == Z80ISA_SET || insn.op == Z80ISA_RES;
    IDEHelpForms::upper(z80isa_reg_name(reg), name, sizeof(name));
    letter[0] = 0;
    switch (a.kind) {
    case Z80ISA_ARG_REG:
        snprintf(exact, size, "%s", name);
        if (isEightBit(reg)) {
            snprintf(letter, 8, "r");
        }
        break;
    case Z80ISA_ARG_IMM8: snprintf(exact, size, "n"); break;
    case Z80ISA_ARG_IMM16: snprintf(exact, size, "nn"); break;
    case Z80ISA_ARG_REL: snprintf(exact, size, "e"); break;
    case Z80ISA_ARG_IND_REG: snprintf(exact, size, "(%s)", name); break;
    case Z80ISA_ARG_INDEX: snprintf(exact, size, "(%s+d)", name); break;
    case Z80ISA_ARG_IND_IMM: snprintf(exact, size, "(nn)"); break;
    case Z80ISA_ARG_PORT_IMM: snprintf(exact, size, "(n)"); break;
    case Z80ISA_ARG_PORT_C: snprintf(exact, size, "(C)"); break;
    case Z80ISA_ARG_COND:
        snprintf(exact, size, "%s",
                 IDEHelpForms::upper(z80isa_cond_name((Z80IsaCond)a.value), cond, sizeof(cond)));
        snprintf(letter, 8, "cc");
        break;
    case Z80ISA_ARG_NUMBER:
        snprintf(exact, size, "%d", (int)a.value);
        if (bitOp) {
            snprintf(letter, 8, "b");
        }
        break;
    case Z80ISA_ARG_VECTOR:
        snprintf(exact, size, "%02Xh", (unsigned)a.value);
        snprintf(letter, 8, "p");
        break;
    default: exact[0] = 0; break;
    }
}

/* The form of an instruction decoded. */
static void formOf(const Z80IsaInsn &insn, IDEHelpForm *f)
{
    Z80IsaEffects fx;
    memset(f, 0, sizeof(*f));
    f->op = insn.op;
    if (insn.copy_to != Z80ISA_REG_NONE) {   /* "LD B,RLC (IX+d)" */
        Z80IsaArg copy;
        copy.kind = Z80ISA_ARG_REG;
        copy.reg = insn.copy_to;
        copy.value = 0;
        argText(insn, copy, &f->alternate, f->exact[0], f->letter[0], sizeof(f->exact[0]));
    }
    for (int i = 0; i < 2 && insn.arg[i].kind != Z80ISA_ARG_NONE; i++) {
        argText(insn, insn.arg[i], &f->alternate, f->exact[i + 1], f->letter[i + 1],
                sizeof(f->exact[0]));
    }
    z80isa_effects(&insn, &fx);
    f->flags = fx.flags_written;
    f->length = insn.length;
    f->time = insn.tstates;
    f->taken = insn.tstates_taken;
}

/* Every instruction's form, in the order of the opcodes. */
static void allForms(CoreArray *out)
{
    for (size_t s = 0; s < CORE_ARRAY_COUNT(SPACES); s++) {
        for (int op = 0; op < 256; op++) {
            uint8_t    code[8] = { 0 };
            Z80IsaInsn  insn;
            IDEHelpForm f;
            memcpy(code, SPACES[s].bytes, (size_t)SPACES[s].count);
            code[SPACES[s].count] = (uint8_t)op;
            if (SPACES[s].count == 1 && SPACES[s].indexed &&
                (op == 0xCB || op == 0xDD || op == 0xED || op == 0xFD)) {
                continue;   /* other prefixes */
            }
            if (z80isa_decode(code, sizeof(code), 0, &insn) == 0 || insn.op == Z80ISA_DB) {
                continue;
            }
            formOf(insn, &f);
            bool ix = false;
            for (int k = 0; k < IDE_HELP_FORM_PARTS; k++) {
                ix = ix || strstr(f.exact[k], "IX") != NULL;
            }
            if (SPACES[s].indexed && !ix) {
                continue;   /* a prefix that changes nothing */
            }
            core_array_append(out, &f);
        }
    }
}

static const char *opName(int op)
{
    return z80isa_op_name((Z80IsaOp)op);
}

static int opByName(const char *name, size_t length)
{
    return z80isa_op_by_name(name, length);
}

void IDEHelpZ80::addForms(IDEHelpBook *book)
{
    static const IDEHelpFormStyle STYLE = {
        opName, opByName, Z80ISA_DB, "LD", "T-states", FLAGS, CORE_ARRAY_COUNT(FLAGS),
        "; IX: IY too (FD for DD), the same bytes and T-states"
    };
    CoreArray forms;
    core_array_init(&forms, sizeof(IDEHelpForm));
    allForms(&forms);
    IDEHelpForms::addForms(book, forms, STYLE);
    core_array_fini(&forms);
}
