#include "ide/help/IDEHelp65816.h"

#include "w65816isa/w65816isa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Each addressing mode's operand, as WDC's datasheet writes it. */
static const char *const OPERANDS[W65816ISA_MODE_COUNT] = {
    "", "A", "#n", "#n", "#n", "dp", "dp,X", "dp,Y", "(dp)", "(dp,X)", "(dp),Y", "[dp]",
    "[dp],Y", "sr,S", "(sr,S),Y", "abs", "abs,X", "abs,Y", "long", "long,X", "(abs)",
    "(abs,X)", "[abs]", "rel", "rell", "#sb,#db",
};

/* The immediates' extra byte when their register is 16-bit. */
static const struct {
    uint8_t     mode;
    const char *add;
} WIDE[] = {
    { W65816ISA_IMM_M, "+m" },
    { W65816ISA_IMM_X, "+x" },
};

/* What adds to the cycles, as the book's legend names it. */
static const struct {
    uint16_t    add;
    const char *text;
} ADDS[] = {
    { W65816ISA_ADD_M, "+m" },      { W65816ISA_ADD_M2, "+2m" },
    { W65816ISA_ADD_X, "+x" },      { W65816ISA_ADD_DL, "+d" },
    { W65816ISA_ADD_PAGE, "+p" },   { W65816ISA_ADD_NATIVE, "+n" },
    { W65816ISA_ADD_TAKEN, "+t" },  { W65816ISA_ADD_EMU_PAGE, "+e" },
    { W65816ISA_ADD_MOVE, "/byte" },
};

/* The flags, as the datasheet lists them. */
static const struct {
    uint8_t mask;
    char    letter;
} FLAGS[] = {
    { W65816ISA_FLAG_N, 'N' }, { W65816ISA_FLAG_V, 'V' }, { W65816ISA_FLAG_M, 'M' },
    { W65816ISA_FLAG_X, 'X' }, { W65816ISA_FLAG_D, 'D' }, { W65816ISA_FLAG_I, 'I' },
    { W65816ISA_FLAG_Z, 'Z' }, { W65816ISA_FLAG_C, 'C' },
};

/* Every operation's opcode of each mode; -1 none. */
struct Opcodes {
    int of[W65816ISA_OP_COUNT][W65816ISA_MODE_COUNT];
};

static void decode(int opcode, W65816IsaInsn *insn)
{
    const uint8_t code[W65816ISA_MAX_LENGTH] = { (uint8_t)opcode, 0, 0, 0 };
    w65816isa_decode(code, sizeof code, 0, W65816ISA_M8 | W65816ISA_X8, insn);
}

static void allOpcodes(Opcodes *o)
{
    memset(o->of, 0xFF, sizeof o->of);
    for (int opcode = 0; opcode < 256; opcode++) {
        W65816IsaInsn insn;
        decode(opcode, &insn);
        o->of[insn.op][insn.mode] = opcode;
    }
}

/* Its bytes: with 8-bit registers, and what a 16-bit one adds. */
static void bytesOf(const W65816IsaInsn &insn, char *out, size_t size)
{
    const char *add = "";
    for (size_t i = 0; i < CORE_ARRAY_COUNT(WIDE); i++) {
        add = WIDE[i].mode == insn.mode ? WIDE[i].add : add;
    }
    snprintf(out, size, "%u%s", insn.length, add);
}

static void cyclesOf(const W65816IsaInsn &insn, char *out, size_t size)
{
    size_t n = (size_t)snprintf(out, size, "%u", insn.cycles);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ADDS) && n < size; i++) {
        if (insn.cycle_adds & ADDS[i].add) {
            n += (size_t)snprintf(out + n, size - n, "%s", ADDS[i].text);
        }
    }
}

/* The table of operation `op`'s forms: a header, then a row a mode, in columns. */
static void table(const Opcodes &o, int op, CoreStrBuf *out)
{
    char name[8];
    int  width = 4, cyclesWidth = 6;
    for (size_t i = 0; i + 1 < sizeof name && w65816isa_op_name((W65816IsaOp)op)[i]; i++) {
        name[i] = (char)toupper((unsigned char)w65816isa_op_name((W65816IsaOp)op)[i]);
        name[i + 1] = 0;
    }
    for (int m = 0; m < W65816ISA_MODE_COUNT; m++) {
        W65816IsaInsn insn;
        char          cycles[32];
        if (o.of[op][m] >= 0) {
            decode(o.of[op][m], &insn);
            cyclesOf(insn, cycles, sizeof cycles);
            width = CORE_MAX(width, (int)(strlen(name) + 1 + strlen(OPERANDS[m])));
            cyclesWidth = CORE_MAX(cyclesWidth, (int)strlen(cycles));
        }
    }
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%-*s  opcode  bytes  %-*s  flags", width, "form", cyclesWidth,
                           "cycles");
    for (int m = 0; m < W65816ISA_MODE_COUNT; m++) {
        W65816IsaInsn insn;
        char          form[24], bytes[8], cycles[32], flags[CORE_ARRAY_COUNT(FLAGS) + 1];
        if (o.of[op][m] < 0) {
            continue;
        }
        decode(o.of[op][m], &insn);
        snprintf(form, sizeof form, "%s%s%s", name, OPERANDS[m][0] ? " " : "", OPERANDS[m]);
        bytesOf(insn, bytes, sizeof bytes);
        cyclesOf(insn, cycles, sizeof cycles);
        for (size_t f = 0; f < CORE_ARRAY_COUNT(FLAGS); f++) {
            flags[f] = (insn.flags & FLAGS[f].mask) ? FLAGS[f].letter : '-';
        }
        flags[CORE_ARRAY_COUNT(FLAGS)] = 0;
        core_strbuf_append_fmt(out, "\n%-*s  %02X      %-5s  %-*s  %s", width, form,
                               o.of[op][m], bytes, cyclesWidth, cycles, flags);
    }
}

void IDEHelp65816::addForms(IDEHelpBook *book)
{
    Opcodes    opcodes;
    CoreStrBuf text;
    allOpcodes(&opcodes);
    core_strbuf_init(&text);
    for (int i = 0; i < book->topicCount(); i++) {
        IDEHelpTopic &t = book->topicAt(i);
        int           op = w65816isa_op_by_name(t.name, strlen(t.name));
        if (op < 0) {
            continue;
        }
        table(opcodes, op, &text);
        t.forms = book->keep(core_strbuf_view(&text));
    }
    core_strbuf_fini(&text);
}
