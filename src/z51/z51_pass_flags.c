/*
 * z51/z51_pass_flags.c - Pass: A and the flags still needed.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- A and the flags: still needed?
 *
 * From a line on, whether A (or the flags) may still be read before being written: following the
 * code, both ways of a conditional jump, an unconditional one to its label; a call, a return, an
 * unknown jump or too long a way count as read (the answer is always safe). */

enum { LV_A = 1, LV_FZ = 2, LV_FC = 4, LV_FO = 8 /* S, P/V */, LV_F = 14 };

/* what an instruction does with A and the flags: reads (LV_*), writes (LV_*, wholly); its jump:
 * 0 none, 1 always (to target), 2 conditional (to target), 3 a return, 4 out of sight (a call...)
 */
static void insn_af(const char *l, int *reads, int *writes, int *jump, char *target, size_t tn)
{
    char mn[16];
    const char *ops;
    *reads = *writes = *jump = 0;
    target[0] = 0;
    if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
        return;
    }
    char o[96];
    snprintf(o, sizeof o, "%s", ops);
    for (char *q = o; *q; q++) {
        if (*q == ';') {
            *q = 0;
        } else {
            *q = (char)z51_lower(*q);
        }
    }
    size_t on = strlen(o);
    while (on && (o[on - 1] == ' ' || o[on - 1] == '\t')) {
        o[--on] = 0;
    }
    const char *comma = strchr(o, ',');
    char cc[4] = "";
    if (comma && comma - o <= 2) {
        snprintf(cc, sizeof cc, "%.*s", (int)(comma - o), o);
    }
    bool cond = z51_cond_word(cc);
    int ccmask = !cond                                     ? 0
                 : (!strcmp(cc, "z") || !strcmp(cc, "nz")) ? LV_FZ
                 : (!strcmp(cc, "c") || !strcmp(cc, "nc")) ? LV_FC
                                                           : LV_FO;
    if (!strcmp(mn, "jr") || !strcmp(mn, "jp") || !strcmp(mn, "djnz")) {
        const char *t = cond ? comma + 1 : o;
        if (t[0] == '(') {
            *jump = 4;
            return;
        }
        snprintf(target, tn, "%s", t);
        *jump = cond || !strcmp(mn, "djnz") ? 2 : 1;
        *reads |= ccmask;
        return;
    }
    if (!strcmp(mn, "ret")) {
        *jump = 3, *reads |= ccmask;
        return;
    }
    if (!strcmp(mn, "call") && !cond &&
        o[0] != '(') { /* the routine: what it reads is the caller's question */
        snprintf(target, tn, "%s", o);
        *jump = 5;
        return;
    }
    if (!strcmp(mn, "call") || !strcmp(mn, "reti") || !strcmp(mn, "retn") || !strcmp(mn, "rst") ||
        !strcmp(mn, "halt")) {
        *jump = 4;
        return;
    }
    bool a_op = !strncmp(o, "a,", 2) || !strcmp(o, "a");
    bool wide = (!strncmp(o, "hl", 2) || !strncmp(o, "ix", 2) || !strncmp(o, "iy", 2) ||
                 !strncmp(o, "sp", 2) || !strncmp(o, "bc", 2) || !strncmp(o, "de", 2)) &&
                (!o[2] || o[2] == ','); /* (a pair; not IXH, IXL) */
    /* the flags */
    if (!strcmp(mn, "adc") || !strcmp(mn, "sbc") || !strcmp(mn, "rla") || !strcmp(mn, "rra") ||
        !strcmp(mn, "rl") || !strcmp(mn, "rr") || !strcmp(mn, "ccf")) {
        *reads |= LV_FC;
    }
    if (!strcmp(mn, "daa")) {
        *reads |= LV_F;
    }
    static const char *const all[] = { "and", "or",  "xor", "cp", "sub", "neg", "sla", "sra", "srl",
                                       "sll", "rlc", "rrc", "rl", "rr",  "adc", "sbc", NULL };
    for (int i = 0; all[i]; i++) {
        if (!strcmp(mn, all[i]) && !wide) {
            *writes |= LV_F;
        }
    }
    if (!strcmp(mn, "add") && a_op) {
        *writes |= LV_F;
    }
    if ((!strcmp(mn, "add") || !strcmp(mn, "adc") || !strcmp(mn, "sbc")) && wide) {
        *writes |= LV_FC;
    }
    if ((!strcmp(mn, "inc") || !strcmp(mn, "dec")) && !wide) {
        *writes |= LV_FZ | LV_FO; /* not the carry */
    }
    if (!strcmp(mn, "rlca") || !strcmp(mn, "rrca") || !strcmp(mn, "rla") || !strcmp(mn, "rra") ||
        !strcmp(mn, "scf")) {
        *writes |= LV_FC;
    }
    if (!strcmp(mn, "bit")) {
        *writes |= LV_FZ;
    }
    if ((!strcmp(mn, "push") || !strcmp(mn, "pop")) && !strcmp(o, "af")) {
        if (mn[1] == 'u') {
            *reads |= LV_A | LV_F;
        } else {
            *writes |= LV_A | LV_F;
        }
        return;
    }
    if (!strcmp(mn, "ex") && strstr(o, "af")) {
        *reads |= LV_A | LV_F, *writes = 0;
        return;
    }
    /* A */
    if (!strcmp(mn, "ld")) {
        if (!strncmp(o, "a,", 2)) {
            *(strcmp(o + 2, "a") ? writes : reads) |= LV_A;
        } else if (comma && !strcmp(comma + 1, "a")) {
            *reads |= LV_A;
        }
        return;
    }
    if (!strcmp(mn, "in")) { /* IN A,(n): A is the port's high byte */
        if (a_op) {
            *reads |= LV_A;
        }
        return;
    }
    if (!strcmp(mn, "out")) {
        if (comma && !strcmp(comma + 1, "a")) {
            *reads |= LV_A;
        }
        return;
    }
    if ((!strcmp(mn, "xor") || !strcmp(mn, "sub")) && !strcmp(o, "a")) {
        *writes |= LV_A;
        return;
    }
    static const char *const alu[] = { "add", "adc", "sub", "sbc", "and", "or", "xor", "cp", NULL };
    for (int i = 0; alu[i]; i++) {
        if (!strcmp(mn, alu[i]) && !wide) {
            *reads |= LV_A;
        }
    }
    static const char *const aops[] = { "cpl", "neg", "rlca", "rrca", "rla", "rra", "daa", NULL };
    for (int i = 0; aops[i]; i++) {
        if (!strcmp(mn, aops[i])) {
            *reads |= LV_A;
        }
    }
    static const char *const regops[] = { "inc", "dec", "rlc", "rrc", "rl", "rr",
                                          "sla", "sra", "srl", "sll", NULL };
    for (int i = 0; regops[i]; i++) {
        if (!strcmp(mn, regops[i]) && !strcmp(o, "a")) {
            *reads |= LV_A;
        }
    }
    if ((!strcmp(mn, "bit") || !strcmp(mn, "set") || !strcmp(mn, "res")) && comma &&
        !strcmp(comma + 1, "a")) {
        *reads |= LV_A;
    }
}

int z51_find_label_line(Z51Lines *L, const char *name)
{
    size_t n = strlen(name);
    for (int i = 0; i < L->n; i++) {
        if (L->text[i] && !strncmp(L->text[i], name, n) && L->text[i][n] == ':') {
            return i;
        }
    }
    return -1;
}

/* does a call read A? A Z51 function only with a parameter in A; the runtime's word routines
 * never; the rest (byte routines, assembly) may */
static bool call_reads_a(const Z51 *r, const char *target)
{
    static const char *const words[] = { "@mul16",   "@div16",  "@div16s",  "@mulfix",
                                         "@mulsfix", "@divfix", "@divsfix", NULL };
    for (int i = 0; words[i]; i++) {
        if (!strcmp(target, words[i])) {
            return false;
        }
    }
    if (!strncmp(target, "@far.", 5)) {
        target += 5;
    }
    for (int i = 0; r && i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (strcmp(f->s->label, target)) {
            continue;
        }
        if (f->is_asm || f->external) {
            return true;
        }
        for (int k = 0; k < f->nparams; k++) {
            if (f->params[k].reg == Z51_R_A) {
                return true;
            }
        }
        return false;
    }
    return true;
}

/* may any of `what` (LV_*) be read from line i on? at_ret: what a RET of this function still needs
 * (its result: A, the carry, zero). A call reads what its routine takes (call_reads_a; never the
 * flags) and leaves A and the flags changed: the generated code never counts on them across one */
static bool live_from(Z51Lines *L, int i, int what, int at_ret, int depth)
{
    if (depth > 6) {
        return true;
    }
    for (int steps = 0; i >= 0 && i < L->n && steps < 60 && what; i++, steps++) {
        if (!L->text[i]) {
            continue;
        }
        int rd, wr, jump;
        char t[300];
        insn_af(L->text[i], &rd, &wr, &jump, t, sizeof t);
        if ((rd & LV_FC) && (!strcmp(L->text[i], "\trra") || !strcmp(L->text[i], "\trla"))) {
            /* RRA / RLA whose A the next instruction overwrites without reading it (LD A,x: the
             * carry idiom's first half): the carry going in reaches only that dead bit */
            int n = i + 1;
            while (n < L->n && (!L->text[n] || z51_is_comment(L->text[n]))) {
                n++;
            }
            int rd2, wr2, j2;
            char t2[300];
            if (n < L->n && !z51_is_label(L->text[n]) && !strncmp(L->text[n], "\tld a,", 6)) {
                insn_af(L->text[n], &rd2, &wr2, &j2, t2, sizeof t2);
                if (!(rd2 & LV_A) && (wr2 & LV_A) && !j2) {
                    rd &= ~LV_FC;
                }
            }
        }
        if (rd & what) {
            return true;
        }
        what &= ~wr;
        if (!what) {
            return false;
        }
        if (jump == 3) {
            if (what & at_ret) {
                return true;
            }
            if (!strcmp(L->text[i], "\tret")) {
                return false; /* (a RET cc goes on: handled as conditional) */
            }
            continue;
        }
        if (jump == 4) {
            return true;
        }
        if (jump == 5) {
            if ((what & LV_A) && call_reads_a(L->r, t)) {
                return true;
            }
            what &= ~(LV_A | LV_F);
            if (!what) {
                return false;
            }
            continue;
        }
        if (jump == 1 || jump == 2) {
            int to = z51_find_label_line(L, t);
            if (to < 0) {
                return true;
            }
            if (jump == 1) {
                i = to; /* (the loop's i++ goes past the label) */
                continue;
            }
            if (live_from(L, to + 1, what, at_ret, depth + 1)) {
                return true;
            }
        }
    }
    return what != 0;
}

/* the bit of a power of two, or -1 */
static int one_bit(int v)
{
    for (int b = 0; b < 8; b++) {
        if (v == 1 << b) {
            return b;
        }
    }
    return -1;
}

/* what a RET still needs (LV_*: the result) in the routine a line starts (a label without a '.'),
 * else `now` */
static int ret_needs(Z51 *r, const char *l, int now)
{
    char fname[300];
    if (!l || !z51_label_name(l, fname, sizeof fname) || strchr(fname, '.')) {
        return now;
    }
    int at_ret = LV_A | LV_F;
    for (int q = 0; q < r->nfns; q++) {
        Z51Fn *f = r->fns[q];
        if (!strcmp(f->s->label, fname) && !f->is_asm) {
            at_ret = f->rtype == Z51_T_VOID || z51_word_like(r, f->rtype) ? 0
                     : f->rreg == Z51_F_CARRY                             ? LV_FC
                     : f->rreg == Z51_F_ZERO                              ? LV_FZ
                     : f->rreg == Z51_R_A                                 ? LV_A
                                                                          : 0;
            if (f->interrupt) {
                at_ret = LV_A | LV_F;
            }
        }
    }
    return at_ret;
}

/* PUSH rr / ... / POP rr (AF, BC, DE, HL) along straight code where nothing between changes rr
 * or the stack (for AF: A, and the flags unless nothing reads them after): both go */
static void pushes_undone(Z51 *r, Z51Lines *L, const bool *own)
{
    static const char *const pairs[] = { "af", "hl", "de", "bc", NULL };
    static const int hv[] = { 1 << Z51_HV_A, 1 << Z51_HV_HL, 1 << Z51_HV_DE, 1 << Z51_HV_BC };
    int at_ret = LV_A | LV_F;
    for (int i = 0; i < L->n; i++) {
        const char *a = L->text[i];
        at_ret = ret_needs(r, a, at_ret);
        if (!a || own[i] || strncmp(a, "\tpush ", 6)) {
            continue;
        }
        int p = -1;
        for (int k = 0; pairs[k]; k++) {
            if (!strcmp(a + 6, pairs[k])) {
                p = k;
            }
        }
        if (p < 0) {
            continue;
        }
        char pop[16];
        snprintf(pop, sizeof pop, "\tpop %s", pairs[p]);
        bool flags = false;
        int q = z51_next_line(L, i);
        for (int steps = 0; q >= 0 && steps < 16; q = z51_next_line(L, q), steps++) {
            const char *t = L->text[q];
            char mn[16];
            const char *ops;
            if (own[q] || z51_is_label(t) || !strcmp(t, pop) ||
                !z51_split_insn(t, mn, sizeof mn, &ops)) {
                break;
            }
            int rd, wr, jump, ch = z51_insn_changes(t);
            char to[300];
            insn_af(t, &rd, &wr, &jump, to, sizeof to);
            if (jump || ch < 0 || ch & hv[p] || !strcmp(mn, "push") || !strcmp(mn, "pop") ||
                strstr(ops, "sp") || (p == 0 && wr & LV_A)) {
                q = -1;
                break;
            }
            flags |= p == 0 && (wr & LV_F);
        }
        int after = q >= 0 && L->text[q] && !strcmp(L->text[q], pop) ? z51_next_line(L, q) : -1;
        if (after >= 0 && (!flags || !live_from(L, after, LV_F, at_ret, 0))) {
            z51_drop(L, i), z51_drop(L, q);
        }
    }
}

/* bits through SET / RES / BIT and the carry, where A and the flags are not needed after:
 *   LD A,r / OR 2^n / LD r,a       -> SET n,r      (and AND ~2^n: RES n,r)
 *   LD A,r / AND 2^n / JR Z|NZ,L   -> BIT n,r / JR
 *   AND 1 / JR Z|NZ,L              -> RRCA / JR NC|C,L   (AND 128: RLCA) */
void z51_bits_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    int at_ret = LV_A | LV_F; /* what the current function's RET needs (its result) */
    for (int i = 0; i < L.n; i++) {
        char *a = L.text[i];
        at_ret = ret_needs(r, a, at_ret);
        if (!a || z51_is_comment(a) || z51_is_label(a) || own[i]) {
            continue;
        }
        int j = z51_next_line(&L, i);
        if (j < 0) {
            break;
        }
        int k = z51_next_line(&L, j);
        char *b = L.text[j], *c = k >= 0 ? L.text[k] : NULL;
        char reg[8], reg2[8];
        int v, used = 0;
        /* DEC r / LD A,r / OR A (a count tested again after DEC set Z): the LD and the OR go when A
         * and the flags DEC leaves otherwise (carry, sign, P/V) are not needed after; a label
         * between them that nothing names is no way in */
        if (sscanf(a, "\tdec %7[a-z]%n", reg, &used) == 1 && !a[used] && strlen(reg) <= 3 &&
            strcmp(reg, "a") && strchr("bcdehli", reg[0]) &&
            (strlen(reg) == 1 || !strcmp(reg, "ixh") || !strcmp(reg, "ixl"))) {
            int q = j;
            char lname[300];
            while (q >= 0 && L.text[q] && z51_label_name(L.text[q], lname, sizeof lname) &&
                   !z51_label_named(&L, lname, q)) {
                q = z51_next_line(&L, q);
            }
            int q2 = q >= 0 ? z51_next_line(&L, q) : -1;
            char want[32];
            snprintf(want, sizeof want, "\tld a,%s", reg);
            if (q >= 0 && q2 >= 0 && !own[q] && !own[q2] && !strcmp(L.text[q], want) &&
                !strcmp(L.text[q2], "\tor a") &&
                !live_from(&L, q2 + 1, LV_A | LV_FC | LV_FO, at_ret, 0)) {
                z51_drop(&L, q), z51_drop(&L, q2);
                continue;
            }
        }
        /* LD A,x / LD y,A where A is not needed after: LD y,x (no IXH / IXL with H / L) */
        if (!own[j] && !z51_is_label(b) && sscanf(a, "\tld a,%7[a-z]%n", reg, &used) == 1 &&
            !a[used]) {
            int u2 = 0;
            static const char *const rr[] = { "b", "c", "d", "e", "h", "l", "ixh", "ixl", NULL };
            bool rx = false, ry = false;
            if (sscanf(b, "\tld %7[a-z],a%n", reg2, &u2) == 1 && !b[u2]) {
                for (int q = 0; rr[q]; q++) {
                    rx |= !strcmp(reg, rr[q]), ry |= !strcmp(reg2, rr[q]);
                }
            }
            bool ixr = reg[0] == 'i' || reg2[0] == 'i',
                 hl = strchr("hl", reg[0]) || strchr("hl", reg2[0]);
            if (rx && ry && strcmp(reg, reg2) && !(ixr && hl) &&
                !live_from(&L, j + 1, LV_A, at_ret, 0)) {
                char buf[32];
                snprintf(buf, sizeof buf, "\tld %s,%s", reg2, reg);
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
                z51_drop(&L, j);
                continue;
            }
            used = 0;
        }
        /* LD A,m / LD r,A where A is not needed after: LD r,m (m: (HL), (IX+d), (IY+d) or a number;
         * r one of B C D E H L) */
        if (!own[j] && !z51_is_label(b) && !strncmp(a, "\tld a,", 6)) {
            const char *m = a + 6;
            bool mem = !strcmp(m, "(hl)") || !strncmp(m, "(ix", 3) || !strncmp(m, "(iy", 3);
            bool num = isdigit((unsigned char)m[0]) && strspn(m, "0123456789") == strlen(m);
            int u2 = 0;
            if ((mem || num) && sscanf(b, "\tld %7[a-z],a%n", reg2, &u2) == 1 && !b[u2] &&
                strlen(reg2) == 1 && strchr("bcdehl", reg2[0]) &&
                !live_from(&L, j + 1, LV_A, at_ret, 0)) {
                char buf[64];
                snprintf(buf, sizeof buf, "\tld %s,%s", reg2, m);
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
                z51_drop(&L, j);
                continue;
            }
        }
        /* LD A,x whose A nothing reads (written again first, or never): it goes (not LD A,I / R:
         * they set flags) */
        if (!strncmp(a, "\tld a,", 6) && strcmp(a + 6, "i") && strcmp(a + 6, "r") &&
            !live_from(&L, j, LV_A, at_ret, 0)) {
            z51_drop(&L, i);
            continue;
        }
        if (z51_is_label(b) || !c || z51_is_label(c) || own[j] || own[k]) {
            continue;
        }
        /* ld a,r / or|and K / ld r,a */
        if (sscanf(a, "\tld a,%7[bcdehl]%n", reg, &used) == 1 && !a[used] && strlen(reg) == 1 &&
            sscanf(c, "\tld %7[bcdehl],a%n", reg2, &used) == 1 && !c[used] && !strcmp(reg, reg2)) {
            int op = !strncmp(b, "\tor ", 4) ? 1 : !strncmp(b, "\tand ", 5) ? 2 : 0;
            if (op && sscanf(b + (op == 1 ? 4 : 5), "%d%n", &v, &used) == 1 &&
                !b[(op == 1 ? 4 : 5) + used]) {
                int bit = one_bit(op == 1 ? v : (~v & 0xFF));
                int after = z51_next_line(&L, k);
                if (bit >= 0 && !live_from(&L, k + 1, LV_A | LV_F, at_ret, 0)) {
                    char buf[32];
                    snprintf(buf, sizeof buf, "\t%s %d,%s", op == 1 ? "set" : "res", bit, reg);
                    core_free(L.text[i]);
                    L.text[i] = core_str_dup(buf);
                    z51_drop(&L, j), z51_drop(&L, k);
                    (void)after;
                    continue;
                }
            }
        }
        /* ld a,r / srl a (a shift, a rotation, inc, dec) / ld r,a -> srl r, where A is not needed
         * after: the flags are the same (the same value); ADD A,A as SLA r only where S / P/V are
         * not needed */
        if (sscanf(a, "\tld a,%7[bcdehl]%n", reg, &used) == 1 && !a[used] && strlen(reg) == 1 &&
            sscanf(c, "\tld %7[bcdehl],a%n", reg2, &used) == 1 && !c[used] && !strcmp(reg, reg2)) {
            static const char *const one[] = { "\tsrl a", "\tsla a",   "\tsra a", "\trl a",
                                               "\trr a",  "\trlc a",   "\trrc a", "\tinc a",
                                               "\tdec a", "\tadd a,a", NULL };
            int op = -1;
            for (int q = 0; one[q] && op < 0; q++) {
                if (!strcmp(b, one[q])) {
                    op = q;
                }
            }
            int need = LV_A | (op == 9 ? LV_FO : 0);
            if (op >= 0 && !live_from(&L, k + 1, need, at_ret, 0)) {
                char buf[32];
                const char *mn = op == 9 ? "sla" : one[op] + 1;
                char m2[8];
                snprintf(m2, sizeof m2, "%.*s", (int)strcspn(mn, " "), mn);
                snprintf(buf, sizeof buf, "\t%s %s", m2, reg);
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
                z51_drop(&L, j), z51_drop(&L, k);
                continue;
            }
            if (op >= 0 &&
                op != 9) { /* A needed: op r / ld a,r (the same flags, A the same value) */
                const char *mn = one[op] + 1;
                char buf[32], back[16];
                snprintf(buf, sizeof buf, "\t%.*s %s", (int)strcspn(mn, " "), mn, reg);
                snprintf(back, sizeof back, "\tld a,%s", reg);
                core_free(L.text[i]), core_free(L.text[j]);
                L.text[i] = core_str_dup(buf), L.text[j] = core_str_dup(back);
                z51_drop(&L, k);
                continue;
            }
        }
        /* ld a,ixh / inc a (dec a) / ld ixh,a: inc ixh / ld a,ixh (IXL the same; the same flags,
         * A the same value) */
        char store[16];
        snprintf(store, sizeof store, "\tld ix%c,a", a[8]);
        if ((!strcmp(a, "\tld a,ixh") || !strcmp(a, "\tld a,ixl")) &&
            (!strcmp(b, "\tinc a") || !strcmp(b, "\tdec a")) && !strcmp(c, store)) {
            char op[16], back[16];
            snprintf(op, sizeof op, "\t%.3s ix%c", b + 1, a[8]);
            snprintf(back, sizeof back, "\tld a,ix%c", a[8]);
            core_free(L.text[i]), core_free(L.text[j]);
            L.text[i] = core_str_dup(op), L.text[j] = core_str_dup(back);
            z51_drop(&L, k);
            continue;
        }
        /* ld a,r / and 2^n / jr z|nz,L  and  and 1|128 / jr z|nz,L */
        int jz = !strncmp(c, "\tjr z,", 6) || !strncmp(c, "\tjp z,", 6);
        int jnz = !strncmp(c, "\tjr nz,", 7) || !strncmp(c, "\tjp nz,", 7);
        bool and_b =
            !strncmp(b, "\tand ", 5) && sscanf(b + 5, "%d%n", &v, &used) == 1 && !b[5 + used];
        if ((jz || jnz) && and_b) {
            const char *target = strchr(c, ',') + 1;
            int to = z51_find_label_line(&L, target);
            /* BIT keeps the carry and S / P/V as they were, AND changed them: none may be needed
             * after */
            int need = LV_A | LV_FC | LV_FO;
            bool dead = to >= 0 && !live_from(&L, k + 1, need, at_ret, 0) &&
                        !live_from(&L, to + 1, need, at_ret, 0);
            int bit = one_bit(v);
            if (dead && bit >= 0 && sscanf(a, "\tld a,%7[bcdehl]%n", reg, &used) == 1 && !a[used] &&
                strlen(reg) == 1) {
                char buf[32];
                snprintf(buf, sizeof buf, "\tbit %d,%s", bit, reg);
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
                z51_drop(&L, j);
                continue;
            }
            /* RRCA keeps zero and S / P/V as they were, AND changed them; the carry is what jumps
             * now */
            need = LV_A | LV_FZ | LV_FO | LV_FC;
            if ((v == 1 || v == 128) && to >= 0 && !live_from(&L, k + 1, need, at_ret, 0) &&
                !live_from(&L, to + 1, need, at_ret, 0)) {
                char buf[320];
                core_free(L.text[j]);
                L.text[j] = core_str_dup(v == 1 ? "\trrca" : "\trlca");
                snprintf(buf, sizeof buf, "\t%.2s %s,%s", c + 1, jz ? "nc" : "c", target);
                core_free(L.text[k]);
                L.text[k] = core_str_dup(buf);
            }
        }
    }
    pushes_undone(r, &L, own); /* (after: the loads above may have left A alone between them) */
    core_free(own);
    z51_join_out(r, &L);
}
