/*
 * z51/z51_check_type.c - Checking: names the assembler reserves, labels, types.
 */
#include "z51/z51_internal.h"

/* the assembler's own words, which a name of the program may not be there */
bool z51_reserved_by_asm(const char *s)
{
    static const char *w[] = { "a",   "b",  "c",  "d",  "e",  "f",  "h",  "l",   "i",   "r",
                               "af",  "bc", "de", "hl", "sp", "ix", "iy", "ixh", "ixl", "iyh",
                               "iyl", "xh", "xl", "yh", "yl", "hx", "lx", "hy",  "ly",  "nz",
                               "z",   "nc", "po", "pe", "p",  "m",  NULL };
    for (int i = 0; w[i]; i++) {
        if (z51_eq_nocase(s, w[i])) {
            return true;
        }
    }
    return false;
}

/* a global's label: its name; @name when the assembler would read it as a register; a private
 * one with its unit (two files may have the same _name) */
const char *z51_global_label(Z51 *r, const Z51Sym *s)
{
    if (s->priv) {
        return z51_strf(r, "%s@%d", s->name, s->unit);
    }
    return z51_reserved_by_asm(s->name) ? z51_strf(r, "@%s", s->name) : s->name;
}

/* ================================================================ checking: types */

static void layout_array(Z51 *r, Z51TypeInfo *a)
{
    if (a->n >= 0 || !a->count) {
        return;
    }
    int saved = r->unit;
    Z51Fn *cur = r->cur;
    int nscope = r->nscope;
    r->unit = a->unit, r->cur = NULL, r->nscope = 0;
    Z51Node *c = a->count;
    a->n = 1;
    if (z51_check_expr(r, c)) {
        if (c->kind != Z51_N_NUM || c->type == Z51_T_BOOL) {
            z51_err_at(r, c->line, c->col, "an array's count is a number the compiler knows");
        } else if (c->value < 1 || c->value > 65535) {
            z51_err_at(r, c->line, c->col, "an array of %d elements", (int)c->value);
        } else {
            a->n = c->value;
        }
    }
    a->count = NULL;
    r->unit = saved, r->cur = cur, r->nscope = nscope;
}

void z51_layout(Z51 *r, int t)
{
    Z51TypeInfo *x = z51_ty(r, t);
    if (x->kind == Z51_TY_ARRAY) {
        layout_array(r, x);
        z51_layout(r, x->elem);
        if (x->n == Z51_OPEN_COUNT) {
            return; /* until its first value gives it */
        }
        x->size = x->n * z51_ty(r, x->elem)->size;
        if (x->size > 0xFFFF) {
            int saved = r->unit;
            r->unit = x->unit;
            z51_err_at(r, x->line, x->col, "%s is larger than the memory", z51_tn(r, t));
            r->unit = saved;
            x->size = 0xFFFF;
        }
    } else if (x->kind == Z51_TY_STRUCT) {
        if (x->layout == 2) {
            return;
        }
        int saved = r->unit;
        r->unit = x->unit;
        if (x->layout == 1) {
            z51_err_at(r, x->line, x->col, "%s contains itself", x->name);
            r->unit = saved;
            return;
        }
        x->layout = 1;
        int off = 0;
        for (int i = 0; i < x->nfields; i++) {
            z51_layout(r, x->fields[i].type);
            x->fields[i].off = off;
            off += z51_ty(r, x->fields[i].type)->size;
            if (x->fields[i].type == Z51_T_VOID) {
                z51_err_at(r, x->fields[i].line, x->fields[i].col, "a field of nothing");
            }
        }
        x->size = off;
        x->layout = 2;
        r->unit = saved;
    } else if (x->kind == Z51_TY_ENUM && x->exprs) {
        int saved = r->unit;
        Z51Fn *cur = r->cur;
        r->unit = x->unit, r->cur = NULL;
        int32_t next_v = 0;
        Z51Node **es = x->exprs;
        x->exprs = NULL;
        for (int i = 0; i < x->nvals; i++) {
            if (es[i] && z51_check_expr(r, es[i])) {
                if (es[i]->kind != Z51_N_NUM || es[i]->type == Z51_T_BOOL) {
                    z51_err_at(r, es[i]->line, es[i]->col,
                               "an enum's value is a number the compiler knows");
                } else {
                    next_v = es[i]->value;
                }
            }
            if (next_v < 0 || next_v > 255) {
                z51_err_at(r, x->line, x->col, "%s.%s is %d: an enum is a byte", x->name,
                           x->vals[i].name, (int)next_v);
            }
            x->vals[i].value = next_v & 0xFF;
            next_v++;
        }
        r->unit = saved, r->cur = cur;
    }
}
