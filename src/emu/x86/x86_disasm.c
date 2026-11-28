/* emu/x86/x86_disasm.c - Disassembler (see x86_disasm.h). */
#include "emu/x86/x86_disasm.h"

#include "emu/x86/x86_cpu.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct Writer {
    char  *out;
    size_t size;
    size_t length;
} Writer;

static void put(Writer *w, const char *fmt, ...) CORE_PRINTF_FMT(2, 3);

static void put(Writer *w, const char *fmt, ...)
{
    va_list args;
    int n;
    if (w->length + 1 >= w->size) {
        return;
    }
    va_start(args, fmt);
    n = vsnprintf(w->out + w->length, w->size - w->length, fmt, args);
    va_end(args);
    if (n > 0) {
        w->length += (size_t)n;
        if (w->length >= w->size) {
            w->length = w->size - 1;
        }
    }
}

/* A number in MASM style: decimal below 10, else hexadecimal with 'h' and a
 * leading 0 when it starts with a letter. */
static void put_number(Writer *w, uint32_t v)
{
    char digits[16];
    if (v < 10) {
        put(w, "%u", (unsigned)v);
        return;
    }
    snprintf(digits, sizeof(digits), "%X", (unsigned)v);
    put(w, "%s%sh", digits[0] > '9' ? "0" : "", digits);
}

static void put_signed(Writer *w, int32_t v)
{
    if (v < 0) {
        put(w, "-");
        put_number(w, (uint32_t)0 - (uint32_t)v);
    } else {
        put_number(w, (uint32_t)v);
    }
}

static const char *const REG8[8] = { "al", "cl", "dl", "bl", "ah", "ch", "dh", "bh" };
static const char *const REG16[8] = { "ax", "cx", "dx", "bx", "sp", "bp", "si", "di" };
static const char *const REG32[8] = { "eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi" };
static const char *const SEGS[8] = { "es", "cs", "ss", "ds", "fs", "gs", "?6", "?7" };

/* Size in bytes of an operand size letter (0 when it has none). */
static unsigned size_bytes(char size, bool op32)
{
    switch (size) {
    case 'b': case 'x': return 1;
    case 'w':           return 2;
    case 'd':           return 4;
    case 'v':           return op32 ? 4 : 2;
    case 'p':           return op32 ? 6 : 4;
    default:            return 0;
    }
}

static const char *reg_name(unsigned r, unsigned size)
{
    return size == 1 ? REG8[r] : size == 2 ? REG16[r] : REG32[r];
}

/* Size of a fixed register operand ("AL", "eAX", "DX"), 0 if not one. */
static unsigned fixed_reg_size(const X86Operand *o, bool op32)
{
    if (o->kind != 0 || o->fixed_length < 2) {
        return 0;
    }
    if (o->fixed[0] == 'e') {
        return op32 ? 4 : 2;
    }
    if (o->fixed[1] == 'L' || o->fixed[1] == 'H') {
        return 1;
    }
    return (o->fixed[1] == 'X') ? 2 : 0;
}

static void put_fixed(Writer *w, const X86Operand *o, bool op32)
{
    char name[8];
    size_t i, n = 0;
    if (o->fixed[0] == 'e') {
        if (op32) {
            name[n++] = 'e';
        }
        for (i = 1; i < o->fixed_length; i++) {
            name[n++] = (char)(o->fixed[i] - 'A' + 'a');
        }
    } else {
        for (i = 0; i < o->fixed_length; i++) {
            char ch = o->fixed[i];
            name[n++] = (ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
        }
    }
    name[n] = '\0';
    put(w, "%s", name);
}

static void put_memory(Writer *w, const X86Insn *in, unsigned size)
{
    static const char *const PTR[7] = { NULL, "byte", "word", NULL, "dword", NULL, "fword" };
    const char *const *regs = in->addr32 ? REG32 : REG16;
    bool any = false;
    if (size != 0 && size < CORE_ARRAY_COUNT(PTR) && PTR[size] != NULL) {
        put(w, "%s ptr ", PTR[size]);
    }
    if (in->seg_override != X86_NO_SEG) {
        put(w, "%s:", SEGS[in->seg_override]);
    }
    put(w, "[");
    if (in->base != X86_NO_REG) {
        put(w, "%s", regs[in->base]);
        any = true;
    }
    if (in->index != X86_NO_REG) {
        put(w, "%s%s", any ? "+" : "", regs[in->index]);
        if (in->scale != 0) {
            put(w, "*%u", 1u << in->scale);
        }
        any = true;
    }
    if (!any) {
        put_number(w, in->disp);
    } else if (in->disp != 0) {
        int32_t d = in->addr32 ? (int32_t)in->disp : (int16_t)in->disp;
        put(w, "%s", d < 0 ? "" : "+");
        put_signed(w, d);
    }
    put(w, "]");
}

/* True if another operand than `skip` is a register of `size` bytes. */
static bool sized_by_register(const X86Operand *ops, size_t count, size_t skip, unsigned size,
                              bool op32)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (i == skip) {
            continue;
        }
        if ((ops[i].kind == 'G' && size_bytes(ops[i].size, op32) == size) ||
            fixed_reg_size(&ops[i], op32) == size) {
            return true;
        }
    }
    return false;
}

static void put_operand(Writer *w, const X86Insn *in, const X86Operand *ops, size_t count,
                        size_t i, uint32_t next)
{
    const X86Operand *o = &ops[i];
    unsigned size = size_bytes(o->size, in->op32);
    uint32_t ip_mask = in->op32 ? 0xFFFFFFFFu : 0xFFFF;
    switch (o->kind) {
    case 0:
        put_fixed(w, o, in->op32);
        break;
    case 'E': case 'M': case 'R':
        if (in->mod == 3) {
            put(w, "%s", reg_name(in->rm, o->kind == 'R' ? 4 : size ? size : 2));
        } else {
            /* A far pointer shows its size only alone (CALL, JMP), not
             * after the register it loads (LES). */
            bool show = (o->kind == 'E' || o->kind == 'M') && size != 0 &&
                        !sized_by_register(ops, count, i, size, in->op32) &&
                        (o->size != 'p' || count == 1);
            put_memory(w, in, show ? size : 0);
        }
        break;
    case 'G':
        put(w, "%s", reg_name(in->reg, size));
        break;
    case 'S':
        put(w, "%s", SEGS[in->reg]);
        break;
    case 'C': put(w, "cr%u", in->reg); break;
    case 'D': put(w, "dr%u", in->reg); break;
    case 'T': put(w, "tr%u", in->reg); break;
    case 'I':
        if (o->size == 'x') {
            put_signed(w, (int8_t)in->imm);
        } else {
            /* The second immediate (ENTER's level) follows a first one. */
            put_number(w, (i > 0 && ops[i - 1].kind == 'I') ? in->imm2 : in->imm);
        }
        break;
    case 'J':
        put_number(w, (next + (o->size == 'b' ? (uint32_t)(int32_t)(int8_t)in->imm : in->imm)) &
                      ip_mask);
        break;
    case 'O':
        if (!sized_by_register(ops, count, i, 1, in->op32) &&
            !sized_by_register(ops, count, i, in->op32 ? 4 : 2, in->op32)) {
            put(w, "%s ptr ", size == 1 ? "byte" : size == 2 ? "word" : "dword");
        }
        if (in->seg_override != X86_NO_SEG) {
            put(w, "%s:", SEGS[in->seg_override]);
        }
        put(w, "[");
        put_number(w, in->imm);
        put(w, "]");
        break;
    case 'A':
        put_number(w, in->imm2);
        put(w, ":");
        put_number(w, in->imm);
        break;
    default:
        put(w, "?");
        break;
    }
}

/* Writes the mnemonic, choosing among "a|b" by operand or address size. */
static void put_mnemonic(Writer *w, const X86Insn *in, const char *m, size_t length)
{
    bool by_address = length > 0 && m[0] == '~';
    const char *bar;
    if (by_address) {
        m++;
        length--;
    }
    bar = memchr(m, '|', length);
    if (bar != NULL) {
        bool second = by_address ? in->addr32 : in->op32;
        if (second) {
            length -= (size_t)(bar + 1 - m);
            m = bar + 1;
        } else {
            length = (size_t)(bar - m);
        }
    }
    put(w, "%.*s", (int)length, m);
}

static bool has_memory_operand(const X86Operand *ops, size_t count, const X86Insn *in)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (ops[i].kind == 'O' || ((ops[i].kind == 'E' || ops[i].kind == 'M') && in->mod != 3)) {
            return true;
        }
    }
    return false;
}

size_t x86_disasm(const X86Decoder *d, const uint8_t *code, size_t avail, bool code32,
                  uint32_t eip, char *out, size_t out_size)
{
    Writer w;
    X86Insn in;
    X86Operand ops[X86_MAX_OPERANDS];
    X86Operand entry_ops[X86_MAX_OPERANDS];
    const char *mnemonic;
    size_t mnemonic_length, count, i;
    w.out = out;
    w.size = out_size;
    w.length = 0;
    if (out_size > 0) {
        out[0] = '\0';
    }
    if (x86_decode(d, code, avail, code32, &in) != X86_DECODE_OK) {
        put(&w, "??");
        return 0;
    }
    if (x86_insn_invalid(&in)) {
        put(&w, "(bad)");
        return in.length;
    }
    /* The primary entry gives the operands unless a group entry has its own. */
    count = x86_opmap_parse(x86_opmap[in.op].text, &mnemonic, &mnemonic_length, ops);
    if (in.def != &x86_opmap[in.op]) {
        size_t entry_count = x86_opmap_parse(in.def->text, &mnemonic, &mnemonic_length,
                                             entry_ops);
        if (entry_count > 0) {
            memcpy(ops, entry_ops, sizeof(ops));
            count = entry_count;
        }
    }
    if (in.prefixes & X86_PREFIX_LOCK) {
        put(&w, "lock ");
    }
    if (in.prefixes & X86_PREFIX_REP) {
        put(&w, in.op == 0xA6 || in.op == 0xA7 || in.op == 0xAE || in.op == 0xAF ? "repe "
                                                                                   : "rep ");
    }
    if (in.prefixes & X86_PREFIX_REPNE) {
        put(&w, "repne ");
    }
    if (in.seg_override != X86_NO_SEG && !has_memory_operand(ops, count, &in)) {
        put(&w, "%s: ", SEGS[in.seg_override]);
    }
    put_mnemonic(&w, &in, mnemonic, mnemonic_length);
    for (i = 0; i < count; i++) {
        put(&w, i == 0 ? " " : ",");
        put_operand(&w, &in, ops, count, i, eip + in.length);
    }
    return in.length;
}
