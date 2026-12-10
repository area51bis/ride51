/*
 * z51/z51_pass_hl.c - Pass: HL a pair, or a local, plus a little.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- HL a pair, or a local, plus a
 * little
 *
 * LD H,D / LD L,E (or B, C), or LD HL,(x) of a local, and INC HLs: HL that plus n. Along straight
 * code where neither changes, the same load again to reach that plus m (m >= n) is m - n INC HL:
 * p[0], p[1], p[2] through a pointer in DE are LD H,D / LD L,E once, then INC HL, INC HL; a pointer
 * in memory moved on (bg += 3) after a copy from it left HL at bg + 2 is INC HL. A local only when
 * nothing takes its address (every mention of it is (x)): no write through a pointer reaches it */
static bool only_in_parens(Z51Lines *L, const char *label)
{
    size_t n = strlen(label);
    for (int i = 0; i < L->n; i++) {
        const char *l = L->text[i];
        if (!l || z51_is_comment(l) || (l[0] != '\t' && strstr(l, "equ"))) {
            continue;
        }
        for (const char *q = l; (q = z51_find_name(q, label)) != NULL; q += n) {
            if (q == l || q[-1] != '(' || q[n] != ')') {
                return false;
            }
        }
    }
    return true;
}

void z51_hl_offset_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    char src[200] =
        ""; /* HL is this plus off: "d" (DE), "b" (BC), a local's "(label)"; "" unknown */
    int off = 0;
    for (int i = 0; i < L.n; i++) {
        const char *l = L.text[i];
        if (!l || z51_is_comment(l)) {
            continue;
        }
        if (z51_is_label(l) || own[i]) {
            src[0] = 0;
            continue;
        }
        /* a load: LD H,D / LD L,E, LD H,B / LD L,C, LD HL,(local); the INC HLs after it */
        char what[200] = "", x[160];
        int last = i, used = 0;
        if (!strcmp(l, "\tld h,d") || !strcmp(l, "\tld h,b")) {
            int j = z51_next_line(&L, i);
            if (j >= 0 && !own[j] && !strcmp(L.text[j], l[6] == 'd' ? "\tld l,e" : "\tld l,c")) {
                snprintf(what, sizeof what, "%c", l[6]), last = j;
            }
        } else if (sscanf(l, "\tld hl,(%159[^)])%n", x, &used) == 1 && !l[used] && strchr(x, '.') &&
                   x[0] != '@' && only_in_parens(&L, x)) {
            snprintf(what, sizeof what, "(%s)", x);
        }
        if (what[0]) {
            int incs[8], n = 0, q = z51_next_line(&L, last);
            while (q >= 0 && n < 8 && !own[q] && !strcmp(L.text[q], "\tinc hl")) {
                incs[n++] = q, q = z51_next_line(&L, q);
            }
            if (!strcmp(src, what) && off >= 0 && off <= n) { /* HL is that plus off already
                                                                 (not below it: a DEC HL): the
                                                                 INCs left */
                for (int t = i; t <= last; t++) {
                    if (L.text[t] && !z51_is_comment(L.text[t])) {
                        z51_drop(&L, t);
                    }
                }
                for (int t = 0; t < off; t++) {
                    z51_drop(&L, incs[t]);
                }
            }
            snprintf(src, sizeof src, "%s", what), off = n;
            i = n ? incs[n - 1] : last;
            continue;
        }
        if (!strcmp(l, "\tinc hl")) {
            off++;
            continue;
        }
        if (!strcmp(l, "\tdec hl")) {
            off--;
            continue;
        }
        char mn[16];
        const char *ops;
        if (!z51_split_insn(l, mn, sizeof mn, &ops) || !strcmp(mn, "jp") || !strcmp(mn, "jr") ||
            !strcmp(mn, "djnz") || !strcmp(mn, "call") || !strcmp(mn, "ret") ||
            !strcmp(mn, "rst") || !strcmp(mn, "reti") || !strcmp(mn, "retn") ||
            !strcmp(mn, "halt")) {
            src[0] = 0;
            continue;
        }
        if (src[0] == '(') { /* the local written: by HL, it is HL now; else unknown */
            char st[220];
            snprintf(st, sizeof st, "\tld %s,hl", src);
            if (!strcmp(l, st)) {
                off = 0;
                continue;
            }
            if (strstr(l, src)) {
                src[0] = 0;
            }
        }
        int ch = z51_insn_changes(l);
        if (ch < 0 || ch & (1 << Z51_HV_HL) || (!strcmp(src, "d") && ch & (1 << Z51_HV_DE)) ||
            (!strcmp(src, "b") && ch & (1 << Z51_HV_BC))) {
            src[0] = 0;
        }
    }
    core_free(own);
    z51_join_out(r, &L);
}
