#include "ide/help/IDEHelpZ80.h"

#include "z80isa/z80isa.h"

#include <stdio.h>
#include <string.h>

/* One instruction decoded: its operation and its operands (a DDCB form's register that also
 * gets the result first: "LD B,RLC (IX+d)"), each as written (IY as IX) and as the manual's
 * letter for what it stands for ("" when it stands for nothing else). */
enum { PARTS = 3 };

struct Z80Form {
    int     op;
    char    exact[PARTS][16];
    char    letter[PARTS][8];   /* r, cc, b, p; "" */
    int     length, tstates, taken;
    uint8_t flags;
    bool    iy;
    char    text[48];           /* as the table shows it */
};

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
static const struct {
    uint8_t mask;
    char    letter;
} FLAGS[] = {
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

/* `name` in capitals, as the manual writes registers, conditions and operations. */
static const char *upper(const char *name, char *out, size_t size)
{
    size_t i;
    for (i = 0; name[i] && i + 1 < size; i++) {
        out[i] = (char)(name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i]);
    }
    out[i] = 0;
    return out;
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
    upper(z80isa_reg_name(reg), name, sizeof(name));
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
        snprintf(exact, size, "%s", upper(z80isa_cond_name((Z80IsaCond)a.value), cond,
                                          sizeof(cond)));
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
static void formOf(const Z80IsaInsn &insn, Z80Form *f)
{
    Z80IsaEffects fx;
    memset(f, 0, sizeof(*f));
    f->op = insn.op;
    if (insn.copy_to != Z80ISA_REG_NONE) {   /* "LD B,RLC (IX+d)" */
        Z80IsaArg copy;
        copy.kind = Z80ISA_ARG_REG;
        copy.reg = insn.copy_to;
        copy.value = 0;
        argText(insn, copy, &f->iy, f->exact[0], f->letter[0], sizeof(f->exact[0]));
    }
    for (int i = 0; i < 2 && insn.arg[i].kind != Z80ISA_ARG_NONE; i++) {
        argText(insn, insn.arg[i], &f->iy, f->exact[i + 1], f->letter[i + 1],
                sizeof(f->exact[0]));
    }
    z80isa_effects(&insn, &fx);
    f->flags = fx.flags_written;
    f->length = insn.length;
    f->tstates = insn.tstates;
    f->taken = insn.tstates_taken;
}

/* Whether two forms are alike but for the operands that stand for something (the same
 * operation, bytes, T-states and flags; the same operands elsewhere). */
static bool alike(const Z80Form &a, const Z80Form &b)
{
    if (a.op != b.op || a.length != b.length || a.tstates != b.tstates || a.taken != b.taken ||
        a.flags != b.flags) {
        return false;
    }
    for (int k = 0; k < PARTS; k++) {
        if (strcmp(a.letter[k], b.letter[k]) != 0 ||
            (!a.letter[k][0] && strcmp(a.exact[k], b.exact[k]) != 0)) {
            return false;
        }
    }
    return true;
}

/* The text of `f` among `forms`: an operand that differs among the forms alike is its letter
 * (a second r is r'). */
static void writeForm(const CoreArray &forms, Z80Form *f)
{
    char op[8], part[PARTS][16];
    int  rs = 0;
    upper(z80isa_op_name((Z80IsaOp)f->op), op, sizeof(op));
    for (int k = 0; k < PARTS; k++) {
        bool varies = false;
        for (size_t i = 0; i < forms.count && f->letter[k][0] && !varies; i++) {
            const Z80Form *g = CORE_ARRAY_AT(&forms, Z80Form, i);
            varies = alike(*g, *f) && strcmp(g->exact[k], f->exact[k]) != 0;
        }
        bool r = varies && strcmp(f->letter[k], "r") == 0;
        snprintf(part[k], sizeof(part[k]), "%s",
                 !varies ? f->exact[k] : r && rs++ ? "r'" : f->letter[k]);
    }
    snprintf(f->text, sizeof(f->text), "%s%s%s%s%s%s%s%s", part[0][0] ? "LD " : "", part[0],
             part[0][0] ? "," : "", op, part[1][0] ? " " : "", part[1], part[2][0] ? "," : "",
             part[2]);
}

/* Every instruction's form, in the order of the opcodes. */
static void allForms(CoreArray *out)
{
    for (size_t s = 0; s < CORE_ARRAY_COUNT(SPACES); s++) {
        for (int op = 0; op < 256; op++) {
            uint8_t    code[8] = { 0 };
            Z80IsaInsn insn;
            Z80Form    f;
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
            for (int k = 0; k < PARTS; k++) {
                ix = ix || strstr(f.exact[k], "IX") != NULL;
            }
            if (SPACES[s].indexed && !ix) {
                continue;   /* a prefix that changes nothing */
            }
            core_array_append(out, &f);
        }
    }
}

/* The rows of instruction `op`: each form once, by its letters where they stand for several. */
static void rowsOf(CoreArray &forms, int op, CoreArray *rows, bool *iy)
{
    for (size_t i = 0; i < forms.count; i++) {
        Z80Form *f = CORE_ARRAY_AT(&forms, Z80Form, i);
        bool     dup = false;
        if (f->op != op) {
            continue;
        }
        *iy = *iy || f->iy;
        writeForm(forms, f);
        for (size_t k = 0; k < rows->count && !dup; k++) {
            const Z80Form *r = CORE_ARRAY_AT(rows, Z80Form, k);
            dup = strcmp(r->text, f->text) == 0 && r->length == f->length &&
                  r->tstates == f->tstates && r->taken == f->taken;
        }
        if (!dup) {
            core_array_append(rows, f);
        }
    }
}

/* The table: a header, then a row a form, in columns. */
static void table(const CoreArray &rows, bool iy, CoreStrBuf *out)
{
    int width = 4;
    for (size_t k = 0; k < rows.count; k++) {
        width = CORE_MAX(width, (int)strlen(CORE_ARRAY_AT(&rows, Z80Form, k)->text));
    }
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%-*s  bytes  T-states  flags", width, "form");
    for (size_t k = 0; k < rows.count; k++) {
        const Z80Form *r = CORE_ARRAY_AT(&rows, Z80Form, k);
        char           t[16], flags[8];
        if (r->taken != r->tstates) {
            snprintf(t, sizeof(t), "%d/%d", r->tstates, r->taken);
        } else {
            snprintf(t, sizeof(t), "%d", r->tstates);
        }
        for (size_t f = 0; f < CORE_ARRAY_COUNT(FLAGS); f++) {
            flags[f] = (r->flags & FLAGS[f].mask) ? FLAGS[f].letter : '-';
        }
        flags[CORE_ARRAY_COUNT(FLAGS)] = 0;
        core_strbuf_append_fmt(out, "\n%-*s  %-5d  %-8s  %s", width, r->text, r->length, t,
                               flags);
    }
    if (iy) {
        core_strbuf_append_fmt(out, "\n\n; IX: IY too (FD for DD), the same bytes and T-states");
    }
}

void IDEHelpZ80::addForms(IDEHelpBook *book)
{
    CoreArray  forms, rows;
    CoreStrBuf text;
    core_array_init(&forms, sizeof(Z80Form));
    core_array_init(&rows, sizeof(Z80Form));
    core_strbuf_init(&text);
    allForms(&forms);
    for (int i = 0; i < book->topicCount(); i++) {
        IDEHelpTopic &t = book->topicAt(i);
        int           op = z80isa_op_by_name(t.name, strlen(t.name));
        bool          iy = false;
        if (op < 0 || op == Z80ISA_DB) {
            continue;
        }
        core_array_clear(&rows);
        rowsOf(forms, op, &rows, &iy);
        table(rows, iy, &text);
        t.forms = book->keep(core_strbuf_view(&text));
    }
    core_strbuf_fini(&text);
    core_array_fini(&rows);
    core_array_fini(&forms);
}
