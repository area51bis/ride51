/*
 * z51/z51_pass_regs.c - Pass: byte locals in registers.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"
#include "z80isa/z80isa.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const z51_rg_names[Z51_RG_N] = { "b", "c", "d", "e", "ixh", "ixl", "h", "l" };

/* z80isa's units of the registers z51_rg_names has, in its order */
static const uint32_t RG_UNITS[Z51_RG_N] = { Z80ISA_UNIT_B,   Z80ISA_UNIT_C,   Z80ISA_UNIT_D,
                                             Z80ISA_UNIT_E,   Z80ISA_UNIT_IXH, Z80ISA_UNIT_IXL,
                                             Z80ISA_UNIT_H,   Z80ISA_UNIT_L };

int z51_rg_of_name(const char *name, size_t length)
{
    int reg = z80isa_reg_by_name(name, length), m = 0;
    uint32_t units = reg > 0 ? z80isa_reg_units((Z80IsaReg)reg) : 0;
    for (int g = 0; g < Z51_RG_N; g++) {
        m |= units & RG_UNITS[g] ? 1 << g : 0;
    }
    return m;
}

int z51_byte_reg(const char *name)
{
    int m = z51_rg_of_name(name, strlen(name));
    for (int g = 0; m && g < Z51_RG_N; g++) {
        if (m == 1 << g) {
            return g;
        }
    }
    return -1;
}

/* ---------------------------------------------------------------- byte locals in registers
 *
 * A function's byte locals live at fixed addresses; the code reads and writes them through A
 * (LD A,(x) / LD (x),A) or with an operation on (HL) after LD HL,x. When the function's code (and
 * everything it calls, followed to the end) leaves some of B, C, D, E, IXH, IXL alone, its most
 * used byte locals go there: LD A,B instead of LD A,(x), INC B instead of LD HL,x / INC (HL). Only
 * locals the function alone touches, in those forms (no &x, not named by an asm { }), of functions
 * that are not recursive nor the interrupt. The debugger is told where each one went. */

bool z51_cond_word(const char *w)
{
    static const char *const cc[] = { "nz", "z", "nc", "c", "po", "pe", "p", "m", NULL };
    for (int i = 0; cc[i]; i++) {
        if (!strcmp(w, cc[i])) {
            return true;
        }
    }
    return false;
}

/* an instruction line's mnemonic and its operands' text (after a label on the same line); false for
 * labels alone, comments, directives */
void z51_lower_ops(const char *ops, char *out, size_t n)
{
    size_t k = 0;
    char quote = 0;
    for (const char *q = ops; *q && k + 1 < n; q++) {
        if (!quote && *q == ';') {
            break;
        }
        quote = quote ? (*q == quote ? 0 : quote) : (*q == '"' || *q == '\'') ? *q : 0;
        out[k++] = quote ? *q : (char)z51_lower(*q);
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '\t')) {
        k--;
    }
    out[k] = 0;
}

bool z51_split_insn(const char *l, char *mn, size_t mnn, const char **ops)
{
    const char *p = l;
    if (!p || *p == ';' || !*p) {
        return false;
        /* (a line a pass took out), a comment */ /* a comment (the source's lines among them) */
    }
    if (*p != '\t' && *p != ' ') { /* a label first: "name:" and maybe an instruction */
        const char *colon = strchr(p, ':');
        if (!colon) {
            return false;
        }
        p = colon + 1;
    }
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    if (!*p || *p == ';') {
        return false;
    }
    size_t k = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != ';' && k + 1 < mnn) {
        mn[k++] = (char)z51_lower(*p++);
    }
    mn[k] = 0;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    *ops = p;
    static const char *const dir[] = { "db",   "dw",   "ds",     "dm",      "dz",
                                       "dc",   "defb", "defw",   "defs",    "defm",
                                       "equ",  "org",  "align",  "include", "incbin",
                                       "page", "slot", "device", "assert",  NULL };
    for (int i = 0; dir[i]; i++) {
        if (!strcmp(mn, dir[i])) {
            return false;
        }
    }
    return true;
}

/* the registers (of B C D E IXH IXL H L) an instruction mentions or changes; RG_ALL when unknown */
int z51_line_regs(const char *l, char *call_target, size_t ctn)
{
    char mn[16];
    const char *ops;
    if (call_target) {
        call_target[0] = 0;
    }
    if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
        return 0;
    }
    if (!strcmp(mn, "exx") || !strcmp(mn, "rst")) {
        return Z51_RG_ALL;
    }
    if (!strcmp(mn, "djnz")) {
        return Z51_RG_B;
    }
    static const char *const block[] = { "ldir", "lddr", "ldi",  "ldd",  "cpir", "cpdr",
                                             "cpi",  "cpd",  "inir", "indr", "ini",  "ind",
                                             "otir", "otdr", "outi", "outd", NULL };
    for (int i = 0; block[i]; i++) {
        if (!strcmp(mn, block[i])) {
            return Z51_RG_B | Z51_RG_C | Z51_RG_D | Z51_RG_E | Z51_RG_H | Z51_RG_L;
        }
    }
    if (!strcmp(mn, "rld") || !strcmp(mn, "rrd")) {
        return Z51_RG_H | Z51_RG_L; /* (HL) */
    }
    int m = 0;
    bool first = true;
    bool branch =
        !strcmp(mn, "jp") || !strcmp(mn, "jr") || !strcmp(mn, "call") || !strcmp(mn, "ret");
    for (const char *p = ops; *p && *p != ';';) {
        if (*p == '"' || *p == '\'') { /* a string: nothing in it */
            char q = *p++;
            while (*p && *p != q) {
                p++;
            }
            if (*p) {
                p++;
            }
            continue;
        }
        if (!z51_ident_char(*p) &&
            *p != '@') { /* (@: the compiler's labels, a function named as a register's @c) */
            p++;
            continue;
        }
        char w[64];
        size_t k = 0;
        const char *st = p;
        while (z51_ident_char(*p) || *p == '.' || *p == '@') {
            if (k + 1 < sizeof w) {
                w[k++] = (char)z51_lower(*p);
            }
            p++;
        }
        w[k] = 0;
        bool is_first = first;
        first = false;
        if (branch && is_first && z51_cond_word(w) && *p == ',') {
            continue; /* a condition, not register C */
        }
        if (branch && !strcmp(mn, "ret")) {
            continue;
        }
        if (branch && call_target &&
            (!strcmp(mn, "call") || !strcmp(mn, "jp") || !strcmp(mn, "jr"))) {
            snprintf(call_target, ctn, "%.*s", (int)(p - st), st);
            continue;
        }
        int rg = z51_rg_of_name(w, k);
        m |= rg == Z51_RG_C && st > ops && st[-1] == '(' ? Z51_RG_B | Z51_RG_C /* (c): BC */
                                                          : rg;
    }
    if (!strcmp(mn, "ex") && strstr(ops, "de")) {
        m |= Z51_RG_D | Z51_RG_E;
    }
    return m;
}

int z51_routine_of(Z51Routine *rs, int n, const char *name)
{
    for (int i = 0; i < n; i++) {
        if (!strcmp(rs[i].name, name)) {
            return i;
        }
    }
    return -1;
}

/* a label line's name ("name:" with anything after it) */
bool z51_label_name(const char *l, char *out, size_t n)
{
    if (!z51_is_label(l)) {
        return false;
    }
    const char *colon = strchr(l, ':');
    if (!colon) {
        return false;
    }
    snprintf(out, n, "%.*s", (int)(colon - l), l);
    return true;
}

/* where a local's label appears in a line, as a whole name: its position, or NULL */
const char *z51_find_name(const char *l, const char *name)
{
    size_t n = strlen(name);
    for (const char *p = strstr(l, name); p; p = strstr(p + 1, name)) {
        bool before = p == l || !(z51_ident_char(p[-1]) || p[-1] == '.' || p[-1] == '@');
        bool after = !(z51_ident_char(p[n]) || p[n] == '.' || p[n] == '@');
        if (before && after) {
            return p;
        }
    }
    return NULL;
}

/* the operation after LD HL,x that a register can take instead of (HL): its new text, or false */
static bool hl_op_to_reg(const char *l, const char *reg, bool ixreg, char *out, size_t n)
{
    char mn[16];
    const char *ops;
    if (!z51_split_insn(l, mn, sizeof mn, &ops) || l[0] != '\t') {
        return false;
    }
    char o[64];
    z51_lower_ops(ops, o, sizeof o);
    static const char *const alu[] = { "cp", "sub", "and", "or", "xor", "inc", "dec", NULL };
    for (int i = 0; alu[i]; i++) {
        if (!strcmp(mn, alu[i]) && !strcmp(o, "(hl)")) {
            return snprintf(out, n, "\t%s %s", mn, reg), true;
        }
    }
    if ((!strcmp(mn, "add") || !strcmp(mn, "adc") || !strcmp(mn, "sbc")) && !strcmp(o, "a,(hl)")) {
        return snprintf(out, n, "\t%s a,%s", mn, reg), true;
    }
    if (!strcmp(mn, "ld") && !strncmp(o, "(hl),", 5)) {
        const char *src = o + 5;
        if (ixreg && (!strcmp(src, "h") || !strcmp(src, "l"))) {
            return false;
        }
        return snprintf(out, n, "\tld %s,%s", reg, src), true;
    }
    if (!strcmp(mn, "ld") && strlen(o) == 6 && !strcmp(o + 1, ",(hl)")) {
        if (ixreg && (o[0] == 'h' || o[0] == 'l')) {
            return false;
        }
        return snprintf(out, n, "\tld %c,%s", o[0], reg), true;
    }
    static const char *const cb[] = { "rlc", "rrc", "rl", "rr", "sla", "sra", "srl", "sll", NULL };
    for (int i = 0; cb[i] && !ixreg; i++) {
        if (!strcmp(mn, cb[i]) && !strcmp(o, "(hl)")) {
            return snprintf(out, n, "\t%s %s", mn, reg), true;
        }
    }
    if (!ixreg && (!strcmp(mn, "bit") || !strcmp(mn, "set") || !strcmp(mn, "res")) &&
        strlen(o) == 6 && !strcmp(o + 1, ",(hl)")) {
        return snprintf(out, n, "\t%s %c,%s", mn, o[0], reg), true;
    }
    return false;
}

/* the line after an operation on (HL): it must not need HL to still point at the local */
static bool hl_dead_after(const char *l)
{
    if (!l || z51_is_label(l)) {
        return true;
    }
    char mn[16];
    const char *ops;
    if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
        return true;
    }
    if (!strcmp(mn, "jr") || !strcmp(mn, "jp") || !strcmp(mn, "djnz") || !strcmp(mn, "ret") ||
        !strcmp(mn, "call")) {
        return strstr(ops, "(hl)") == NULL;
    }
    if (!strcmp(mn, "ld") && !strncmp(ops, "hl,", 3)) {
        return true;
    }
    char o[64];
    z51_lower_ops(ops, o, sizeof o);
    for (const char *q = o; *q; q++) { /* h, l, hl as a word */
        if ((*q == 'h' || *q == 'l') && (q == o || !z51_ident_char(q[-1]))) {
            const char *e = q + 1;
            if (*q == 'h' && *e == 'l') {
                e++;
            }
            if (!z51_ident_char(*e)) {
                return false;
            }
        }
    }
    return true;
}

/* what each routine clobbers, with what it calls, until nothing changes */
static void regs_spread(Z51Routine *rs, int nrs, int **calls, const int *ncalls)
{
    for (bool more = true; more;) {
        more = false;
        for (int k = 0; k < nrs; k++) {
            for (int c = 0; c < ncalls[k]; c++) {
                int m = rs[k].clob | rs[calls[k][c]].clob;
                if (m != rs[k].clob) {
                    rs[k].clob = m, more = true;
                }
            }
        }
    }
}

/* the routines, each after those it calls (a cycle: in the order met) */
static void regs_postorder(int k, int **calls, const int *ncalls, char *seen, int *order, int *n)
{
    if (seen[k]) {
        return;
    }
    seen[k] = 1;
    for (int c = 0; c < ncalls[k]; c++) {
        regs_postorder(calls[k][c], calls, ncalls, seen, order, n);
    }
    order[(*n)++] = k;
}

/* every routine of the program (functions, runtime routines, calls into banks: each from its label
 * to its @end), the registers each touches with what it calls, followed to the end */
Z51Routines z51_scan_routines(Z51 *r, Z51Lines *Lp)
{
    Z51Lines L = *Lp;
    /* the routines: functions, runtime routines, calls into banks (each from its label to its @end)
     */
    Z51Routine *rs = NULL;
    int nrs = 0, caprs = 0;
    for (int i = 0; i < L.n; i++) {
        char name[300], end[310];
        if (!z51_label_name(L.text[i], name, sizeof name) || strstr(name, ".@")) {
            continue;
        }
        snprintf(end, sizeof end, "%s.@end:", name);
        int j = i + 1;
        while (j < L.n && strncmp(L.text[j], end, strlen(end))) {
            j++;
        }
        if (j == L.n) {
            continue;
        }
        rs = z51_grow(rs, &caprs, nrs + 1, sizeof *rs);
        rs[nrs++] = (Z51Routine){ core_str_dup(name), i + 1, j, 0, 0, NULL };
    }
    for (int i = 0; i < r->nfns; i++) {
        int k = z51_routine_of(rs, nrs, r->fns[i]->s->label);
        if (k >= 0) {
            rs[k].f = r->fns[i];
        }
    }
    /* what each touches; then with its calls, until nothing changes (an unknown call: everything)
     */
    int **calls = core_alloc_zero((size_t)(nrs ? nrs : 1) * sizeof *calls);
    int *ncalls = core_alloc_zero((size_t)(nrs ? nrs : 1) * sizeof *ncalls);
    for (int k = 0; k < nrs; k++) {
        for (int i = rs[k].from; i < rs[k].to; i++) {
            char t[300];
            rs[k].own |= z51_line_regs(L.text[i], t, sizeof t);
            if (!t[0] || t[0] == '(') {
                continue;
            }
            int c = z51_routine_of(rs, nrs, t);
            bool local_jump =
                !strncmp(t, rs[k].name, strlen(rs[k].name)) && t[strlen(rs[k].name)] == '.';
            if (local_jump) {
                continue;
            }
            char mn[16];
            const char *ops;
            z51_split_insn(L.text[i], mn, sizeof mn, &ops);
            if (c < 0) {
                if (!strcmp(mn, "call")) {
                    rs[k].own = Z51_RG_ALL; /* a routine of an import asm, the ROM... */
                }
                continue;
            }
            calls[k] = core_realloc(calls[k], sizeof(int) * (size_t)(ncalls[k] + 1));
            calls[k][ncalls[k]++] = c;
        }
        rs[k].clob = rs[k].own;
    }
    regs_spread(rs, nrs, calls, ncalls);
    return (Z51Routines){ rs, nrs, calls, ncalls };
}

void z51_free_routines(Z51Routines *R)
{
    for (int k = 0; k < R->n; k++) {
        core_free((char *)R->rs[k].name), core_free(R->calls[k]);
    }
    core_free(R->rs), core_free(R->calls), core_free(R->ncalls);
}

/* is the local with this label dead at the head of a loop (line head, its jump back at line end)
 * that holds its first line lo? Yes when lo writes it whole and every path from the head reaches lo
 * first: no jump between them goes into the loop past lo (nor anywhere unknown), and no asm { } is
 * there. Then its value does not go round the loop, which needs it only from lo on */
bool z51_dead_at_head(Z51Lines *L, int head, int end, int lo, const char *label, bool word)
{
    char st[320], st2[320];
    snprintf(st, sizeof st, word ? "\tld (%s),hl" : "\tld (%s),a", label);
    snprintf(st2, sizeof st2, word ? "\tld (%s),de" : "\tld (%s),a", label);
    if (lo <= head || !L->text[lo] || (strcmp(L->text[lo], st) && strcmp(L->text[lo], st2))) {
        return false;
    }
    for (int i = head + 1; i < lo; i++) {
        const char *l = L->text[i];
        if (!l) {
            continue;
        }
        if (!strcmp(l, Z51_MARK_ASM)) {
            return false;
        }
        char mn[16];
        const char *ops;
        if (z51_is_comment(l) || !z51_split_insn(l, mn, sizeof mn, &ops)) {
            continue;
        }
        if (strcmp(mn, "jp") && strcmp(mn, "jr") && strcmp(mn, "djnz")) {
            continue;
        }
        if (ops[0] == '(') {
            return false;
        }
        const char *comma = strchr(ops, ',');
        char t[300];
        snprintf(t, sizeof t, "%s", comma && strcmp(mn, "djnz") ? comma + 1 : ops);
        int to = z51_find_label_line(L, t);
        if (to < 0 || (to > lo && to <= end)) {
            return false;
        }
    }
    return true;
}

/* the jump that closes a loop counts in B: DJNZ, or JP NZ / JR NZ after DEC B */
static bool counts_in_b(const Z51Lines *L, int i)
{
    char mn[16];
    const char *ops;
    if (!L->text[i] || !z51_split_insn(L->text[i], mn, sizeof mn, &ops)) {
        return false;
    }
    if (!strcmp(mn, "djnz")) {
        return true;
    }
    if ((strcmp(mn, "jp") && strcmp(mn, "jr")) || strncmp(ops, "nz,", 3)) {
        return false;
    }
    int j = i - 1;
    while (j >= 0 && (!L->text[j] || z51_is_comment(L->text[j]))) {
        j--;
    }
    return j >= 0 && !strcmp(L->text[j], "\tdec b");
}

void z51_regs_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    Z51Routines RT = z51_scan_routines(r, &L);
    Z51NameIndex names = z51_name_index(&L);
    Z51Routine *rs = RT.rs;
    int nrs = RT.n, **calls = RT.calls, *ncalls = RT.ncalls;
    /* each function's byte locals, callees before their callers: a caller then sees the registers
     * its callees took for their own locals as busy */
    int *order = core_alloc(sizeof(int) * (size_t)(nrs ? nrs : 1));
    char *seen = core_alloc_zero((size_t)(nrs ? nrs : 1));
    int norder = 0;
    for (int k = 0; k < nrs; k++) {
        regs_postorder(k, calls, ncalls, seen, order, &norder);
    }
    for (int o = 0; o < norder; o++) {
        int k = order[o];
        Z51Fn *f = rs[k].f;
        if (!f || f->recursive || f->interrupt || f->is_asm) {
            continue;
        }
        /* (an asm { } is read like the rest: the registers it touches are busy where it is, and a
         * local it names stays in memory) */
        /* each line's loop depth, and the loops (a label and the jump back to it) */
        int span = rs[k].to - rs[k].from;
        int *depth = core_alloc_zero((size_t)(span ? span : 1) * sizeof(int));
        int (*loops)[2] = core_alloc(sizeof(int[2]) * (size_t)(span ? span : 1));
        int nloops = 0;
        for (int i = rs[k].from; i < rs[k].to; i++) {
            char t[300];
            z51_line_regs(L.text[i], t, sizeof t);
            if (!t[0]) {
                continue;
            }
            for (int j = rs[k].from; j < i; j++) {
                char name[300];
                if (L.text[j] && z51_label_name(L.text[j], name, sizeof name) && !strcmp(name, t)) {
                    for (int q = j; q <= i; q++) {
                        depth[q - rs[k].from]++;
                    }
                    loops[nloops][0] = j, loops[nloops][1] = i, nloops++;
                    break;
                }
            }
        }
        /* the candidates: byte locals (to B C D E IXH IXL) and word ones (to BC DE), in the forms
         * the rewriting knows, only in this function */
        typedef struct {
            Z51Sym *s;
            int uses; /* weighed: inside loops more */
            bool cb;  /* a byte that needs B-E (a CB operation, H or L moved through it) */
            bool word;
            int lo,
                hi; /* where it lives: its first and last line, widened over the loops it crosses */
        } cand;
        cand cs[96];
        int nc = 0;
        for (int v = 0; v < f->nlocals && nc < 96; v++) {
            Z51Sym *s = f->locals[v];
            int size = z51_size_of(r, s->type);
            /* (a for ... in's element, which holds the element's address, is a word like any other
             * here) */
            if (!s->label || (size != 1 && size != 2) || z51_is_agg(r, s->type)) {
                continue;
            }
            bool word = size == 2;
            int uses = 0, lo = -1, hi = -1, named, count = z51_name_lines(&names, s->label, &named);
            bool ok = true, cb = false;
            for (int c = 0; c < count && ok; c++) {
                int i = z51_name_line(&names, named + c);
                const char *l = L.text[i];
                if (!l || z51_is_comment(l) || !z51_find_name(l, s->label)) {
                    continue;
                }
                if (i < rs[k].from ||
                    i >= rs[k].to) { /* outside its function (a caller filling it...) */
                    ok = l[0] != '\t' && strstr(l, "equ") != NULL; /* only its equ */
                    continue;
                }
                int w = 1; /* a use inside loops weighs more: 8 per level */
                for (int q = 0; q < depth[i - rs[k].from] && w < 1 << 24; q++) {
                    w *= 8;
                }
                if (lo < 0) {
                    lo = i;
                }
                hi = i;
                char want[320];
                if (word) {
                    static const char *const forms[] = { "\tld hl,(%s)", "\tld (%s),hl",
                                                         "\tld de,(%s)", "\tld (%s),de" };
                    bool known = false;
                    for (int q = 0; q < 4 && !known; q++) {
                        snprintf(want, sizeof want, forms[q], s->label), known = !strcmp(l, want);
                    }
                    if (known) {
                        uses += w;
                    } else {
                        ok = false;
                    }
                    continue;
                }
                snprintf(want, sizeof want, "\tld a,(%s)", s->label);
                if (!strcmp(l, want)) {
                    uses += w;
                    continue;
                }
                snprintf(want, sizeof want, "\tld (%s),a", s->label);
                if (!strcmp(l, want)) {
                    uses += w;
                    continue;
                }
                snprintf(want, sizeof want, "\tld hl,%s", s->label);
                int j = z51_next_line(&L, i);
                char tmp[320];
                if (!strcmp(l, want) && j >= 0 && j < rs[k].to &&
                    hl_op_to_reg(L.text[j], "b", false, tmp, sizeof tmp) &&
                    hl_dead_after(z51_next_line(&L, j) >= 0 ? L.text[z51_next_line(&L, j)]
                                                            : NULL)) {
                    if (!hl_op_to_reg(L.text[j], "ixh", true, tmp, sizeof tmp)) {
                        cb = true;
                    }
                    uses += 2 * w;
                    if (j > hi) {
                        hi = j;
                    }
                    continue;
                }
                ok = false; /* any other form: &x, an access to a part... */
            }
            if (!ok || !uses) {
                continue;
            }
            int first = lo;                 /* (its first line, where it may be written whole) */
            for (bool more = true; more;) { /* a loop it lives across: all of it */
                more = false;
                for (int q = 0; q < nloops; q++) {
                    if (loops[q][0] <= hi && loops[q][1] >= lo &&
                        (loops[q][0] < lo || loops[q][1] > hi)) {
                        if (lo == first && loops[q][0] < lo && loops[q][1] >= hi &&
                            z51_dead_at_head(&L, loops[q][0], loops[q][1], lo, s->label, word)) {
                            continue; /* written at each turn before it is read: nothing goes round
                                       */
                        }
                        if (loops[q][0] < lo) {
                            lo = loops[q][0];
                        }
                        if (loops[q][1] > hi) {
                            hi = loops[q][1];
                        }
                        more = true;
                    }
                }
            }
            cs[nc++] = (cand){ s, word ? uses * 2 : uses, cb, word, lo, hi };
        }
        /* the most used first */
        for (int a = 0; a < nc; a++) {
            for (int b = a + 1; b < nc; b++) {
                if (cs[b].uses > cs[a].uses) {
                    cand t = cs[a];
                    cs[a] = cs[b], cs[b] = t;
                }
            }
        }
        /* where a pointer would gain more in IX (ix_pass, after) than a byte local in IXH or IXL:
         * kept for it */
        typedef struct {
            const Z51Sym *s;
            int lo, hi;
            long gain;
        } ixkeep;
        ixkeep keep[8];
        int nkeep = 0;
        for (int v = 0; v < f->nlocals && nkeep < 8; v++) {
            Z51Sym *s = f->locals[v];
            if (!s->label || s->reg || z51_size_of(r, s->type) != 2 || z51_is_agg(r, s->type)) {
                continue;
            }
            Z51IxUse us[128];
            int nu, lo, hi;
            long gain;
            if (z51_ix_plan(&L, own, &RT, k, loops, nloops, depth, s, us, &nu, &lo, &hi, &gain) &&
                gain > 0) {
                keep[nkeep++] = (ixkeep){ s, lo, hi, gain };
            }
        }
        /* a register is free for a local where its range's code (and what that code calls) leaves
         * it alone and no local given it already lives */
        typedef struct {
            int bits, lo, hi;
        } given;
        given gv[96];
        int ngv = 0;
        int marks[192][2]; /* line, +range (its start) or -range (its end) */
        int nmarks = 0;
        for (int a = 0; a < nc; a++) {
            /* de_busy: D and E, not counting what reads its own DE; IXH and IXL never free where
             * IX is the ROM's or not the CPU's */
            int busy = r->profile->rom_ix || !z51_z80_family(r)->ix ? Z51_RG_IXH | Z51_RG_IXL : 0,
                de_busy = 0;
            bool de_own = false;       /* DE holds it just now (LD DE,(x)), nothing written since */
            char own_de[320];
            snprintf(own_de, sizeof own_de, "\tld de,(%s)", cs[a].s->label);
            for (int i = cs[a].lo; i <= cs[a].hi; i++) {
                char t[300];
                if (L.text[i] && !z51_is_comment(L.text[i]) &&
                    z51_find_name(L.text[i], cs[a].s->label)) {
                    de_own = cs[a].word && !strcmp(L.text[i], own_de);
                    continue; /* its own loads and stores: they become the register's */
                }
                int used = z51_line_regs(L.text[i], t, sizeof t);
                if (L.text[i] && !z51_is_comment(L.text[i])) {
                    int ch = z51_is_label(L.text[i]) ? -1 : z51_insn_changes(L.text[i]);
                    bool writes_de = ch < 0 || (ch & 1 << Z51_HV_DE);
                    de_busy |= used & (de_own && !writes_de ? ~(Z51_RG_D | Z51_RG_E) : ~0);
                    de_own = de_own && !writes_de;
                }
                busy |= used;
                char mn[16];
                const char *ops;
                if (t[0] && L.text[i] && z51_split_insn(L.text[i], mn, sizeof mn, &ops) &&
                    !strcmp(mn, "call")) {
                    int c = z51_routine_of(rs, nrs, t);
                    busy |= c < 0 ? Z51_RG_ALL : rs[c].clob;
                    de_busy |= c < 0 ? Z51_RG_ALL : rs[c].clob;
                }
            }
            for (int q = 0; q < ngv; q++) {
                if (gv[q].lo <= cs[a].hi && gv[q].hi >= cs[a].lo) {
                    busy |= gv[q].bits, de_busy |= gv[q].bits;
                }
            }
            /* a loop around its range counted in B (DJNZ, or DEC B / JP NZ made one later): B holds
             * the count all through the body, though nothing in the range touches it */
            for (int q = 0; q < nloops; q++) {
                if (loops[q][0] <= cs[a].lo && loops[q][1] >= cs[a].hi &&
                    counts_in_b(&L, loops[q][1])) {
                    busy |= Z51_RG_B;
                }
            }
            int g = -1, bits = 0;
            bool ix_better = false; /* a pointer that gains more in IX (ix_pass) than in BC / DE
                                       (about 8 T-states a use) */
            for (int q = 0; q < nkeep && cs[a].word; q++) {
                if (keep[q].s == cs[a].s && keep[q].gain > 4L * cs[a].uses) {
                    ix_better = true;
                }
            }
            if (ix_better) {
                continue;
            }
            if (cs[a].word) {
                if (!(busy & (Z51_RG_B | Z51_RG_C))) {
                    g = 6, bits = Z51_RG_B | Z51_RG_C;
                } else if (!(de_busy & (Z51_RG_D | Z51_RG_E))) {
                    g = 7, bits = Z51_RG_D | Z51_RG_E;
                }
            } else {
                bool ix_kept = false; /* (a byte saves about 5 T-states a use in IXH / IXL) */
                for (int q = 0; q < nkeep && !ix_kept; q++) {
                    ix_kept = keep[q].lo <= cs[a].hi && keep[q].hi >= cs[a].lo &&
                              keep[q].gain > 5L * cs[a].uses;
                }
                static const int prefer[Z51_RG_N] = {
                    0, 1, 2, 3, 6, 7, 4, 5
                }; /* H and L before IXH and IXL: cheaper */
                for (int o2 = 0; o2 < Z51_RG_N && g < 0; o2++) {
                    int q = prefer[o2];
                    if (!(busy & (1 << q)) && (q < 4 || q >= 6 || (!cs[a].cb && !ix_kept))) {
                        g = q, bits = 1 << q;
                    }
                }
            }
            if (g < 0) {
                continue;
            }
            gv[ngv++] = (given){ bits, cs[a].lo, cs[a].hi };
            rs[k].own |= bits;
            Z51Sym *s = cs[a].s;
            s->reg = cs[a].word || g < 6
                         ? g + 1
                         : g + 4; /* 1-6: B C D E IXH IXL; 7 BC, 8 DE; (9 IX); 10 H, 11 L */
            for (int i = rs[k].from; i < rs[k].to; i++) {
                char *l = L.text[i];
                if (!l || z51_is_comment(l) || !z51_find_name(l, s->label)) {
                    continue;
                }
                char buf[320];
                if (cs[a].word) {
                    char hi = g == 7 ? 'd' : 'b', lo = g == 7 ? 'e' : 'c';
                    bool load = strchr(l, '(') > strchr(l, ','); /* ld rr,(x) */
                    size_t ln = strlen(l);
                    bool hl = !strncmp(l, "\tld hl,", 7) || (ln > 3 && !strcmp(l + ln - 3, ",hl"));
                    if (!hl && g == 7) { /* ld de,(x) / ld (x),de with x in DE: nothing to do */
                        z51_drop(&L, i);
                        continue;
                    }
                    const char *r2 = hl ? "hl" : "de";
                    if (load) {
                        snprintf(buf, sizeof buf, "\tld %c,%c\n\tld %c,%c", r2[0], hi, r2[1], lo);
                    } else {
                        snprintf(buf, sizeof buf, "\tld %c,%c\n\tld %c,%c", hi, r2[0], lo, r2[1]);
                    }
                } else {
                    const char *R = z51_rg_names[g];
                    if (!strncmp(l, "\tld a,(", 7)) {
                        snprintf(buf, sizeof buf, "\tld a,%s", R);
                    } else if (!strncmp(l, "\tld (", 5)) {
                        snprintf(buf, sizeof buf, "\tld %s,a", R);
                    } else { /* ld hl,x / op (hl) */
                        int j = z51_next_line(&L, i);
                        hl_op_to_reg(L.text[j], R, g == 4 || g == 5, buf, sizeof buf);
                        core_free(L.text[j]);
                        L.text[j] = core_str_dup(buf);
                        z51_drop(&L, i);
                        continue;
                    }
                }
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
            }
            /* where the register holds it, for the debugger: marked before its first line and after
             * its last, once every local is rewritten (a mark makes its line a comment for the
             * rewriting) */
            s->live = ++r->nlive;
            marks[nmarks][0] = cs[a].lo, marks[nmarks][1] = s->live, nmarks++;
            marks[nmarks][0] = cs[a].hi + 1, marks[nmarks][1] = -s->live, nmarks++;
        }
        for (int q = 0; q < nmarks; q++) {
            int i = marks[q][0];
            while (i < rs[k].to && !L.text[i]) {
                i++;
            }
            char *t = z51_strf(r, ";@%slive %d\n%s", marks[q][1] < 0 ? "end " : "",
                               abs(marks[q][1]), L.text[i]);
            core_free(L.text[i]);
            L.text[i] = core_str_dup(t);
        }
        core_free(loops);
        core_free(depth);
        rs[k].clob |= rs[k].own;
        regs_spread(rs, nrs, calls, ncalls); /* to its callers */
    }
    z51_free_routines(&RT);
    core_free(order), core_free(seen), core_free(own);
    z51_name_index_free(&names);
    z51_join_out(r, &L);
}
