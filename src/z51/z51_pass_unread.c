/*
 * z51/z51_pass_unread.c - Pass: locals written, never read.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- locals written, never read
 *
 * A local whose every use is LD (x),r (a parameter its function never reads back from memory, an
 * inline fn's copy whose value went on in a register...) needs none of them: they go. Not when the
 * program's own assembly names it. */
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
                char x[160], rg[8];
                int used = 0;
                only = !own[j] && sscanf(l, "\tld (%159[^)]),%7[a-z]%n", x, rg, &used) == 2 &&
                       !l[used] && !strcmp(x, v->label);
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
