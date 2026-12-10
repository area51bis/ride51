#include "ide/help/IDEHelp6502.h"

#include "m6502isa/m6502isa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* Each addressing mode's operand, as the datasheets write it. */
static const char *const OPERANDS[M6502ISA_MODE_COUNT] = {
    "", "A", "#n", "zp", "zp,X", "zp,Y", "abs", "abs,X", "abs,Y", "(abs)", "(zp,X)", "(zp),Y",
    "rel",
};

/* The flags, as the datasheets list them. */
static const struct {
    uint8_t mask;
    char    letter;
} FLAGS[] = {
    { M6502ISA_FLAG_N, 'N' }, { M6502ISA_FLAG_V, 'V' }, { M6502ISA_FLAG_D, 'D' },
    { M6502ISA_FLAG_I, 'I' }, { M6502ISA_FLAG_Z, 'Z' }, { M6502ISA_FLAG_C, 'C' },
};

/* Every operation's opcode of each mode: the documented one, else the first; -1 none. */
struct Opcodes {
    int  of[M6502ISA_OP_COUNT][M6502ISA_MODE_COUNT];
    bool documented[M6502ISA_OP_COUNT];   /* the operation has a documented opcode */
};

static void decode(int opcode, M6502IsaInsn *insn)
{
    const uint8_t code[M6502ISA_MAX_LENGTH] = { (uint8_t)opcode, 0, 0 };
    m6502isa_decode(code, sizeof code, 0, insn);
}

static void allOpcodes(Opcodes *o)
{
    bool kept[M6502ISA_OP_COUNT][M6502ISA_MODE_COUNT];   /* the slot's opcode documented */
    memset(o->of, 0xFF, sizeof o->of);
    memset(o->documented, 0, sizeof o->documented);
    memset(kept, 0, sizeof kept);
    for (int opcode = 0; opcode < 256; opcode++) {
        M6502IsaInsn insn;
        decode(opcode, &insn);
        if (o->of[insn.op][insn.mode] < 0 || (insn.documented && !kept[insn.op][insn.mode])) {
            o->of[insn.op][insn.mode] = opcode;
            kept[insn.op][insn.mode] = insn.documented;
        }
        o->documented[insn.op] = o->documented[insn.op] || insn.documented;
    }
}

/* Whether `op`'s form of mode `m` is shown: it has one, documented when `op` has any. */
static bool shown(const Opcodes &o, int op, int m)
{
    M6502IsaInsn insn;
    if (o.of[op][m] < 0) {
        return false;
    }
    decode(o.of[op][m], &insn);
    return insn.documented || !o.documented[op];
}

/* The table of operation `op`'s forms: a header, then a row a mode, in columns. */
static void table(const Opcodes &o, int op, CoreStrBuf *out)
{
    char name[8];
    int  width = 4;
    for (size_t i = 0; i + 1 < sizeof name && m6502isa_op_name((M6502IsaOp)op)[i]; i++) {
        name[i] = (char)toupper((unsigned char)m6502isa_op_name((M6502IsaOp)op)[i]);
        name[i + 1] = 0;
    }
    for (int m = 0; m < M6502ISA_MODE_COUNT; m++) {
        if (shown(o, op, m)) {
            width = CORE_MAX(width, (int)(strlen(name) + 1 + strlen(OPERANDS[m])));
        }
    }
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%-*s  opcode  bytes  cycles  flags", width, "form");
    for (int m = 0; m < M6502ISA_MODE_COUNT; m++) {
        M6502IsaInsn    insn;
        M6502IsaEffects effects;
        char            form[24], cycles[16], flags[CORE_ARRAY_COUNT(FLAGS) + 1];
        if (!shown(o, op, m)) {
            continue;
        }
        decode(o.of[op][m], &insn);
        m6502isa_effects(&insn, &effects);
        snprintf(form, sizeof form, "%s%s%s", name, OPERANDS[m][0] ? " " : "", OPERANDS[m]);
        if (insn.cycles == 0) {
            snprintf(cycles, sizeof cycles, "-");   /* JAM: the CPU stops */
        } else if (insn.cycles_max != insn.cycles) {
            snprintf(cycles, sizeof cycles, "%u/%u", insn.cycles, insn.cycles_max);
        } else {
            snprintf(cycles, sizeof cycles, "%u", insn.cycles);
        }
        for (size_t f = 0; f < CORE_ARRAY_COUNT(FLAGS); f++) {
            flags[f] = (effects.flags_written & FLAGS[f].mask) ? FLAGS[f].letter : '-';
        }
        flags[CORE_ARRAY_COUNT(FLAGS)] = 0;
        core_strbuf_append_fmt(out, "\n%-*s  %02X      %-5u  %-6s  %s", width, form,
                               o.of[op][m], insn.length, cycles, flags);
    }
}

void IDEHelp6502::addForms(IDEHelpBook *book)
{
    Opcodes    opcodes;
    CoreStrBuf text;
    allOpcodes(&opcodes);
    core_strbuf_init(&text);
    for (int i = 0; i < book->topicCount(); i++) {
        IDEHelpTopic &t = book->topicAt(i);
        int           op = m6502isa_op_by_name(t.name, strlen(t.name));
        if (op < 0) {
            continue;
        }
        table(opcodes, op, &text);
        t.forms = book->keep(core_strbuf_view(&text));
    }
    core_strbuf_fini(&text);
}
