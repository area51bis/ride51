/*
 * z51/z51_sm83_lower.c - The SM83's lines from the Z80 family's (D-154).
 *
 * The shared generator and its passes write the Z80 family's lines for both CPUs; last, the
 * Z80's instructions the SM83 has not become its own here, each by what is free at its line
 * (the passes' knowledge of A, the flags and the registers read after it):
 *
 *   LD rr,(nn)   through HL and A (LD A,(HL+)), through A alone, or a free register;
 *   LD (nn),rr   the same the other way;
 *   EX DE,HL     two loads where one of them is not read after, else through a free register,
 *                else the stack;
 *   SBC/ADC HL,rr  a byte at a time through A; Z of the whole word where it is read;
 *   NEG          CPL and INC A (CCF after ADD A,1 where the carry is read);
 *   DJNZ         DEC B and a jump (Z kept where it is read);
 *   LDIR, LDDR   a loop through A ((HL+), (HL-)).
 *
 * Then what the SM83 has that gains: LD A,(HL) or LD (HL),A next to INC HL or DEC HL one
 * instruction ((HL+), (HL-)); a register copied back to where it came from gone (LD L,A / LD A,L,
 * the forms' seams). Once assembled (z51_sm83_relax), LD A,(nn) and LD (nn),A on FF00h-FFFFh
 * become LDH (a byte and a cycle less), before the jumps are made short.
 *
 * A or the flags such a form changes, when read after it, are kept: A in a free register (or a
 * pair pushed round it), A and the flags together by PUSH AF where the form gives no flags. The
 * choice is made on the lines as they are; every form changes only what is not read after it, so
 * the others' choices stay right. The program's own assembly is left alone: a Z80 instruction
 * there is the assembler's error.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TEXT_MAX 400

/* A line being lowered: its code so far, the registers it uses. */
typedef struct Form {
    char text[TEXT_MAX];
    int used;        /* Z51_RG_*: the registers it reads or writes besides A */
    bool a;          /* it changes A as its own (not its result) */
    bool flags;      /* it changes the flags */
    bool result;     /* the flags are its result (kept as they are) */
} Form;

typedef struct Lower {
    Z51Lines *L;
    int i;           /* the line */
    int at_ret;      /* what a RET of its function needs */
    int *label;      /* the labels made so far */
} Lower;

/* the pairs, their registers */
static const struct {
    const char *name;
    char hi, lo;
    int bits;
} PAIRS[] = {
    { "bc", 'b', 'c', Z51_RG_B | Z51_RG_C },
    { "de", 'd', 'e', Z51_RG_D | Z51_RG_E },
    { "hl", 'h', 'l', Z51_RG_H | Z51_RG_L },
};

static const struct {
    char name;
    int bit;
} REGS[] = {
    { 'b', Z51_RG_B }, { 'c', Z51_RG_C }, { 'd', Z51_RG_D }, { 'e', Z51_RG_E },
    { 'h', Z51_RG_H }, { 'l', Z51_RG_L },
};

static int pair_of(const char *s, size_t n)
{
    for (size_t k = 0; k < CORE_ARRAY_COUNT(PAIRS); k++) {
        if (n == 2 && tolower((unsigned char)s[0]) == PAIRS[k].name[0] &&
            tolower((unsigned char)s[1]) == PAIRS[k].name[1]) {
            return (int)k;
        }
    }
    return -1;
}

static void add(Form *f, const char *fmt, ...)
{
    size_t n = strlen(f->text);
    va_list ap;
    if (n) {
        f->text[n++] = '\n';
    }
    f->text[n++] = '\t';
    va_start(ap, fmt);
    vsnprintf(f->text + n, sizeof f->text - n, fmt, ap);
    va_end(ap);
}

static void add_label(Form *f, const char *label)
{
    size_t n = strlen(f->text);
    snprintf(f->text + n, sizeof f->text - n, "%s%s:", n ? "\n" : "", label);
}

/* a local label (a routine's own, such as .loop, still found after it) */
static const char *new_label(Lower *w, char *buf, size_t n)
{
    snprintf(buf, n, ".sm83_%d", (*w->label)++);
    return buf;
}

/* whether the registers `bits` are not read after the line */
static bool dead(const Lower *w, int bits)
{
    return z51_regs_dead_from(w->L, w->i + 1, bits);
}

static bool live(const Lower *w, int what)
{
    return z51_af_live_from(w->L, w->i + 1, what, w->at_ret);
}

/* a register not in `avoid` that is not read after the line; 0 none */
static char free_reg(const Lower *w, int avoid)
{
    for (size_t k = 0; k < CORE_ARRAY_COUNT(REGS); k++) {
        if (!(avoid & REGS[k].bit) && dead(w, REGS[k].bit)) {
            return REGS[k].name;
        }
    }
    return 0;
}

/* The form as the line's text: A and the flags it changes kept where they are read after it. */
static void finish(Lower *w, Form *f, char *out, size_t n)
{
    bool a_live = f->a && live(w, Z51_LV_A);
    bool flags_live = f->flags && !f->result && live(w, Z51_LV_FZ | Z51_LV_FC);
    if (flags_live) {   /* (A with them: the form gives neither) */
        snprintf(out, n, "\tpush af\n%s\n\tpop af", f->text);
        return;
    }
    if (!a_live) {
        snprintf(out, n, "%s", f->text);
        return;
    }
    char r = free_reg(w, f->used);
    if (r) {
        snprintf(out, n, "\tld %c,a\n%s\n\tld a,%c", r, f->text, r);
        return;
    }
    for (size_t k = 0; k < CORE_ARRAY_COUNT(PAIRS); k++) {   /* (LD and POP keep the flags) */
        if (!(f->used & PAIRS[k].bits)) {
            snprintf(out, n, "\tpush %s\n\tld %c,a\n%s\n\tld a,%c\n\tpop %s", PAIRS[k].name,
                     PAIRS[k].lo, f->text, PAIRS[k].lo, PAIRS[k].name);
            return;
        }
    }
    snprintf(out, n, "\tpush af\n%s\n\tpop af", f->text);   /* (none: every pair used) */
}

/* the address's next byte, as text */
static void next_byte(const char *at, char *out, size_t n)
{
    snprintf(out, n, "(%s)+1", at);
}

/* LD rr,(nn) */
static void load_word(Lower *w, int p, const char *at, Form *f)
{
    char hi = PAIRS[p].hi, lo = PAIRS[p].lo, next[TEXT_MAX + 4];
    bool hl = PAIRS[p].hi == 'h';
    next_byte(at, next, sizeof next);
    f->used = PAIRS[p].bits;
    if (hl || dead(w, Z51_RG_H | Z51_RG_L)) {
        f->used |= Z51_RG_H | Z51_RG_L;
        if (!hl && live(w, Z51_LV_A)) {   /* (no A: one cycle more) */
            add(f, "ld hl,%s", at), add(f, "ld %c,(hl)", lo), add(f, "inc hl"),
                add(f, "ld %c,(hl)", hi);
            return;
        }
        char r = hl && live(w, Z51_LV_A) ? free_reg(w, Z51_RG_H | Z51_RG_L) : 0;
        if (r) {
            add(f, "ld hl,%s", at), add(f, "ld %c,(hl)", r), add(f, "inc hl"),
                add(f, "ld h,(hl)"), add(f, "ld l,%c", r);
            return;
        }
        add(f, "ld hl,%s", at), add(f, "ld a,(hl+)"), add(f, "ld %c,(hl)", hi),
            add(f, "ld %c,a", lo);
        f->a = true;
        return;
    }
    add(f, "ld a,(%s)", at), add(f, "ld %c,a", lo), add(f, "ld a,(%s)", next),
        add(f, "ld %c,a", hi);
    f->a = true;
}

/* LD (nn),rr */
static void store_word(Lower *w, int p, const char *at, Form *f)
{
    char hi = PAIRS[p].hi, lo = PAIRS[p].lo, next[TEXT_MAX + 4];
    next_byte(at, next, sizeof next);
    f->used = PAIRS[p].bits;
    if (hi != 'h' && dead(w, Z51_RG_H | Z51_RG_L)) {
        f->used |= Z51_RG_H | Z51_RG_L;
        if (live(w, Z51_LV_A)) {
            add(f, "ld hl,%s", at), add(f, "ld (hl),%c", lo), add(f, "inc hl"),
                add(f, "ld (hl),%c", hi);
            return;
        }
        add(f, "ld hl,%s", at), add(f, "ld a,%c", lo), add(f, "ld (hl+),a"),
            add(f, "ld (hl),%c", hi);
        f->a = true;
        return;
    }
    add(f, "ld a,%c", lo), add(f, "ld (%s),a", at), add(f, "ld a,%c", hi),
        add(f, "ld (%s),a", next);
    f->a = true;
}

/* EX DE,HL */
static void swap_de_hl(Lower *w, Form *f)
{
    f->used = Z51_RG_D | Z51_RG_E | Z51_RG_H | Z51_RG_L;
    if (dead(w, Z51_RG_D | Z51_RG_E)) {
        add(f, "ld h,d"), add(f, "ld l,e");
        return;
    }
    if (dead(w, Z51_RG_H | Z51_RG_L)) {
        add(f, "ld d,h"), add(f, "ld e,l");
        return;
    }
    char r = !live(w, Z51_LV_A) ? 'a' : free_reg(w, f->used);
    if (r) {
        add(f, "ld %c,d", r), add(f, "ld d,h"), add(f, "ld h,%c", r);
        add(f, "ld %c,e", r), add(f, "ld e,l"), add(f, "ld l,%c", r);
        return;
    }
    add(f, "push de"), add(f, "push hl"), add(f, "pop de"), add(f, "pop hl");
}

/* SBC HL,rr and ADC HL,rr: the carry and zero of the word */
static void with_carry(Lower *w, const char *op, int p, Form *f)
{
    char hi = PAIRS[p].hi, lo = PAIRS[p].lo, label[32], end[32];
    bool z = live(w, Z51_LV_FZ), c = live(w, Z51_LV_FC);
    bool keep = z || !dead(w, Z51_RG_H | Z51_RG_L);
    f->used = PAIRS[p].bits | Z51_RG_H | Z51_RG_L;
    f->a = f->flags = f->result = true;
    add(f, "ld a,l"), add(f, "%s a,%c", op, lo);
    if (keep) {
        add(f, "ld l,a");
    }
    add(f, "ld a,h"), add(f, "%s a,%c", op, hi);
    if (keep) {
        add(f, "ld h,a");
    }
    if (z && !c) {
        add(f, "or l");
    } else if (z) {   /* the carry kept by the way taken */
        new_label(w, label, sizeof label), new_label(w, end, sizeof end);
        add(f, "jr c,%s", label), add(f, "or l"), add(f, "jr %s", end);
        add_label(f, label);
        add(f, "or l"), add(f, "scf");
        add_label(f, end);
    }
}

/* NEG: its result A and the flags */
static void negate(Lower *w, Form *f)
{
    f->flags = f->result = true;
    add(f, "cpl");
    if (live(w, Z51_LV_FC)) {   /* the carry: A was not 0 */
        add(f, "add a,1"), add(f, "ccf");
    } else {
        add(f, "inc a");
    }
}

/* DJNZ target */
static void count_down(Lower *w, const char *target, Form *f)
{
    char label[32];
    int to = z51_find_label_line(w->L, target);
    f->used = Z51_RG_B;
    if (to >= 0 && !live(w, Z51_LV_FZ) &&
        !z51_af_live_from(w->L, to + 1, Z51_LV_FZ, w->at_ret)) {
        add(f, "dec b"), add(f, "jp nz,%s", target);
        return;
    }
    new_label(w, label, sizeof label);   /* (DJNZ leaves the flags) */
    add(f, "push af"), add(f, "dec b"), add(f, "jr z,%s", label), add(f, "pop af"),
        add(f, "jp %s", target);
    add_label(f, label);
    add(f, "pop af");
}

/* LDIR, LDDR */
static void copy(Lower *w, bool down, Form *f)
{
    char label[32];
    f->used = Z51_RG_ALL & ~(Z51_RG_IXH | Z51_RG_IXL);
    f->a = f->flags = true;
    new_label(w, label, sizeof label);
    add_label(f, label);
    add(f, down ? "ld a,(hl-)" : "ld a,(hl+)"), add(f, "ld (de),a");
    add(f, down ? "dec de" : "inc de"), add(f, "dec bc"), add(f, "ld a,b"), add(f, "or c");
    add(f, "jr nz,%s", label);
}

/* The operands' text without the comment, trimmed, into out (their case kept). */
static void operands(const char *ops, char *out, size_t n)
{
    size_t m = strcspn(ops, ";");
    while (m && isspace((unsigned char)ops[m - 1])) {
        m--;
    }
    while (m && isspace((unsigned char)*ops)) {
        ops++, m--;
    }
    snprintf(out, n, "%.*s", (int)m, ops);
}

/* "(x)": x into out */
static bool memory(const char *s, char *out, size_t n)
{
    size_t m = strlen(s);
    int depth = 0;
    for (size_t i = 0; i < m; i++) {   /* the first bracket closed by the last */
        depth += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
        if (!depth && i < m - 1) {
            return false;
        }
    }
    if (m < 3 || s[0] != '(') {
        return false;
    }
    snprintf(out, n, "%.*s", (int)(m - 2), s + 1);
    return true;
}

/* The line's SM83 form into out, or false: the SM83 has it. */
static bool lower_line(Lower *w, const char *l, char *out, size_t n)
{
    char mn[16], o[TEXT_MAX], at[TEXT_MAX];
    const char *ops;
    Form f;
    if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
        return false;
    }
    operands(ops, o, sizeof o);
    memset(&f, 0, sizeof f);
    const char *comma = strchr(o, ',');
    size_t first = comma ? (size_t)(comma - o) : strlen(o);
    int p = comma ? pair_of(o, first) : -1;
    if (!strcmp(mn, "ld") && p >= 0 && memory(comma + 1, at, sizeof at)) {
        load_word(w, p, at, &f);
    } else if (!strcmp(mn, "ld") && comma && o[0] == '(' && pair_of(comma + 1,
                                                                     strlen(comma + 1)) >= 0) {
        snprintf(at, sizeof at, "%.*s", (int)first, o);
        if (!memory(at, at, sizeof at)) {
            return false;
        }
        store_word(w, pair_of(comma + 1, strlen(comma + 1)), at, &f);
    } else if (!strcmp(mn, "ex") && (z51_eq_nocase(o, "de,hl") || z51_eq_nocase(o, "hl,de"))) {
        swap_de_hl(w, &f);
    } else if ((!strcmp(mn, "sbc") || !strcmp(mn, "adc")) && first == 2 &&
               pair_of(o, 2) == 2 && pair_of(comma + 1, strlen(comma + 1)) >= 0) {
        with_carry(w, mn, pair_of(comma + 1, strlen(comma + 1)), &f);
    } else if (!strcmp(mn, "neg")) {
        negate(w, &f);
    } else if (!strcmp(mn, "djnz")) {
        count_down(w, o, &f);
    } else if (!strcmp(mn, "ldir") || !strcmp(mn, "lddr")) {
        copy(w, mn[2] == 'd', &f);
    } else {
        return false;
    }
    finish(w, &f, out, n);
    return true;
}

/* "\tld x,y": x and y (one letter each), or false */
static bool reg_load(const char *l, char *x, char *y)
{
    if (strlen(l) != 7 || strncmp(l, "\tld ", 4) || l[5] != ',' || !strchr("abcdehl", l[4]) ||
        !strchr("abcdehl", l[6])) {
        return false;
    }
    *x = l[4], *y = l[6];
    return true;
}

/* The SM83's own instructions where they gain, on the lines next to each other */
static void gains(Z51 *r)
{
    static const struct {
        const char *first, *second, *made;
    } JOINED[] = {
        { "\tld a,(hl)", "\tinc hl", "\tld a,(hl+)" },
        { "\tld a,(hl)", "\tdec hl", "\tld a,(hl-)" },
        { "\tld (hl),a", "\tinc hl", "\tld (hl+),a" },
        { "\tld (hl),a", "\tdec hl", "\tld (hl-),a" },
    };
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    for (int i = 0; i < L.n; i++) {
        int j = z51_next_line(&L, i);
        if (!L.text[i] || own[i] || j < 0 || own[j] || z51_is_label(L.text[j])) {
            continue;
        }
        char x, y, x2, y2;
        if (reg_load(L.text[i], &x, &y) && reg_load(L.text[j], &x2, &y2) && x == y2 && y == x2 &&
            (x == 'a' || y == 'a')) {
            z51_drop(&L, j);
            continue;
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(JOINED); k++) {
            if (!strcmp(L.text[i], JOINED[k].first) && !strcmp(L.text[j], JOINED[k].second)) {
                core_free(L.text[i]);
                L.text[i] = core_str_dup(JOINED[k].made);
                z51_drop(&L, j);
                break;
            }
        }
    }
    core_free(own);
    z51_join_out(r, &L);
}

/* LD A,(nn) and LD (nn),A on FF00h-FFFFh as assembled: LDH */
static bool high_loads(Z51 *r)
{
    int32_t *addr = z51_line_addrs(r);
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    const uint8_t *mem = z51_asm_memory(r->as);
    bool changed = false;
    for (int i = 0; i < L.n; i++) {
        const char *t = L.text[i];
        if (!t || own[i] || addr[i] < 0 || addr[i] > 0xFFFD || strncmp(t, "\tld ", 4) ||
            (mem[addr[i]] != 0xFA && mem[addr[i]] != 0xEA) || mem[addr[i] + 2] != 0xFF) {
            continue;
        }
        char buf[TEXT_MAX];
        snprintf(buf, sizeof buf, "\tldh %s", t + 4);
        core_free(L.text[i]);
        L.text[i] = core_str_dup(buf);
        changed = true;
    }
    core_free(addr), core_free(own);
    z51_join_out(r, &L);
    return changed;
}

bool z51_sm83_relax(Z51 *r)
{
    return high_loads(r) || z51_relax(r);   /* (the jumps once the loads are short) */
}

void z51_sm83_lower(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    char **made = core_alloc_zero(sizeof *made * (size_t)(L.n ? L.n : 1));
    int label = 0, at_ret = Z51_LV_A | Z51_LV_F;
    for (int i = 0; i < L.n; i++) {   /* (chosen on the lines as they are, then put in) */
        char out[TEXT_MAX * 2];
        Lower w = { &L, i, 0, &label };
        at_ret = z51_ret_needs(r, L.text[i], at_ret);
        w.at_ret = at_ret;
        if (L.text[i] && !own[i] && L.text[i][0] == '\t' && lower_line(&w, L.text[i], out,
                                                                      sizeof out)) {
            made[i] = core_str_dup(out);
        }
    }
    for (int i = 0; i < L.n; i++) {
        if (made[i]) {
            core_free(L.text[i]);
            L.text[i] = made[i];
        }
    }
    core_free(made), core_free(own);
    z51_join_out(r, &L);
    gains(r);
}
