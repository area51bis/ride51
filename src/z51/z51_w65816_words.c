/*
 * z51/z51_w65816_words.c - The 65816's words (D-141): the 6502's generator's byte pairs made
 * operations of 16 bits.
 *
 * The 6502's code works a word a byte at a time: the low byte's instructions, then the same on
 * the high byte (`lda a / adc b / sta c`, then `lda a+1 / adc b+1 / sta c+1`). On the 65816
 * such a pair is one instruction with A of 16 bits, between REP #20h and SEP #20h. The forms
 * (each a table row): the lanes (loads, stores, additions, subtractions, logic, an immediate's
 * bytes, a pointer's with Y's offsets), shifts, an increment or a decrement, a pointer moved on,
 * comparisons for equality, an unsigned comparison, a test for zero. A pair is made one only
 * where what differs after it is not read: A (its low byte the low byte's result, not the
 * high's), Z (the word's, not the high byte's), N where it is not bit 15, Y where its offsets
 * differ, C where the high byte's work left another. A is 8 bits at every label, branch, call and
 * return: forms next to each other with only instructions between that A's width does not change
 * (X's and Y's, CLC, SEC) share one REP and one SEP. A group is made only when it gains by the
 * program's optimization: its instructions' cycles and bytes as assembled (w65816isa), the
 * 16-bit ones' one more cycle and an immediate's byte, the REP and SEP's 6 cycles and 4 bytes.
 *
 * It runs once the program is assembled (its addresses known: the direct page's or not), before
 * the branches are made short; the program's own assembly is left as it is.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"
#include "w65816isa/w65816isa.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- the lines */

#define TEXT_MAX 160   /* an operand's or a label's text */

/* a, b and c joined (core_alloc) */
static char *join3(const char *a, const char *b, const char *c)
{
    size_t na = strlen(a), nb = strlen(b), nc = strlen(c);
    char *t = core_alloc(na + nb + nc + 1);
    memcpy(t, a, na), memcpy(t + na, b, nb), memcpy(t + na + nb, c, nc + 1);
    return t;
}

/* What a line reads or writes: A, Y, the flags */
enum { RA = 1, RY = 2, RC = 4, RZ = 8, RN = 16, RV = 32 };
enum { K_PLAIN, K_BRANCH, K_JUMP, K_CALL, K_RETURN, K_STOP };

static const struct {
    char mn[4];
    uint8_t reads, writes, kind;
} INSNS[] = {
    { "lda", 0, RA | RZ | RN, K_PLAIN },        { "ldx", 0, RZ | RN, K_PLAIN },
    { "ldy", 0, RY | RZ | RN, K_PLAIN },        { "sta", RA, 0, K_PLAIN },
    { "stx", 0, 0, K_PLAIN },                   { "sty", RY, 0, K_PLAIN },
    { "stz", 0, 0, K_PLAIN },                   { "adc", RA | RC, RA | RC | RZ | RN | RV, K_PLAIN },
    { "sbc", RA | RC, RA | RC | RZ | RN | RV, K_PLAIN },
    { "and", RA, RA | RZ | RN, K_PLAIN },       { "ora", RA, RA | RZ | RN, K_PLAIN },
    { "eor", RA, RA | RZ | RN, K_PLAIN },       { "cmp", RA, RC | RZ | RN, K_PLAIN },
    { "cpx", 0, RC | RZ | RN, K_PLAIN },        { "cpy", RY, RC | RZ | RN, K_PLAIN },
    { "bit", RA, RZ | RN | RV, K_PLAIN },       { "asl", 0, RC | RZ | RN, K_PLAIN },
    { "lsr", 0, RC | RZ | RN, K_PLAIN },        { "rol", RC, RC | RZ | RN, K_PLAIN },
    { "ror", RC, RC | RZ | RN, K_PLAIN },       { "inc", 0, RZ | RN, K_PLAIN },
    { "dec", 0, RZ | RN, K_PLAIN },             { "tax", RA, RZ | RN, K_PLAIN },
    { "tay", RA, RY | RZ | RN, K_PLAIN },       { "txa", 0, RA | RZ | RN, K_PLAIN },
    { "tya", RY, RA | RZ | RN, K_PLAIN },       { "pha", RA, 0, K_PLAIN },
    { "pla", 0, RA | RZ | RN, K_PLAIN },        { "phx", 0, 0, K_PLAIN },
    { "plx", 0, RZ | RN, K_PLAIN },             { "phy", RY, 0, K_PLAIN },
    { "ply", 0, RY | RZ | RN, K_PLAIN },        { "clc", 0, RC, K_PLAIN },
    { "sec", 0, RC, K_PLAIN },                  { "clv", 0, RV, K_PLAIN },
    { "inx", 0, RZ | RN, K_PLAIN },             { "iny", RY, RY | RZ | RN, K_PLAIN },
    { "dex", 0, RZ | RN, K_PLAIN },             { "dey", RY, RY | RZ | RN, K_PLAIN },
    { "nop", 0, 0, K_PLAIN },                   { "bcc", RC, 0, K_BRANCH },
    { "bcs", RC, 0, K_BRANCH },                 { "beq", RZ, 0, K_BRANCH },
    { "bne", RZ, 0, K_BRANCH },                 { "bmi", RN, 0, K_BRANCH },
    { "bpl", RN, 0, K_BRANCH },                 { "bvc", RV, 0, K_BRANCH },
    { "bvs", RV, 0, K_BRANCH },                 { "bra", 0, 0, K_JUMP },
    { "jmp", 0, 0, K_JUMP },                   { "jsr", 0, RA | RY | RC | RZ | RN | RV, K_CALL },
    { "rts", 0, 0, K_RETURN },
};

/* Instructions A's width does not change: those between two forms that share a REP and SEP */
static const char *const ANY_WIDTH[] = { "ldx", "ldy", "stx", "sty", "inx", "iny", "dex",
                                         "dey", "cpx", "cpy", "clc", "sec", "tax", "tay" };

/* A line's instruction: its mnemonic and operand ("" none); false for a label, a comment, a line
 * with a comment after it or of more than one instruction */
typedef struct Insn {
    char mn[4];
    const char *ops;
} Insn;

static bool insn_of(const char *l, Insn *in)
{
    if (!l || l[0] != '\t' || strchr(l, ';') || strchr(l, '\n')) {
        return false;
    }
    size_t n = 0;
    while (n < 3 && isalpha((unsigned char)l[1 + n])) {
        in->mn[n] = l[1 + n];
        n++;
    }
    in->mn[n] = 0;
    if (n != 3 || (l[4] != ' ' && l[4] != 0)) {
        return false;
    }
    in->ops = l[4] ? l + 5 : "";
    return true;
}

static bool is(const Insn *in, const char *mn)
{
    return !strcmp(in->mn, mn);
}

/* What the line does (INSNS's row; a shift, increment or decrement of A reads and writes A, an
 * operand through Y reads Y); K_STOP for what is not known */
static int effects_of(const char *l, unsigned *reads, unsigned *writes)
{
    Insn in;
    char mn[4];
    const char *ops;
    if (l && l[0] == '\t' && strlen(l) >= 4) {   /* (a comment after it does not matter) */
        memcpy(mn, l + 1, 3), mn[3] = 0;
        ops = l[4] == ' ' ? l + 5 : "";
        snprintf(in.mn, sizeof in.mn, "%s", mn);
        in.ops = ops;
    } else {
        return K_STOP;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(INSNS); i++) {
        if (is(&in, INSNS[i].mn)) {
            bool acc = (!*ops || !strncmp(ops, "a", 2) || ops[0] == ';' || ops[0] == '\t') &&
                       strchr("ailr", in.mn[0]) && !is(&in, "inx") && !is(&in, "iny");
            *reads = INSNS[i].reads | (strstr(ops, ",y") ? RY : 0u);
            *writes = INSNS[i].writes;
            if (acc && (is(&in, "asl") || is(&in, "lsr") || is(&in, "rol") || is(&in, "ror") ||
                        is(&in, "inc") || is(&in, "dec"))) {
                *reads |= RA, *writes |= RA;
            }
            return INSNS[i].kind == K_JUMP && ops[0] == '(' ? K_STOP : INSNS[i].kind;
        }
    }
    return K_STOP;
}

/* The line a branch or jump at line i goes to (`$+5`: past the JMP after it); -1 not known */
static int target_of(Z51Lines *L, int i, const char *ops)
{
    char name[TEXT_MAX];
    size_t n = strcspn(ops, " \t;");
    if (!strncmp(ops, "$+5", 3) && n == 3) {
        int j = z51_next_line(L, i);
        return j < 0 ? -1 : z51_next_line(L, j);
    }
    if (n == 0 || n >= sizeof name) {
        return -1;
    }
    memcpy(name, ops, n), name[n] = 0;
    return z51_find_label_line(L, name);
}

typedef struct Words {
    Z51 *r;
    Z51Lines *L;
    bool *own;
    int *cycles, *bytes;   /* by line: as assembled, A and X 8 bits; -1 not known */
    bool *imm;             /* by line: an immediate of A's (one more byte with 16 bits) */
    int *extra;            /* by line: the cycles A of 16 bits adds */
    const Z51Fn **fn;      /* by line: the function it is in; NULL none */
} Words;

/* What a call reads: a Z51 function its parameters in A, AX or Y; the runtime's word routines
 * and halt() nothing; the rest (byte routines, assembly) all. (It leaves A, Y and the flags
 * changed.) */
static unsigned call_reads(const Z51 *r, const char *target)
{
    static const char *const NONE[] = { "@mul16", "@div16",  "@div16s",  "@mulfix",
                                        "@mulsfix", "@divfix", "@divsfix", "@halt" };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(NONE); i++) {   /* (or the interrupt's copy, @i...) */
        if (!strcmp(target, NONE[i]) || (!strncmp(target, "@i", 2) && !strcmp(target + 2,
                                                                               NONE[i] + 1))) {
            return 0;
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        const Z51Fn *f = r->fns[i];
        unsigned reads = 0;
        if (strcmp(f->s->label, target)) {
            continue;
        }
        if (f->is_asm || f->external) {
            break;
        }
        for (int k = 0; k < f->nparams; k++) {
            int reg = f->params[k].reg;
            reads |= reg == Z51_R_A || reg == Z51_R_AX ? RA : reg == Z51_R_Y ? RY : 0u;
        }
        return reads;
    }
    return RA | RY | RC | RZ | RN | RV;
}

/* Whether what `need` names is written before it is read from line i on, on every path (`depth`
 * branches and jumps followed at most): not when a return or the program's assembly comes
 * first */
/* What a function's RTS gives back: its result's register or flag */
static unsigned result_reads(const Z51Fn *f)
{
    if (!f || f->rtype == Z51_T_VOID) {
        return f ? 0u : RA | RY | RC | RZ | RN | RV;
    }
    switch (f->rreg) {
    case Z51_R_X: return 0;
    case Z51_R_Y: return RY;
    case Z51_F_CARRY: return RC;
    case Z51_F_ZERO: return RZ;
    default: return RA;
    }
}

static bool dead_from(Words *w, int i, unsigned need, int depth)
{
    Z51Lines *L = w->L;
    const bool *own = w->own;
    for (; i >= 0 && i < L->n; i = z51_next_line(L, i)) {
        const char *l = L->text[i];
        unsigned reads = 0, writes = 0;
        if (!l || z51_is_comment(l) || z51_is_label(l)) {
            continue;
        }
        int kind = own[i] ? K_STOP : effects_of(l, &reads, &writes);
        if (kind == K_CALL) {
            return !(call_reads(L->r, l + 5) & need);
        }
        if (kind == K_RETURN) {
            return !(result_reads(w->fn[i]) & need);
        }
        if (kind == K_STOP || (reads & need)) {
            return false;
        }
        if (kind == K_BRANCH || kind == K_JUMP) {
            int to = target_of(L, i, l + 5);
            if (to < 0 || depth == 0) {
                return false;
            }
            if (kind == K_JUMP) {
                return dead_from(w, to, need, depth - 1);
            }
            if (!dead_from(w, to, need, depth - 1)) {
                return false;
            }
        }
        need &= ~writes;
        if (!need) {
            return true;
        }
    }
    return false;
}

/* A branch at line i, short (`bne x`) or long (`beq $+5` / `jmp x`): its condition as taken
 * ("ne"), its target's text, the line after it */
typedef struct Branch {
    char cond[3];
    char to[TEXT_MAX];
    int after;
} Branch;

static const char *const OPPOSITE[][2] = { { "cc", "cs" }, { "eq", "ne" }, { "mi", "pl" },
                                           { "vc", "vs" } };

static bool branch_at(Z51Lines *L, int i, Branch *b)
{
    Insn in, jmp;
    if (i < 0 || !insn_of(L->text[i], &in) || in.mn[0] != 'b' || is(&in, "bit") ||
        is(&in, "bra")) {
        return false;
    }
    const char *cc = in.mn + 1;
    int j = z51_next_line(L, i);
    if (!strcmp(in.ops, "$+5")) {
        if (j < 0 || !insn_of(L->text[j], &jmp) || !is(&jmp, "jmp")) {
            return false;
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(OPPOSITE); k++) {
            int side = !strcmp(cc, OPPOSITE[k][0]) ? 1 : !strcmp(cc, OPPOSITE[k][1]) ? 0 : -1;
            if (side >= 0) {
                cc = OPPOSITE[k][side];
                break;
            }
        }
        snprintf(b->to, sizeof b->to, "%s", jmp.ops);
        b->after = z51_next_line(L, j);
    } else {
        snprintf(b->to, sizeof b->to, "%s", in.ops);
        b->after = j;
    }
    b->cond[0] = cc[0], b->cond[1] = cc[1], b->cond[2] = 0;
    return true;
}

/* Whether line i is label `name` */
static bool label_is(Z51Lines *L, int i, const char *name)
{
    size_t n = strlen(name);
    return i >= 0 && L->text[i] && !strncmp(L->text[i], name, n) && L->text[i][n] == ':' &&
           !L->text[i][n + 1];
}

/* ---------------------------------------------------------------- operands */

/* A memory operand: base + off (the runtime's @r1-@r7 as @r0's bytes), its index ('x', 'y'),
 * through a pointer ((p),y) */
typedef struct Mem {
    char base[TEXT_MAX];
    int off;
    char index;
    bool ptr;
} Mem;

static bool mem_of(const char *ops, Mem *m)
{
    char t[TEXT_MAX];
    size_t n = strlen(ops);
    if (!n || ops[0] == '#' || n >= sizeof t) {
        return false;
    }
    memcpy(t, ops, n + 1);
    m->index = 0, m->ptr = false, m->off = 0;
    if (t[0] == '(') {
        if (n < 5 || strcmp(t + n - 3, "),y")) {
            return false;
        }
        t[n - 3] = 0;
        memmove(t, t + 1, n - 3);
        m->ptr = true;
    } else if (n > 2 && t[n - 2] == ',' && (t[n - 1] == 'x' || t[n - 1] == 'y')) {
        m->index = t[n - 1];
        t[n - 2] = 0;
    }
    char *plus = strrchr(t, '+'), *end;
    if (plus && plus > t) {
        long v = strtol(plus + 1, &end, 10);
        if (!*end && end != plus + 1) {
            m->off = (int)v;
            *plus = 0;
        }
    }
    if (t[0] == '@' && t[1] == 'r' && t[2] >= '0' && t[2] <= '7' && !t[3]) {
        m->off += t[2] - '0';
        t[2] = 0;
    }
    if (strpbrk(t, "(),")) {
        return false;
    }
    snprintf(m->base, sizeof m->base, "%s", t);
    return true;
}

/* Whether b is the byte after a (the same place's high byte) */
static bool high_of(const char *a, const char *b)
{
    Mem x, y;
    return mem_of(a, &x) && mem_of(b, &y) && !strcmp(x.base, y.base) && x.index == y.index &&
           x.ptr == y.ptr && y.off == x.off + (x.ptr ? 0 : 1);
}

/* A decimal number's value (the generator's immediates); false when it is not one */
static bool number_of(const char *s, int *v)
{
    char *end;
    long n = strtol(s, &end, 10);
    if (end == s || *end || n < 0 || n > 0xFFFF) {
        return false;
    }
    *v = (int)n;
    return true;
}

/* An immediate's low and high bytes as one of 16 bits (`#lo` and `#hi`; `#<(e)` and `#>(e)`):
 * its text in out, false when they are not a word's */
static bool word_immediate(const char *lo, const char *hi, char *out, size_t cap)
{
    int a, b;
    if (lo[0] != '#' || hi[0] != '#') {
        return false;
    }
    if (number_of(lo + 1, &a) && number_of(hi + 1, &b) && a < 256 && b < 256) {
        snprintf(out, cap, "#%d", b << 8 | a);
        return true;
    }
    if (lo[1] == '<' && hi[1] == '>' && !strcmp(lo + 2, hi + 2)) {
        snprintf(out, cap, "#%s", lo + 2);
        return true;
    }
    return false;
}

/* ---------------------------------------------------------------- the forms */

#define MAX_LINES 32

/* A form found: each of its lines' new text (NULL dropped; KEPT as it is) from `first` to
 * `last`, its lines of 16 bits from `wide` to `narrow` (REP before, SEP after), what it saves
 * before the REP and SEP */
typedef struct Form {
    int first, last, wide, narrow;
    int lines[MAX_LINES];
    char *text[MAX_LINES];
    int n;
    int cycles, bytes;
} Form;

static char KEPT[] = "";


/* The form's line `i` made `text` (KEPT, NULL, or a copy) */
static void form_line(Form *f, int i, const char *text)
{
    if (f->n < MAX_LINES) {
        f->lines[f->n] = i;
        f->text[f->n++] = text && text != KEPT ? core_str_dup(text) : (char *)text;
    }
}

static void form_free(Form *f)
{
    for (int k = 0; k < f->n; k++) {
        if (f->text[k] && f->text[k] != KEPT) {
            core_free(f->text[k]);
        }
    }
    f->n = 0;
}

/* Line i dropped: its cycles and bytes saved */
static void drop(Words *w, Form *f, int i)
{
    form_line(f, i, NULL);
    f->cycles += w->cycles[i], f->bytes += w->bytes[i];
}

/* Line i dropped, one that seldom runs (a high byte's work after a branch round it): its bytes
 * saved, not its cycles */
static void drop_rare(Words *w, Form *f, int i)
{
    form_line(f, i, NULL);
    f->bytes += w->bytes[i];
}

/* A branch's lines (one, or two in its long form) from `from` to before `to` dropped: a short
 * branch's 2 cycles and 2 bytes saved (what it is once relaxed, not taken) */
static void drop_branch(Words *w, Form *f, int from, int to)
{
    for (int l = from; l >= 0 && l < to; l = z51_next_line(w->L, l)) {
        form_line(f, l, NULL);
    }
    f->cycles += 2, f->bytes += 2;
}

/* Line i made of 16 bits (`mn` its mnemonic, `ops` its operand; NULL its own): what that costs */
static void widen_as(Words *w, Form *f, int i, const char *mn, const char *ops)
{
    Insn in;
    char buf[TEXT_MAX + 16];
    insn_of(w->L->text[i], &in);
    if (mn || ops) {
        snprintf(buf, sizeof buf, "\t%s %s", mn ? mn : in.mn, ops ? ops : in.ops);
    } else {
        snprintf(buf, sizeof buf, "%s", w->L->text[i]);
    }
    form_line(f, i, buf);
    f->cycles -= w->extra[i];
    f->bytes -= w->imm[i] ? 1 : 0;
}

static void widen(Words *w, Form *f, int i, const char *ops)
{
    widen_as(w, f, i, NULL, ops);
}

/* Lines from i on that are instructions (no label, comment or own line between): up to max */
static int run_of(Words *w, int i, int *idx, Insn *ins, int max)
{
    int n = 0;
    for (int j = i; j >= 0 && n < max; j = z51_next_line(w->L, j)) {
        if (w->own[j] || !insn_of(w->L->text[j], &ins[n]) || w->cycles[j] < 0) {
            break;
        }
        idx[n++] = j;
    }
    return n;
}

/* The lanes: the low byte's instructions, then the same on the high byte (loads, stores,
 * additions and subtractions after their CLC or SEC, logic; Y's offsets through a pointer) */
static const char *const LANE_OPS[] = { "lda", "sta", "adc", "sbc", "and", "ora", "eor",
                                        "ldy" };

static bool lane_op(const Insn *in)
{
    for (size_t k = 0; k < CORE_ARRAY_COUNT(LANE_OPS); k++) {
        if (is(in, LANE_OPS[k])) {
            return true;
        }
    }
    return false;
}

/* Whether the halves' places overlap by a byte (a word written over another's high byte) */
static bool halves_overlap(const Insn *ins, int n)
{
    Mem m[MAX_LINES];
    int y = 0, count = 0;
    for (int k = 0; k < n; k++) {
        int v;
        if (is(&ins[k], "ldy") && number_of(ins[k].ops + 1, &v)) {
            y = v;
        } else if (mem_of(ins[k].ops, &m[count])) {
            m[count].off += m[count].ptr ? y : 0;
            count++;
        }
    }
    for (int a = 0; a < count; a++) {
        for (int b = 0; b < count; b++) {
            if (!strcmp(m[a].base, m[b].base) && m[a].ptr == m[b].ptr &&
                m[b].off - m[a].off == 1) {
                return true;
            }
        }
    }
    return false;
}

static bool form_lanes(Words *w, int i, Form *f)
{
    int idx[MAX_LINES];
    Insn ins[MAX_LINES];
    Insn first;
    int carry = -1;   /* the CLC or SEC before */
    if (!insn_of(w->L->text[i], &first)) {
        return false;
    }
    if (is(&first, "clc") || is(&first, "sec")) {
        carry = i;
        i = z51_next_line(w->L, i);
    }
    int m = 0;
    {
        int all = run_of(w, i, idx, ins, MAX_LINES);
        while (m < all && lane_op(&ins[m])) {
            m++;
        }
    }
    for (int n = m / 2; n >= 2; n--) {
        int adds = 0, k0 = is(&ins[0], "ldy") ? 1 : 0;
        bool ok = is(&ins[k0], "lda"), ys = false;
        char word[MAX_LINES][TEXT_MAX];
        for (int k = 0; ok && k < n; k++) {
            const Insn *a = &ins[k], *b = &ins[n + k];
            int va, vb;
            word[k][0] = 0;
            ok = !strcmp(a->mn, b->mn);
            if (!ok) {
                break;
            }
            if (is(a, "ldy")) {
                ok = number_of(a->ops + 1, &va) && number_of(b->ops + 1, &vb) &&
                     a->ops[0] == '#' && b->ops[0] == '#' && vb == va + 1;
                ys = true;
            } else if (a->ops[0] == '#') {
                ok = word_immediate(a->ops, b->ops, word[k], sizeof word[k]);
            } else {
                ok = high_of(a->ops, b->ops);
            }
            adds += is(a, "adc") || is(a, "sbc");
        }
        if (!ok || adds > 1 || halves_overlap(ins, n)) {
            continue;
        }
        if (adds) {
            Insn c;
            int add = 0;
            while (!is(&ins[add], "adc") && !is(&ins[add], "sbc")) {
                add++;
            }
            if (carry < 0 || !insn_of(w->L->text[carry], &c) ||
                is(&c, "clc") != is(&ins[add], "adc")) {
                continue;
            }
        }
        int after = z51_next_line(w->L, idx[2 * n - 1]);
        if (!dead_from(w, after, RA | RZ | (ys ? RY : 0u), 4)) {
            continue;
        }
        f->first = f->wide = idx[0];
        f->narrow = idx[n - 1];
        f->last = idx[2 * n - 1];
        for (int k = 0; k < n; k++) {
            if (is(&ins[k], "ldy")) {
                form_line(f, idx[k], KEPT);
            } else {
                widen(w, f, idx[k], word[k][0] ? word[k] : NULL);
            }
        }
        for (int k = n; k < 2 * n; k++) {
            drop(w, f, idx[k]);
        }
        return true;
    }
    return false;
}

/* A place (`L`) and its high byte (`H`) in a form's operands: the first sets it */
typedef struct Place {
    Mem m;
    bool set;
} Place;

static bool place_is(const char *want, const char *ops, Place *p)
{
    Mem m;
    if (want[0] != 'L' && want[0] != 'H') {
        return !strcmp(want, ops);
    }
    if (!mem_of(ops, &m) || m.ptr) {
        return false;
    }
    m.off -= want[0] == 'H';
    if (!p->set) {
        p->m = m, p->set = true;
        return true;
    }
    return !strcmp(p->m.base, m.base) && p->m.index == m.index && p->m.off == m.off;
}

/* The place's text, as the generator writes it */
static void place_text(const Place *p, char *out, size_t cap)
{
    const Mem *m = &p->m;
    int k = !strcmp(m->base, "@r") ? snprintf(out, cap, "@r%d", m->off)
          : m->off                 ? snprintf(out, cap, "%s+%d", m->base, m->off)
                                   : snprintf(out, cap, "%s", m->base);
    if (m->index && k > 0 && (size_t)k + 2 < cap) {
        snprintf(out + k, cap - (size_t)k, ",%c", m->index);
    }
}

/* Shapes of a place's two bytes: each line's mnemonic and operand ("L", "H", or as written),
 * what it becomes ('w' of 16 bits: `mn` and `wide` its mnemonic and operand, "L" the place,
 * NULL its own; 'd' dropped), what must not be read after: shifts left and right (unsigned and
 * signed), a test for zero */
static const struct {
    int n;
    const char *mn[4], *ops[4];
    char make[5];
    const char *wmn[4], *wide[4];
    unsigned dead;
} SHAPES[] = {
    { 2, { "asl", "rol" }, { "L", "H" }, "wd", { NULL }, { NULL }, RZ },
    { 2, { "lsr", "ror" }, { "H", "L" }, "dw", { NULL, "lsr" }, { NULL }, RN | RZ },
    { 4, { "lda", "cmp", "ror", "ror" }, { "H", "#128", "H", "L" }, "wwdw", { NULL },
      { "L", "#32768", NULL, NULL }, RA | RN | RZ },
    { 2, { "lda", "ora" }, { "L", "H" }, "wd", { NULL }, { NULL }, RA | RN },
};

static bool form_shape(Words *w, int i, Form *f)
{
    int idx[4];
    Insn ins[4];
    int n = run_of(w, i, idx, ins, 4);
    for (size_t s = 0; s < CORE_ARRAY_COUNT(SHAPES); s++) {
        Place p = { { { 0 }, 0, 0, false }, false };
        int k = 0, last = -1;
        if (SHAPES[s].n > n) {
            continue;
        }
        while (k < SHAPES[s].n && is(&ins[k], SHAPES[s].mn[k]) &&
               place_is(SHAPES[s].ops[k], ins[k].ops, &p)) {
            k++;
        }
        if (k < SHAPES[s].n ||
            !dead_from(w, z51_next_line(w->L, idx[k - 1]), SHAPES[s].dead, 4)) {
            continue;
        }
        for (k = 0; k < SHAPES[s].n; k++) {
            char low[TEXT_MAX];
            const char *wide = SHAPES[s].wide[k];
            if (SHAPES[s].make[k] == 'd') {
                drop(w, f, idx[k]);
                continue;
            }
            if (wide && !strcmp(wide, "L")) {
                place_text(&p, low, sizeof low);
                wide = low;
            }
            widen_as(w, f, idx[k], SHAPES[s].wmn[k], wide);
            f->wide = f->wide < 0 ? idx[k] : f->wide;
            last = idx[k];
        }
        f->first = idx[0], f->last = idx[SHAPES[s].n - 1], f->narrow = last;
        return true;
    }
    return false;
}

/* `lda L / cmp R` then `lda H / cmp|sbc R+1`: R's high byte (a place's, an immediate's): R's
 * word in `word` ("" R itself) */
static bool compare_pair(const Insn *ins, const char *second, char *word, size_t cap)
{
    word[0] = 0;
    return is(&ins[0], "lda") && is(&ins[1], "cmp") && is(&ins[2], "lda") &&
           is(&ins[3], second) && high_of(ins[0].ops, ins[2].ops) &&
           (ins[1].ops[0] == '#' ? word_immediate(ins[1].ops, ins[3].ops, word, cap)
                                 : high_of(ins[1].ops, ins[3].ops));
}

/* Comparisons: for equality (`lda L / cmp R / bne x / lda H / cmp R+1 / bne x`, or `bne y` then
 * `beq x` and y after it), unsigned (`lda L / cmp R / lda H / sbc R+1`): the word's LDA and CMP,
 * the last branch kept */
static bool form_compare(Words *w, int i, Form *f)
{
    int idx[4];
    Insn ins[4];
    char word[TEXT_MAX];
    Branch b1, b2;
    if (run_of(w, i, idx, ins, 4) == 4 && compare_pair(ins, "sbc", word, sizeof word) &&
        dead_from(w, z51_next_line(w->L, idx[3]), RA | RZ | RN | RV, 4)) {
        f->first = f->wide = idx[0], f->narrow = idx[1], f->last = idx[3];
        widen(w, f, idx[0], NULL), widen(w, f, idx[1], word[0] ? word : NULL);
        drop(w, f, idx[2]), drop(w, f, idx[3]);
        return true;
    }
    int n = run_of(w, i, idx, ins, 2);
    if (n < 2 || !branch_at(w->L, z51_next_line(w->L, idx[1]), &b1) || strcmp(b1.cond, "ne")) {
        return false;
    }
    int j = b1.after, k = run_of(w, j, idx + 2, ins + 2, 2);
    if (k < 2 || !compare_pair(ins, "cmp", word, sizeof word) ||
        !branch_at(w->L, z51_next_line(w->L, idx[3]), &b2)) {
        return false;
    }
    int at = z51_next_line(w->L, idx[3]);
    bool same = !strcmp(b2.cond, "ne") && !strcmp(b1.to, b2.to);
    bool other = !strcmp(b2.cond, "eq") && label_is(w->L, b2.after, b1.to);
    if ((!same && !other) || !dead_from(w, at, RA | RC | RN, 4)) {
        return false;
    }
    f->first = f->wide = idx[0], f->narrow = idx[1], f->last = idx[3];
    widen(w, f, idx[0], NULL), widen(w, f, idx[1], word[0] ? word : NULL);
    drop_branch(w, f, z51_next_line(w->L, idx[1]), j);
    drop_rare(w, f, idx[2]), drop_rare(w, f, idx[3]);   /* (the low bytes mostly differ) */
    return true;
}

/* An increment (`inc L / bne x / inc H / x:`), a decrement (`lda L / bne x / dec H / x: /
 * dec L`), a pointer moved on (`clc / lda L / adc #n / sta L / bcc x / inc H / x:`): the word's
 * INC, DEC or addition, the label kept */
static bool form_step(Words *w, int i, Form *f)
{
    int idx[4];
    Insn ins[4], hi, last;
    Branch b;
    int n = run_of(w, i, idx, ins, 4), lead = 0;
    bool add = n == 4 && is(&ins[0], "clc") && is(&ins[1], "lda") && is(&ins[2], "adc") &&
               is(&ins[3], "sta") && !strcmp(ins[1].ops, ins[3].ops) && ins[2].ops[0] == '#';
    bool dec = n >= 1 && is(&ins[0], "lda");
    if (add) {
        lead = 3;
    } else if (n < 1 || (!is(&ins[0], "inc") && !dec)) {
        return false;
    }
    if (!branch_at(w->L, z51_next_line(w->L, idx[lead]), &b) ||
        strcmp(b.cond, add ? "cc" : "ne") || !insn_of(w->L->text[b.after], &hi) ||
        !is(&hi, add ? "inc" : dec ? "dec" : "inc") ||
        !high_of(ins[add ? 3 : 0].ops, hi.ops) ||
        !label_is(w->L, z51_next_line(w->L, b.after), b.to)) {
        return false;
    }
    int label = z51_next_line(w->L, b.after), end = label;
    if (dec) {
        end = z51_next_line(w->L, label);
        if (end < 0 || !insn_of(w->L->text[end], &last) || !is(&last, "dec") ||
            strcmp(last.ops, ins[0].ops) || w->own[end]) {
            return false;
        }
    }
    unsigned dead = add ? RC | RN | RZ : dec ? RA | RN | RZ : RN | RZ;
    if (!dead_from(w, dec ? z51_next_line(w->L, end) : label, dead, 4)) {
        return false;
    }
    f->first = idx[add ? 1 : 0], f->last = end;
    if (dec) {
        f->wide = f->narrow = end;
        drop(w, f, idx[0]);
    } else {
        f->wide = idx[add ? 1 : 0], f->narrow = idx[lead];
        for (int k = add ? 1 : 0; k <= lead; k++) {
            widen(w, f, idx[k], NULL);
        }
    }
    drop_branch(w, f, z51_next_line(w->L, idx[lead]), b.after);
    drop_rare(w, f, b.after);   /* (the high byte's step: once in 256) */
    if (dec) {
        widen(w, f, end, NULL);
    }
    return true;
}

typedef bool (*FormFn)(Words *w, int i, Form *f);
static const FormFn FORMS[] = { form_step, form_compare, form_shape, form_lanes };

/* ---------------------------------------------------------------- groups */

/* Whether only instructions A's width does not change are between lines a and b */
static bool any_width_between(Words *w, int a, int b)
{
    for (int l = z51_next_line(w->L, a); l >= 0 && l < b; l = z51_next_line(w->L, l)) {
        Insn in;
        bool ok = !w->own[l] && insn_of(w->L->text[l], &in);
        for (size_t k = 0; ok && k < CORE_ARRAY_COUNT(ANY_WIDTH); k++) {
            if (is(&in, ANY_WIDTH[k])) {
                break;
            }
            ok = k + 1 < CORE_ARRAY_COUNT(ANY_WIDTH);
        }
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* Whether the lines after a and before b are all the form's dropped ones (no label, nothing
 * kept) */
static bool only_dropped(Words *w, const Form *f, int a, int b)
{
    for (int l = z51_next_line(w->L, a); l >= 0 && (b < 0 || l < b); l = z51_next_line(w->L, l)) {
        bool dropped = false;
        for (int k = 0; k < f->n && !dropped; k++) {
            dropped = f->lines[k] == l && !f->text[k];
        }
        if (!dropped) {
            return false;
        }
    }
    return true;
}

/* Whether a group saving `cycles` and `bytes` (its REP and SEP paid) is made, by the program's
 * optimization: for speed fewer cycles (or as many and fewer bytes), for size the other way
 * round, balanced neither more */
static bool worth(const Z51 *r, int cycles, int bytes)
{
    switch ((Z51Optimize)r->optimize) {
    case Z51_OPTIMIZE_SPEED: return cycles > 0 || (cycles == 0 && bytes > 0);
    case Z51_OPTIMIZE_SIZE: return bytes > 0 || (bytes == 0 && cycles > 0);
    default: return cycles >= 0 && bytes >= 0 && cycles + bytes > 0;
    }
}

/* Each line's cycles and bytes as assembled, A and X 8 bits; whether it is an immediate of A's;
 * the cycles A of 16 bits adds to it */
static void measure(Words *w)
{
    Z51 *r = w->r;
    int n = w->L->n ? w->L->n : 1;
    w->cycles = core_alloc(sizeof(int) * (size_t)n);
    w->bytes = core_alloc(sizeof(int) * (size_t)n);
    w->extra = core_alloc_zero(sizeof(int) * (size_t)n);
    w->imm = core_alloc_zero(sizeof(bool) * (size_t)n);
    for (int i = 0; i < n; i++) {
        w->cycles[i] = w->bytes[i] = -1;
    }
    for (size_t k = 0; k < z51_asm_line_count(r->as); k++) {
        const Z51AsmLine *l = z51_asm_line_at(r->as, k);
        int i = l->line - 1;
        W65816IsaInsn in;
        if (l->file != 0 || i < 0 || i >= w->L->n || !l->length) {
            continue;
        }
        if (!w65816isa_decode(z51_line_code(r, l), l->length, l->address,
                              W65816ISA_M8 | W65816ISA_X8, &in) ||
            in.length != l->length) {
            continue;   /* (more than one instruction, or data) */
        }
        w->cycles[i] = in.cycles + !!(in.cycle_adds & W65816ISA_ADD_NATIVE);
        w->bytes[i] = in.length;
        w->extra[i] = (in.cycle_adds & W65816ISA_ADD_M ? 1 : 0) +
                      (in.cycle_adds & W65816ISA_ADD_M2 ? 2 : 0);
        w->imm[i] = in.mode == W65816ISA_IMM_M;
    }
}

/* A group's forms written: the REP before the first's wide line, the SEP after the last's
 * narrow one */
static void apply(Words *w, Form *forms, int count)
{
    for (int g = 0; g < count; g++) {
        Form *f = &forms[g];
        for (int k = 0; k < f->n; k++) {
            int i = f->lines[k];
            char *t = f->text[k];
            if (t == KEPT) {
                t = core_str_dup(w->L->text[i]);
            }
            if (t && g == 0 && i == f->wide) {
                char *u = join3("\trep #0x20\n", t, "");
                core_free(t), t = u;
            }
            if (t && g == count - 1 && i == f->narrow) {
                char *u = join3(t, "\n\tsep #0x20", "");
                core_free(t), t = u;
            }
            core_free(w->L->text[i]);
            w->L->text[i] = t;
            f->text[k] = NULL;
        }
        f->n = 0;
    }
}

/* The store a line ends with (its operand), a SEP after it allowed; NULL none */
static const char *last_store(const char *t, char *ops, size_t cap)
{
    static const char SEP[] = "\n\tsep #0x20";
    size_t n = strlen(t), s = sizeof SEP - 1;
    if (n > s && !strcmp(t + n - s, SEP)) {
        n -= s;
    }
    const char *line = t + n;
    while (line > t && line[-1] != '\n') {
        line--;
    }
    if (strncmp(line, "\tsta ", 5) || (size_t)(t + n - line) - 5 >= cap) {
        return NULL;
    }
    snprintf(ops, cap, "%.*s", (int)(t + n - line - 5), line + 5);
    return isalpha((unsigned char)ops[0]) || ops[0] == '@' || ops[0] == '_' ? ops : NULL;
}

/* A word stored then loaded again at once (`sta v` / `lda v`, v a variable): the load dropped
 * where the flags it sets are not read (A holds it; of 8 bits after a SEP, its low byte) */
static void drop_reloads(Words *w)
{
    Z51Lines *L = w->L;
    for (int i = 0; i >= 0 && i < L->n; i = z51_next_line(L, i)) {
        char ops[TEXT_MAX];
        Insn in;
        int j = z51_next_line(L, i);
        if (!L->text[i] || w->own[i] || j < 0 || w->own[j] ||
            !last_store(L->text[i], ops, sizeof ops) || !insn_of(L->text[j], &in) ||
            !is(&in, "lda") || strcmp(in.ops, ops) ||
            !dead_from(w, z51_next_line(L, j), RN | RZ, 4)) {
            continue;
        }
        z51_drop(L, j);
    }
}

static bool make_words(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    Words w = { r, &L, z51_lines_of_asm(&L), NULL, NULL, NULL, NULL, NULL };
    Form *forms = core_alloc(sizeof(Form) * (size_t)(L.n ? L.n : 1));
    int nforms = 0;
    bool changed = false;
    measure(&w);
    w.fn = core_alloc_zero(sizeof(Z51Fn *) * (size_t)(L.n ? L.n : 1));
    for (int i = 0, k = -1; i < L.n; i++) {   /* (a function's lines from its label to its
                                                  .@end, a runtime routine's none) */
        if (L.text[i] && z51_is_label(L.text[i])) {
            k = strstr(L.text[i], ".@end:") ? -1 : k;
            for (int f = 0; f < r->nfns; f++) {
                size_t n = strlen(r->fns[f]->s->label);
                if (!strncmp(L.text[i], r->fns[f]->s->label, n) && L.text[i][n] == ':' &&
                    !L.text[i][n + 1]) {
                    k = f;
                }
            }
        }
        w.fn[i] = k >= 0 ? r->fns[k] : NULL;
    }
    for (int i = 0; i >= 0 && i < L.n; i = z51_next_line(&L, i)) {
        Form *f = &forms[nforms];
        if (!L.text[i] || w.own[i] || z51_is_comment(L.text[i])) {
            continue;
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(FORMS); k++) {
            *f = (Form){ -1, -1, -1, -1, { 0 }, { NULL }, 0, 0, 0 };
            if (FORMS[k](&w, i, f)) {
                nforms++;
                i = f->last;
                break;
            }
            form_free(f);
        }
    }
    for (int g = 0; g < nforms;) {   /* the groups: forms with only any width between */
        int e = g + 1, cycles = forms[g].cycles - 6, bytes = forms[g].bytes - 4;
        while (e < nforms && only_dropped(&w, &forms[e - 1], forms[e - 1].narrow,
                                          z51_next_line(&L, forms[e - 1].last)) &&
               any_width_between(&w, forms[e - 1].last, forms[e].first) &&
               only_dropped(&w, &forms[e], forms[e].first - 1, forms[e].wide)) {
            cycles += forms[e].cycles, bytes += forms[e].bytes;
            e++;
        }
        if (worth(r, cycles, bytes)) {
            apply(&w, forms + g, e - g);
            changed = true;
        }
        for (int k = g; k < e; k++) {
            form_free(&forms[k]);
        }
        g = e;
    }
    if (changed) {
        drop_reloads(&w);
    }
    core_free(forms);
    core_free(w.cycles), core_free(w.bytes), core_free(w.extra), core_free(w.imm);
    core_free(w.own), core_free(w.fn);
    if (changed) {
        z51_join_out(r, &L);
    } else {
        for (int i = 0; i < L.n; i++) {
            core_free(L.text[i]);
        }
        core_free(L.text), core_free(L.map);
    }
    return changed;
}

/* Whether a line names X or Y (an index register's instruction, an operand indexed by one) */
static bool names_xy(const char *l)
{
    static const char *const MN[] = { "ldx", "ldy", "stx", "sty", "tax", "tay", "txa", "tya",
                                      "inx", "iny", "dex", "dey", "cpx", "cpy", "phx", "phy",
                                      "plx", "ply", "txs", "tsx", "txy", "tyx", "mvn", "mvp" };
    for (size_t k = 0; k < CORE_ARRAY_COUNT(MN); k++) {
        if (!strncmp(l + 1, MN[k], 3)) {
            return true;
        }
    }
    return strstr(l, ",x") || strstr(l, ",y");
}

/* X of 16 bits made 8 again (`sep #0x10`, the 16-bit index's, D-141) just before a group of A of
 * 16 bits (`rep #0x20` ... `sep #0x20`) that names neither X nor Y: the SEP goes, the group's end
 * `sep #0x30` (one SEP fewer: 3 cycles, 2 bytes) */
static void join_widths(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    for (int i = 0; i >= 0 && i < L.n; i = z51_next_line(&L, i)) {
        if (!L.text[i] || own[i] || strcmp(L.text[i], "\tsep #0x10")) {
            continue;
        }
        int j = z51_next_line(&L, i), end = -1;
        while (j >= 0 && !own[j] && (!strcmp(L.text[j], "\tclc") || !strcmp(L.text[j], "\tsec"))) {
            j = z51_next_line(&L, j);
        }
        if (j < 0 || own[j] || strcmp(L.text[j], "\trep #0x20")) {
            continue;
        }
        for (int k = z51_next_line(&L, j); k >= 0 && !own[k] && end < 0; k = z51_next_line(&L, k)) {
            const char *l = L.text[k];
            if (!strcmp(l, "\tsep #0x20")) {
                end = k;
            } else if (l[0] != '\t' || names_xy(l) || l[1] == 'b' || !strncmp(l, "\tj", 2) ||
                       !strncmp(l, "\tr", 2)) {
                break;   /* (a label, X or Y, a branch, a jump, a call, a return: not past it) */
            }
        }
        if (end >= 0) {
            z51_drop(&L, i);
            core_free(L.text[end]);
            L.text[end] = core_str_dup("\tsep #0x30");
        }
    }
    core_free(own);
    z51_join_out(r, &L);
}

bool z51_w65816_relax(Z51 *r)
{
    if (!r->words_made) {
        r->words_made = true;
        if (make_words(r)) {
            join_widths(r);
            return true;   /* (assembled again, then relaxed) */
        }
    }
    return z51_m6_relax(r);
}
