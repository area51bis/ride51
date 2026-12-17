#include "ide/help/IDEHelp68000.h"

#include "m68kisa/m68kisa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Each operand as Motorola's manual writes it (M68kIsaArg); the second of two alike: [1]. */
static const char *const ARGS[][2] = {
    { "", "" },           { "<ea>", "<ea>" }, { "Dn", "Dx" },       { "An", "Ax" },
    { "-(An)", "-(Ax)" }, { "(An)+", "(Ax)+" }, { "d16(An)", "d16(An)" }, { "#n", "#n" },
    { "#q", "#q" },       { "#b", "#b" },     { "#v", "#v" },       { "#q/Dm", "#q/Dm" },
    { "#d16", "#d16" },   { "label", "label" }, { "list", "list" }, { "CCR", "CCR" },
    { "SR", "SR" },       { "USP", "USP" },
};
/* The first of two alike (Dy,Dx). */
static const char *const FIRST[] = {
    "", "<ea>", "Dy", "Ay", "-(Ay)", "(Ay)+",
};

/* The effective addresses' modes, by Motorola's names. */
static const struct {
    uint16_t    modes;
    const char *name;
} MODES[] = {
    { 0x0FFF, "all" },
    { 0x0FFD, "data" },
    { 0x07FD, "data but #n" },
    { 0x0FFC, "memory" },
    { 0x07E4, "control" },
    { 0x01FF, "alterable" },
    { 0x01FD, "data alterable" },
    { 0x01FC, "memory alterable" },
    { 0x07EC, "control, (An)+" },
    { 0x01F4, "control alterable, -(An)" },
};

static const char *modesName(uint16_t modes)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(MODES); i++) {
        if (MODES[i].modes == modes) {
            return MODES[i].name;
        }
    }
    return "";
}

/* Whether two forms are alike but in their sizes. */
static bool alike(const M68kIsaForm &a, const M68kIsaForm &b)
{
    return a.op == b.op && a.args[0] == b.args[0] && a.args[1] == b.args[1] &&
           a.modes[0] == b.modes[0] && a.modes[1] == b.modes[1] && a.timing == b.timing &&
           memcmp(a.reg, b.reg, 2) == 0 && memcmp(a.mem, b.mem, 2) == 0 &&
           memcmp(a.an, b.an, 2) == 0 && a.flags != NULL && b.flags != NULL &&
           strcmp(a.flags, b.flags) == 0;
}

static void formText(const M68kIsaForm &f, char *out, size_t size)
{
    const char *op = m68kisa_op_name((M68kIsaOp)f.op);
    bool        two = f.args[0] == f.args[1] && f.args[0] < CORE_ARRAY_COUNT(FIRST);
    size_t      n = 0;
    for (; op[n] != '\0' && n + 1 < size; n++) {
        out[n] = (char)toupper((unsigned char)op[n]);
    }
    out[n] = '\0';
    if (f.op == M68KISA_BCC || f.op == M68KISA_DBCC || f.op == M68KISA_SCC) {
        n -= 2;   /* their condition */
        n += (size_t)snprintf(out + n, size - n, "cc");
    }
    if (f.args[0] != M68KISA_ARG_NONE) {
        const char *first = two ? FIRST[f.args[0]] : ARGS[f.args[0]][0];
        n += (size_t)snprintf(out + n, size - n, " %s", first);
    }
    if (f.args[1] != M68KISA_ARG_NONE && n < size) {
        snprintf(out + n, size - n, ",%s", ARGS[f.args[1]][two ? 1 : 0]);
    }
}

static void modesText(const M68kIsaForm &f, char *out, size_t size)
{
    const char *a = modesName(f.modes[0]), *b = modesName(f.modes[1]);
    snprintf(out, size, "%s%s%s", a, *a && *b ? ", " : "", b);
}

static void sizesText(const M68kIsaForm &f, char *out, size_t size)
{
    static const char LETTERS[] = " bwl";
    bool   label = f.args[0] == M68KISA_ARG_LABEL;
    size_t n = 0;
    for (unsigned s = 1; s <= 3u && n + 1 < size; s++) {
        if (f.sizes & (1u << s)) {
            out[n++] = label && s == 1u ? 's' : LETTERS[s];
        }
    }
    out[n] = '\0';
}

/* One size's cycles ([0] .b and .w, [1] .l) by the form's timing. */
static void cyclesOfSize(const M68kIsaForm &f, unsigned l, char *out, size_t size)
{
    bool reg = (f.modes[0] | f.modes[1]) & 3u || (f.modes[0] | f.modes[1]) == 0;
    bool mem = ((f.modes[0] | f.modes[1]) & ~3u) != 0;
    bool an = f.an[l] != 0 && ((f.modes[0] | f.modes[1]) & 2u);
    switch (f.timing) {
    case M68KISA_TIME_EA:
    case M68KISA_TIME_BIT: {
        const char *bit = f.timing == M68KISA_TIME_BIT ? "+b" : "";
        if (!mem) {
            snprintf(out, size, "%u%s", f.reg[l], bit);
        } else if (!reg || (f.reg[l] == f.mem[l] && *bit == '\0')) {
            snprintf(out, size, "%u+ea", f.mem[l]);
        } else if (an) {
            snprintf(out, size, "%u, An %u, %u+ea", f.reg[l], f.an[l], f.mem[l]);
        } else {
            snprintf(out, size, "%u%s, %u+ea", f.reg[l], bit, f.mem[l]);
        }
        break;
    }
    case M68KISA_TIME_MOVE:   snprintf(out, size, "%u+ea+dst", f.reg[l]); break;
    case M68KISA_TIME_LOADM:  snprintf(out, size, "%u+ea+%ur", f.reg[l], l ? 8u : 4u); break;
    case M68KISA_TIME_STOREM: snprintf(out, size, "%u+dst+%ur", f.reg[l], l ? 8u : 4u); break;
    case M68KISA_TIME_JUMP:   snprintf(out, size, "%u+j", f.reg[l]); break;
    case M68KISA_TIME_LEA:    snprintf(out, size, "%u+k", f.reg[l]); break;
    case M68KISA_TIME_SHIFT:  snprintf(out, size, "%u+2n", f.reg[l]); break;
    case M68KISA_TIME_BRANCH:
        snprintf(out, size, "%u, not taken %u (.w %u)", f.reg[0], f.mem[0], f.an[0]);
        break;
    case M68KISA_TIME_DBCC:
        snprintf(out, size, "%u, cc true %u, expired %u", f.reg[0], f.mem[0], f.an[0]);
        break;
    case M68KISA_TIME_SCC:
        snprintf(out, size, "%u, true %u, %u+ea", f.reg[0], f.an[0], f.mem[0]);
        break;
    case M68KISA_TIME_MUL:    snprintf(out, size, "%u+2b+ea", f.reg[0]); break;
    case M68KISA_TIME_DIV:    snprintf(out, size, "%u+ea at most", f.reg[0]); break;
    default:                  snprintf(out, size, "%u", f.reg[l]); break;
    }
}

/* Its cycles: the .b and .w ones, the .l ones when they differ (alone when only .l). */
static void cyclesText(const M68kIsaForm &f, char *out, size_t size)
{
    char word[48], lng[48];
    bool small = (f.sizes & 0x06u) != 0 || f.sizes == 0, wide = (f.sizes & 0x08u) != 0;
    cyclesOfSize(f, 0, word, sizeof word);
    cyclesOfSize(f, 1, lng, sizeof lng);
    if (!small) {
        snprintf(out, size, "%s", lng);
    } else if (wide && strcmp(word, lng) != 0) {
        snprintf(out, size, "%s (.l %s)", word, lng);
    } else {
        snprintf(out, size, "%s", word);
    }
}

namespace {
struct Line {
    char form[32], modes[48], sizes[4], cycles[64];
    const char *flags;
};
}

/* The table of operation `op`'s forms: a header, then a row a form, in columns. */
static void table(int op, CoreStrBuf *out)
{
    Line   lines[16];
    size_t count = 0;
    int    widths[4] = { 4, 5, 5, 6 };
    for (size_t i = 0; i < m68kisa_form_count(); i++) {
        M68kIsaForm f;
        m68kisa_form(i, &f);
        if (f.op != op) {
            continue;
        }
        for (size_t j = i + 1; j < m68kisa_form_count(); j++) {   /* its other sizes */
            M68kIsaForm g;
            m68kisa_form(j, &g);
            if (alike(f, g)) {
                f.sizes |= g.sizes;
            }
        }
        bool repeated = false;
        for (size_t k = 0; k < i; k++) {   /* given with an earlier one */
            M68kIsaForm g;
            m68kisa_form(k, &g);
            repeated = repeated || alike(f, g);
        }
        if (repeated || count == CORE_ARRAY_COUNT(lines)) {
            continue;
        }
        Line &l = lines[count++];
        formText(f, l.form, sizeof l.form);
        modesText(f, l.modes, sizeof l.modes);
        sizesText(f, l.sizes, sizeof l.sizes);
        cyclesText(f, l.cycles, sizeof l.cycles);
        l.flags = f.flags != NULL ? f.flags : "";
        widths[0] = CORE_MAX(widths[0], (int)strlen(l.form));
        widths[1] = CORE_MAX(widths[1], (int)strlen(l.modes));
        widths[2] = CORE_MAX(widths[2], (int)strlen(l.sizes));
        widths[3] = CORE_MAX(widths[3], (int)strlen(l.cycles));
    }
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%-*s  %-*s  %-*s  %-*s  XNZVC", widths[0], "form", widths[1],
                           "modes", widths[2], "sizes", widths[3], "cycles");
    for (size_t i = 0; i < count; i++) {
        const Line &l = lines[i];
        core_strbuf_append_fmt(out, "\n%-*s  %-*s  %-*s  %-*s  %s", widths[0], l.form,
                               widths[1], l.modes, widths[2], l.sizes, widths[3], l.cycles,
                               l.flags);
    }
}

/* The exceptions' table: each one's vectors and cycles. */
static void exceptionTable(CoreStrBuf *out)
{
    int width = 9;
    for (size_t i = 0; i < m68kisa_exception_count(); i++) {
        width = CORE_MAX(width, (int)strlen(m68kisa_exception(i)->name));
    }
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%-*s  vectors  cycles", width, "exception");
    for (size_t i = 0; i < m68kisa_exception_count(); i++) {
        const M68kIsaException *e = m68kisa_exception(i);
        char vectors[16], cycles[16];
        if (e->vectors > 1) {
            snprintf(vectors, sizeof vectors, "%u-%u", e->vector, e->vector + e->vectors - 1u);
        } else {
            snprintf(vectors, sizeof vectors, "%u", e->vector);
        }
        snprintf(cycles, sizeof cycles, "%u%s", e->cycles, e->plus_ea ? "+ea" : "");
        core_strbuf_append_fmt(out, "\n%-*s  %-7s  %s", width, e->name, vectors, cycles);
    }
}

void IDEHelp68000::addForms(IDEHelpBook *book)
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    for (int i = 0; i < book->topicCount(); i++) {
        IDEHelpTopic &t = book->topicAt(i);
        int           op = m68kisa_op_by_name(t.name, strlen(t.name));
        if (strcmp(t.name, "Exceptions") == 0) {
            exceptionTable(&text);
        } else if (op >= 0) {
            table(op, &text);
        } else {
            continue;
        }
        t.forms = book->keep(core_strbuf_view(&text));
    }
    core_strbuf_fini(&text);
}
