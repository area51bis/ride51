/*
 * z51/z51_pass_unread.c - Passes: locals written, never read; locals with no place.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- locals written, never read
 *
 * A local whose every use is a store (LD (x),r on the Z80; STA, STX, STY, STZ x or x+k on the
 * 6502) needs none of them (a parameter its function never reads back from memory, an inline fn's
 * copy whose value went on in a register, a value kept for a second store the peephole fed from
 * A...): they go. Not when the program's own assembly names it. */

/* whether line l only writes `label` (the Z80 family's LD (label),r; the 6502's stores, a word's
 * bytes too) */
static bool only_writes(const Z51 *r, const char *l, const char *label)
{
    char x[160], rg[8];
    int used = 0;
    if (!z51_m6(r)) {
        return sscanf(l, "\tld (%159[^)]),%7[a-z]%n", x, rg, &used) == 2 && !l[used] &&
               !strcmp(x, label);
    }
    static const char *const STORES[] = { "\tsta ", "\tstx ", "\tsty ", "\tstz " };
    size_t n = strlen(label);
    for (size_t k = 0; k < CORE_ARRAY_COUNT(STORES); k++) {
        if (!strncmp(l, STORES[k], 5) && !strncmp(l + 5, label, n)) {
            const char *rest = l + 5 + n;
            if (*rest == '+') {
                rest += strspn(rest + 1, "0123456789") + 1;
            }
            return !*rest;
        }
    }
    return false;
}

void z51_unread_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    Z51NameIndex names = z51_name_index(&L);
    int *writes = core_alloc(sizeof(int) * (size_t)(L.n ? L.n : 1));
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!f->reach || f->is_inline || f->is_asm || f->is_sig) {
            continue;
        }
        for (int k = 0; k < f->nlocals; k++) {
            Z51Sym *v = f->locals[k];
            if (!v->label) {
                continue;
            }
            int nw = 0, first, count = z51_name_lines(&names, v->label, &first);
            bool only = true;
            for (int c = 0; c < count && only; c++) {
                int j = z51_name_line(&names, first + c);
                const char *l = L.text[j];
                if (!l || z51_is_comment(l) || !z51_find_name(l, v->label)) {
                    continue;
                }
                if (l[0] != '\t' && strstr(l, "equ")) {
                    continue; /* its place */
                }
                only = !own[j] && only_writes(r, l, v->label);
                if (only) {
                    writes[nw++] = j;
                }
            }
            if (only) {
                for (int q = 0; q < nw; q++) {
                    z51_drop(&L, writes[q]);
                }
            }
            if (only && nw && !v->reg) {
                v->gone = true;
            }
        }
    }
    z51_name_index_free(&names);
    core_free(writes);
    core_free(own);
    z51_join_out(r, &L);
}

/* ---------------------------------------------------------------- locals with no place
 *
 * After the passes, a local no code names (in a register all through, or never used) needs no
 * memory: it loses its place and the frames are placed again, the locals' area smaller. Not a
 * recursive function's (its frame is saved whole around its calls). The debugger finds a register's
 * local by its ranges; one with neither is gone. The area's size stays when it went round the
 * interrupt's table (the data after it placed already). */

/* the line that places `label` (label<TAB>equ ...), -1 none */
static int place_line(Z51Lines *L, const Z51NameIndex *names, const char *label, bool *named)
{
    int first, count = z51_name_lines(names, label, &first), at = -1;
    size_t n = strlen(label);
    *named = false;
    for (int c = 0; c < count; c++) {
        int j = z51_name_line(names, first + c);
        const char *l = L->text[j];
        if (!l || z51_is_comment(l)) {
            continue;
        }
        if (!strncmp(l, label, n) && !strncmp(l + n, "\tequ ", 5)) {
            at = j;
        } else {
            *named = true;
        }
    }
    return at;
}

void z51_locals_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    Z51NameIndex names = z51_name_index(&L);
    int total = 0;
    for (int i = 0; i < r->nfns; i++) {
        total += r->fns[i]->nlocals;
    }
    int *at = core_alloc(sizeof(int) * (size_t)(total ? total : 1)), n = 0;
    bool any = false;
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        for (int k = 0; k < f->nlocals; k++, n++) {
            Z51Sym *v = f->locals[k];
            bool named = true;
            at[n] = f->reach && !f->is_inline && v->label
                        ? place_line(&L, &names, v->label, &named)
                        : -1;
            if (at[n] >= 0 && !named && !f->recursive) {
                v->nomem = any = true;
                v->gone |= !v->reg;
            }
        }
    }
    if (any) {
        z51_place_frames(r);
        n = 0;
        for (int i = 0; i < r->nfns; i++) {
            Z51Fn *f = r->fns[i];
            for (int k = 0; k < f->nlocals; k++, n++) {
                Z51Sym *v = f->locals[k];
                if (at[n] < 0) {
                    continue;
                }
                char buf[300];
                snprintf(buf, sizeof buf, "%s\tequ @locals+%d", v->label, f->frame_off + v->off);
                core_free(L.text[at[n]]);
                L.text[at[n]] = v->nomem ? NULL : core_str_dup(buf);
            }
            bool named;
            const char *fl = f->recursive && f->reach ? z51_strf(r, "%s.@frame", f->s->label)
                                                      : NULL;
            int q = fl ? place_line(&L, &names, fl, &named) : -1;
            if (q >= 0) {
                char buf[300];
                snprintf(buf, sizeof buf, "%s\tequ @locals+%d", fl, f->frame_off);
                core_free(L.text[q]);
                L.text[q] = core_str_dup(buf);
            }
        }
        for (int i = 0; i < L.n; i++) {
            if (L.text[i] && !strncmp(L.text[i], "@locals:\tds ", 12)) {
                char buf[64];
                snprintf(buf, sizeof buf, "@locals:\tds %d", r->overlay);
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
            }
        }
    }
    core_free(at);
    z51_name_index_free(&names);
    z51_join_out(r, &L);
}
