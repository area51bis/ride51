#include "ide/help/IDEHelpX86.h"

#include "x86isa/x86_model.h"
#include "x86isa/x86_opmap.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WHOLE = 0 };   /* an operand of the operand size, 16 or 32 */

/* One form: its mnemonic, its operands' texts, its opcode, each model's cycles. */
struct X86Form {
    char mnemonic[12];
    char operand[X86_MAX_OPERANDS][20];
    int  operands;
    int  opcode;          /* x86_opmap's index: 0x0F00 + byte for 0F xx */
    int  group;           /* the reg field, -1: none */
    bool modrm;
    char immediates[16];  /* "ib", "iw/id", "cb"... */
    char cycles[X86_MODEL_COUNT][16];
    int  vary;            /* the operand that is one of the 8 registers by the opcode; -1 */
    int  reg;             /* which of them */
    char regKind[8];      /* what stands for them: "r8", "r16/32", "r32" */
};

/* The registers an opcode's low bits choose, in their order. */
static const struct {
    const char *names[8];
    const char *kind;
} REGISTERS[] = {
    { { "AL", "CL", "DL", "BL", "AH", "CH", "DH", "BH" }, "r8" },
    { { "eAX", "eCX", "eDX", "eBX", "eSP", "eBP", "eSI", "eDI" }, "r16/32" },
    { { "EAX", "ECX", "EDX", "EBX", "ESP", "EBP", "ESI", "EDI" }, "r32" },
};

/* `bits` 0: the operand size, either; 16 or 32: that one. */
static const char *sized(int bits, const char *both, const char *w16, const char *w32)
{
    return bits == 16 ? w16 : bits == 32 ? w32 : both;
}

/* An operand of the map as Intel's manuals write it; the opcode's bytes after it appended to
 * `imm`; whether it is in the ModR/M byte. */
static bool operandText(const X86Operand &o, int bits, char *out, size_t size, char *imm,
                        size_t immSize)
{
    static const struct {
        char        kind, size;
        const char *both, *w16, *w32, *after;
        bool        modrm;
    } KINDS[] = {
        { 'E', 'b', "r/m8", "r/m8", "r/m8", "", true },
        { 'E', 'w', "r/m16", "r/m16", "r/m16", "", true },
        { 'E', 'd', "r/m32", "r/m32", "r/m32", "", true },
        { 'E', 'v', "r/m16/32", "r/m16", "r/m32", "", true },
        { 'E', 0, "m", "m", "m", "", true },
        { 'G', 'b', "r8", "r8", "r8", "", true },
        { 'G', 'w', "r16", "r16", "r16", "", true },
        { 'G', 'd', "r32", "r32", "r32", "", true },
        { 'G', 'v', "r16/32", "r16", "r32", "", true },
        { 'M', 0, "m", "m", "m", "", true },
        { 'M', 'p', "m16:16/32", "m16:16", "m16:32", "", true },
        { 'M', 'a', "m16&16/32&32", "m16&16", "m32&32", "", true },
        { 'M', 's', "m16&32", "m16&32", "m16&32", "", true },
        { 'R', 'd', "r32", "r32", "r32", "", true },
        { 'S', 'w', "Sreg", "Sreg", "Sreg", "", true },
        { 'C', 'd', "CRn", "CRn", "CRn", "", true },
        { 'D', 'd', "DRn", "DRn", "DRn", "", true },
        { 'T', 'd', "TRn", "TRn", "TRn", "", true },
        { 'I', 'b', "imm8", "imm8", "imm8", "ib", false },
        { 'I', 'w', "imm16", "imm16", "imm16", "iw", false },
        { 'I', 'v', "imm16/32", "imm16", "imm32", "iw/id", false },
        { 'I', 'x', "imm8", "imm8", "imm8", "ib", false },
        { 'J', 'b', "rel8", "rel8", "rel8", "cb", false },
        { 'J', 'v', "rel16/32", "rel16", "rel32", "cw/cd", false },
        { 'O', 'b', "moffs8", "moffs8", "moffs8", "", false },
        { 'O', 'v', "moffs16/32", "moffs16", "moffs32", "", false },
        { 'A', 'p', "ptr16:16/32", "ptr16:16", "ptr16:32", "cd/cp", false },
    };
    if (o.kind == 0) {   /* a register, "1"; eAX: AX or EAX by the size */
        if (o.fixed[0] == 'e' && o.fixed_length == 3) {
            const char *r = o.fixed + 1;
            if (bits == 0) {
                snprintf(out, size, "%.2s/E%.2s", r, r);
            } else {
                snprintf(out, size, "%s%.2s", bits == 32 ? "E" : "", r);
            }
        } else {
            snprintf(out, size, "%.*s", (int)o.fixed_length, o.fixed);
        }
        return false;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(KINDS); i++) {
        if (KINDS[i].kind == o.kind && KINDS[i].size == o.size) {
            const char *after = KINDS[i].after;
            snprintf(out, size, "%s", sized(bits, KINDS[i].both, KINDS[i].w16, KINDS[i].w32));
            if (after[0]) {   /* "iw/id" of a 16 or 32-bit form: its own */
                const char *slash = strchr(after, '/');
                size_t      at = strlen(imm);
                if (slash != NULL && bits != 0) {
                    snprintf(imm + at, immSize - at, "%s%.*s", at ? " " : "", 2,
                             bits == 16 ? after : slash + 1);
                } else {
                    snprintf(imm + at, immSize - at, "%s%s", at ? " " : "", after);
                }
            }
            return KINDS[i].modrm;
        }
    }
    snprintf(out, size, "%c%c", o.kind, o.size ? o.size : ' ');
    return false;
}

/* Whether a mnemonic jumps only when a condition holds (its cycles: not taken / taken). */
static bool conditional(const char *m)
{
    return (m[0] == 'j' && strcmp(m, "jmp") != 0) || strncmp(m, "loop", 4) == 0;
}

/* Each model's cycles of a form: the register / the memory form, a jump's not taken / taken;
 * "-" where the model has none. */
static void cycles(const X86OpDef &def, const X86Form &f, bool rm, bool memoryOnly,
                   X86Form *out)
{
    for (int m = 0; m < X86_MODEL_COUNT; m++) {
        int r = def.cycles[m][0], mem = def.cycles[m][1];
        if (def.model > m) {
            snprintf(out->cycles[m], sizeof(out->cycles[m]), "-");
        } else if (conditional(f.mnemonic)) {
            snprintf(out->cycles[m], sizeof(out->cycles[m]), "%d/%d", r,
                     r + x86_model_info((X86Model)m)->costs.taken);
        } else if (rm && r != mem) {
            snprintf(out->cycles[m], sizeof(out->cycles[m]), "%d/%d", r, mem);
        } else {
            snprintf(out->cycles[m], sizeof(out->cycles[m]), "%d", memoryOnly ? mem : r);
        }
    }
}

/* The forms of the entry `def` (of opcode `index`; `group`: its reg field, -1 none), its
 * operands `base` when it names none (a group's), appended to `out`. */
static void addEntry(const X86OpDef &def, int index, int group, const char *base,
                     CoreArray *out)
{
    const char *mnemonic;
    size_t      length;
    X86Operand  ops[X86_MAX_OPERANDS];
    char        line[64], names[24];   /* `ops` point into `line` */
    size_t      n = x86_opmap_parse(def.text, &mnemonic, &length, ops);
    if (n == 0 && base != NULL && base[0]) {
        snprintf(line, sizeof(line), "%.*s %s", (int)length, mnemonic, base);
    } else {
        snprintf(line, sizeof(line), "%s", def.text);
    }
    n = x86_opmap_parse(line, &mnemonic, &length, ops);
    snprintf(names, sizeof(names), "%.*s", (int)length, mnemonic);
    bool byAddress = names[0] == '~';
    char *variants = names + byAddress;
    char *bar = strchr(variants, '|');
    for (int v = 0; v < (bar ? 2 : 1); v++) {
        X86Form f;
        bool    rm = false, memoryOnly = true, anyModrm = false;
        int     bits = bar && !byAddress ? (v == 0 ? 16 : 32) : WHOLE;
        memset(&f, 0, sizeof(f));
        const char *name = v == 0 ? variants : bar + 1;
        int         nameLength = bar && v == 0 ? (int)(bar - variants) : (int)strlen(name);
        snprintf(f.mnemonic, sizeof(f.mnemonic), "%.*s", nameLength, name);
        f.opcode = index;
        f.group = group;
        f.vary = -1;
        f.operands = (int)n;
        for (size_t k = 0; k < n; k++) {
            anyModrm = operandText(ops[k], bits, f.operand[k], sizeof(f.operand[k]),
                                   f.immediates, sizeof(f.immediates)) || anyModrm;
            rm = rm || ops[k].kind == 'E';
            memoryOnly = memoryOnly && ops[k].kind == 'M';
            for (size_t r = 0; ops[k].kind == 0 && r < CORE_ARRAY_COUNT(REGISTERS); r++) {
                const char *want = REGISTERS[r].names[index & 7];
                if (strlen(want) == ops[k].fixed_length &&
                    memcmp(want, ops[k].fixed, ops[k].fixed_length) == 0 && f.vary < 0) {
                    f.vary = (int)k;
                    f.reg = index & 7;
                    snprintf(f.regKind, sizeof(f.regKind), "%s", REGISTERS[r].kind);
                }
            }
        }
        f.modrm = anyModrm || group >= 0;
        cycles(def, f, rm, memoryOnly && n > 0, &f);
        core_array_append(out, &f);
    }
}

/* Every form of the map, in the order of the opcodes. */
static void allForms(CoreArray *out)
{
    for (int i = 0; i < 512; i++) {
        const X86OpDef &def = x86_opmap[i];
        if (def.text == NULL || def.text[0] == '!' || strncmp(def.text, "esc ", 4) == 0 ||
            i == X86_OP_HLE_TRAP) {
            continue;
        }
        if (def.text[0] == '#') {   /* a group: the reg field chooses */
            int         n = atoi(def.text + 1);
            const char *base = strchr(def.text, ' ');
            for (int g = 0; g < 8; g++) {
                if (x86_opmap_group[n][g].text != NULL) {
                    addEntry(x86_opmap_group[n][g], i, g, base ? base + 1 : "", out);
                }
            }
        } else {
            addEntry(def, i, -1, NULL, out);
        }
    }
}

/* Whether forms `a` and `b` are alike but for the register their opcode's low bits choose. */
static bool sameButRegister(const X86Form &a, const X86Form &b)
{
    if (strcmp(a.mnemonic, b.mnemonic) != 0 || a.operands != b.operands || a.vary != b.vary ||
        a.group != b.group || strcmp(a.immediates, b.immediates) != 0) {
        return false;
    }
    for (int m = 0; m < X86_MODEL_COUNT; m++) {
        if (strcmp(a.cycles[m], b.cycles[m]) != 0) {
            return false;
        }
    }
    for (int k = 0; k < a.operands; k++) {
        if (k != a.vary && strcmp(a.operand[k], b.operand[k]) != 0) {
            return false;
        }
    }
    return true;
}

/* A row of the table: the form as written, its opcode. */
static void rowText(const X86Form &f, bool collapsed, char *text, size_t size, char *opcode,
                    size_t opcodeSize)
{
    size_t at = (size_t)snprintf(text, size, "%s", f.mnemonic);
    for (size_t i = 0; i < at; i++) {
        text[i] = (char)(text[i] >= 'a' && text[i] <= 'z' ? text[i] - 'a' + 'A' : text[i]);
    }
    for (int k = 0; k < f.operands && at < size; k++) {
        at += (size_t)snprintf(text + at, size - at, "%s%s", k ? "," : " ",
                               collapsed && k == f.vary ? f.regKind : f.operand[k]);
    }
    int byte = f.opcode & 0xFF;
    at = (size_t)snprintf(opcode, opcodeSize, "%s%02X%s", f.opcode >= 0x100 ? "0F " : "",
                          collapsed ? byte & ~7 : byte, collapsed ? "+r" : "");
    if (f.group >= 0) {
        at += (size_t)snprintf(opcode + at, opcodeSize - at, " /%d", f.group);
    } else if (f.modrm) {
        at += (size_t)snprintf(opcode + at, opcodeSize - at, " /r");
    }
    if (f.immediates[0] && at < opcodeSize) {
        snprintf(opcode + at, opcodeSize - at, " %s", f.immediates);
    }
}

/* The table of the forms `book`'s topic `t` names: a header, a row a form (the eight of one
 * opcode's registers as one, "+r"). */
static void table(const IDEHelpBook &book, const IDEHelpTopic &t, const CoreArray &forms,
                  CoreStrBuf *out)
{
    enum { TEXT = 48, OPCODE = 32 };
    CoreArray rows;   /* char[TEXT + OPCODE + 2 * 16] */
    struct Row {
        char text[TEXT], opcode[OPCODE], cycles[X86_MODEL_COUNT][16];
    };
    int width = 4, opWidth = 6;
    core_array_init(&rows, sizeof(Row));
    for (size_t i = 0; i < forms.count; i++) {
        const X86Form *f = CORE_ARRAY_AT(&forms, X86Form, i);
        bool           collapsed = false;
        Row            r;
        if (!book.names(t, core_str_from_cstr(f->mnemonic))) {
            continue;
        }
        if (f->vary >= 0) {   /* the eight of the opcode's low bits: one row, or none */
            size_t k = 0;
            while (k < 8 && i + k < forms.count &&
                   CORE_ARRAY_AT(&forms, X86Form, i + k)->opcode == f->opcode - f->reg + (int)k &&
                   sameButRegister(*f, *CORE_ARRAY_AT(&forms, X86Form, i + k))) {
                k++;
            }
            if (f->reg == 0 && k == 8) {
                collapsed = true;
            } else if (f->reg != 0 && i >= (size_t)f->reg &&
                       CORE_ARRAY_AT(&forms, X86Form, i - (size_t)f->reg)->opcode ==
                           f->opcode - f->reg &&
                       sameButRegister(*f, *CORE_ARRAY_AT(&forms, X86Form, i - (size_t)f->reg))) {
                continue;   /* written by the first */
            }
        }
        rowText(*f, collapsed, r.text, sizeof(r.text), r.opcode, sizeof(r.opcode));
        memcpy(r.cycles, f->cycles, sizeof(r.cycles));
        width = CORE_MAX(width, (int)strlen(r.text));
        opWidth = CORE_MAX(opWidth, (int)strlen(r.opcode));
        core_array_append(&rows, &r);
    }
    core_strbuf_clear(out);
    if (rows.count > 0) {
        core_strbuf_append_fmt(out, "%-*s  %-*s  386     486", width, "form", opWidth, "opcode");
    }
    for (size_t i = 0; i < rows.count; i++) {
        const Row *r = CORE_ARRAY_AT(&rows, Row, i);
        core_strbuf_append_fmt(out, "\n%-*s  %-*s  %-6s  %s", width, r->text, opWidth, r->opcode,
                               r->cycles[0], r->cycles[1]);
    }
    core_array_fini(&rows);
}

void IDEHelpX86::addForms(IDEHelpBook *book)
{
    CoreArray  forms;
    CoreStrBuf text;
    core_array_init(&forms, sizeof(X86Form));
    core_strbuf_init(&text);
    allForms(&forms);
    for (int i = 0; i < book->topicCount(); i++) {
        table(*book, book->topic(i), forms, &text);
        if (text.len > 0) {
            book->topicAt(i).forms = book->keep(core_strbuf_view(&text));
        }
    }
    core_strbuf_fini(&text);
    core_array_fini(&forms);
}
