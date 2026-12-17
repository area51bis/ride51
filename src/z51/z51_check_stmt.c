/*
 * z51/z51_check_stmt.c - Checking: statements and blocks.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- statements */

static bool has_break(const Z51Stmt *s, bool inner)
{
    for (; s; s = s->next) {
        switch (s->kind) {
        case Z51_ST_BREAK:
            if (!inner || s->label) {
                return true;
            }
            break;
        case Z51_ST_IF:
            if (has_break(s->body, inner) || has_break(s->els, inner)) {
                return true;
            }
            break;
        case Z51_ST_BLOCK:
            if (has_break(s->first, inner)) {
                return true;
            }
            break;
        case Z51_ST_WHEN:
            for (int i = 0; i < s->ncases; i++) {
                if (has_break(s->cases[i].body, inner)) {
                    return true;
                }
            }
            if (has_break(s->els, inner)) {
                return true;
            }
            break;
        case Z51_ST_WHILE:
        case Z51_ST_LOOP:
        case Z51_ST_DO:
        case Z51_ST_FOR:
        case Z51_ST_FORIN:
        case Z51_ST_REPEAT:
            if (has_break(s->body, true)) {
                return true;
            }
            break;
        }
    }
    return false;
}

bool z51_ends_flow(const Z51Stmt *s)
{
    if (!s) {
        return false;
    }
    switch (s->kind) {
    case Z51_ST_RETURN:
    case Z51_ST_BREAK:
    case Z51_ST_CONTINUE:
    case Z51_ST_FALL: return true; /* (into the next case's code, just after) */
    case Z51_ST_BLOCK: {
        const Z51Stmt *last = s->first;
        while (last && last->next) {
            last = last->next;
        }
        return z51_ends_flow(last);
    }
    case Z51_ST_IF: return s->els && z51_ends_flow(s->body) && z51_ends_flow(s->els);
    case Z51_ST_LOOP: return !has_break(s->body, false);
    }
    return false;
}

bool z51_must_return(const Z51Stmt *s)
{
    if (!s) {
        return false;
    }
    switch (s->kind) {
    case Z51_ST_RETURN: return true;
    case Z51_ST_BLOCK: {
        const Z51Stmt *last = s->first;
        while (last && last->next) {
            last = last->next;
        }
        return z51_must_return(last);
    }
    case Z51_ST_IF: return s->els && z51_must_return(s->body) && z51_must_return(s->els);
    case Z51_ST_LOOP: return !has_break(s->body, false);
    case Z51_ST_WHEN:
        if (!s->els || !z51_must_return(s->els)) {
            return false;
        }
        for (int i = 0; i < s->ncases; i++) {
            if (!z51_must_return(s->cases[i].body)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

static bool readonly_place(const Z51Node *e)
{
    switch (e->kind) {
    case Z51_N_NAME: return e->sym && e->sym->readonly;
    case Z51_N_STR:
    case Z51_N_LIT:
    case Z51_N_ARRAY: return true;
    case Z51_N_INDEX:
    case Z51_N_FIELD: return readonly_place(e->a);
    }
    return false;
}

static bool check_target(Z51 *r, Z51Node *t)
{
    if (!z51_check_expr(r, t)) {
        return false;
    }
    if (!z51_is_place(r, t) && !z51_is_bitfield(r, t)) {
        if (t->kind == Z51_N_IMM) {
            z51_err_at(r, t->line, t->col,
                       "%s is imm: its value is in the code, the calls write it", t->sym->name);
        } else if (t->kind == Z51_N_NUM && t->sym == NULL) {
            z51_err_at(r, t->line, t->col, "a constant cannot change");
        } else {
            z51_err_at(r, t->line, t->col,
                       "only a variable (or an element, a field, *p) can be assigned");
        }
        return false;
    }
    if (t->kind == Z51_N_NAME && t->sym && t->sym->loop_role) {
        const char *n = t->sym->name;
        switch (t->sym->loop_role) {
        case Z51_LOOP_COUNTER:
            z51_err_at(r, t->line, t->col, "%s is the for's count: the for moves it, nothing else",
                       n);
            break;
        case Z51_LOOP_VALUE:
            z51_err_at(
                r, t->line, t->col,
                "%s is a copy of each value: to change the array, for p in &... and *p = ...", n);
            break;
        case Z51_LOOP_POINTER:
            z51_err_at(
                r, t->line, t->col,
                "%s is the for's (each element's address): *%s or %s->field writes the element", n,
                n, n);
            break;
        default:
            z51_err_at(r, t->line, t->col, "%s is the for's index: the for moves it, nothing else",
                       n);
        }
        return false;
    }
    if (readonly_place(t)) {
        z51_err_at(r, t->line, t->col, "this is constant data: it cannot change");
        return false;
    }
    return true;
}

static void check_cond(Z51 *r, Z51Node *c)
{
    if (z51_check_expr(r, c) && c->type != Z51_T_BOOL) {
        if (c->type == Z51_T_VOID) {
            z51_err_at(r, c->line, c->col, "this gives no value to test");
        } else {
            z51_err_at(r, c->line, c->col, "a condition is a bool (write x != 0)");
        }
    }
}

/* a local of the current function: its label, its place in the frame */
void z51_add_local(Z51 *r, Z51Sym *v)
{
    Z51Fn *f = r->cur;
    const char *label = z51_strf(r, "%s.%s", f->s->label, v->name);
    for (int k = 2;; k++) {
        bool used = false;
        for (int i = 0; i < f->nlocals && !used; i++) {
            used = !strcmp(f->locals[i]->label, label);
        }
        if (!used) {
            break;
        }
        label = z51_strf(r, "%s.%s@%d", f->s->label, v->name, k);
    }
    v->label = label, v->owner = f, v->local = true;
    f->locals = z51_grow(f->locals, &f->caplocals, f->nlocals + 1, sizeof *f->locals);
    f->locals[f->nlocals++] = v;
}

static Z51Sym *hidden(Z51 *r, int type, int line)
{
    Z51Sym *v = z51_new_var(r, z51_strf(r, "@h%d", ++r->nhidden), line, 1);
    v->type = type;
    z51_add_local(r, v);
    return v;
}

/* a function's asm labels: names of its own, local to it */
void z51_check_labels(Z51 *r, Z51Fn *f)
{
    for (int i = 0; i < f->nlabels; i++) {
        const Z51AsmLabel *l = &f->labels[i];
        if (l->name[0] == '.') {
            z51_err_at(r, l->line, l->col,
                       "a label in asm is local to its function already: %s without the dot",
                       l->name);
            continue;
        }
        if (strchr(l->name, '@')) {
            z51_err_at(r, l->line, l->col, "%s: a label's name has no @", l->name);
            continue;
        }
        if (z51_reserved_by_asm(l->name)) {
            z51_err_at(r, l->line, l->col, "%s is a register or a condition, not a label", l->name);
            continue;
        }
        const Z51AsmLabel *first = z51_fn_label(f, l->name);
        if (first != l) {
            z51_err_at(r, l->line, l->col, "%s is a label already in this function (line %d)",
                       l->name, z51_unit_pos(r, r->unit, first->line).line);
            continue;
        }
        for (int k = 0; k < f->nparams && !f->is_asm; k++) {
            if (!strcmp(f->params[k].name, l->name)) {
                z51_err_at(r, l->line, l->col, "%s already names a parameter of this function",
                           l->name);
                break;
            }
        }
    }
}

static bool declare_local(Z51 *r, Z51Sym *v)
{
    const Z51AsmLabel *l = z51_fn_label(r->cur, v->name);
    if (l) {
        z51_err_at(r, v->line, v->col, "%s already names a label in this function (line %d)",
                   v->name, z51_unit_pos(r, r->unit, l->line).line);
        return false;
    }
    for (int i = 0; i < r->nscope; i++) {
        if (!strcmp(r->scope[i]->name, v->name)) {
            z51_err_at(r, v->line, v->col, "%s already names %s in this function (line %d)",
                       v->name, r->scope[i]->local ? "a local" : "something",
                       z51_unit_pos(r, r->unit, r->scope[i]->line).line);
            return false;
        }
    }
    z51_add_local(r, v);
    v->scope_end = r->blk_end;
    if (r->nscope < Z51_MAX_SCOPE) {
        r->scope[r->nscope++] = v;
    }
    return true;
}

static void push_loop(Z51 *r, const Z51Stmt *s)
{
    if (s->label) {
        for (int i = 0; i < r->nloop_names; i++) {
            if (!strcmp(r->loop_names[i], s->label)) {
                z51_err_at(r, s->line, s->col, "a loop inside another called %s", s->label);
            }
        }
    }
    if (r->nloop_names < Z51_MAX_LOOPS) {
        r->loop_names[r->nloop_names++] = s->label ? s->label : "";
    }
}

bool z51_case_type_ok(Z51 *r, const Z51Node *e, const char *what)
{
    int t = e->type;
    if (t == Z51_T_INT) {
        z51_err_at(r, e->line, e->col, "%s on a number: always the same", what);
        return false;
    }
    if (t != Z51_T_BYTE && t != Z51_T_WORD && z51_kind_of(r, t) != Z51_TY_ENUM) {
        z51_err_at(r, e->line, e->col, "%s is on a byte, a word or an enum, not %s", what,
                   z51_atn(r, t));
        return false;
    }
    return true;
}

bool z51_check_case_item(Z51 *r, Z51Node *lo, Z51Node *hi, int t)
{
    bool ok = z51_check_to(r, lo, t, NULL) && z51_coerce(r, lo, t, NULL);
    if (hi) {
        ok = ok && z51_check_to(r, hi, t, NULL) && z51_coerce(r, hi, t, NULL);
    }
    if (!ok) {
        return false;
    }
    if (lo->kind != Z51_N_NUM || (hi && hi->kind != Z51_N_NUM)) {
        z51_err_at(r, lo->line, lo->col, "a case is a value the compiler knows");
        return false;
    }
    if (hi && lo->value > hi->value) {
        z51_err_at(r, lo->line, lo->col, "%d..%d: the first is the smaller", (int)lo->value,
                   (int)hi->value);
        return false;
    }
    return true;
}

static void check_when(Z51 *r, Z51Stmt *s)
{
    if (!z51_check_expr(r, s->e) || !z51_case_type_ok(r, s->e, "when")) {
        return;
    }
    int t = s->e->type;
    for (int i = 0; i < s->ncases; i++) { /* D-5: a fall at a case's end, into the next */
        const Z51Stmt *b = s->cases[i].body, *last = b && b->kind == Z51_ST_BLOCK ? b->first : NULL;
        while (last && last->next) {
            last = last->next;
        }
        if (last && last->kind == Z51_ST_FALL) {
            if (i + 1 < s->ncases) {
                ((Z51Stmt *)last)->n = 1;
            } else {
                z51_err_at(r, last->line, last->col, "fall goes into the next case: %s",
                           s->els ? "not into else" : "this is the last");
                ((Z51Stmt *)last)->n = 1;
            }
        }
    }
    int32_t(*seen)[2] = NULL; /* each value's or range's lo and hi: no limit */
    int nseen = 0, capseen = 0;
    for (int i = 0; i < s->ncases; i++) {
        Z51Case *c = &s->cases[i];
        for (int k = 0; k < c->n; k++) {
            Z51Node *lo = c->lo[k], *hi = c->hi[k];
            if (!z51_check_case_item(r, lo, hi, t)) {
                continue;
            }
            int32_t a = lo->value, b = hi ? hi->value : lo->value;
            for (int q = 0; q < nseen; q++) {
                if (a <= seen[q][1] && b >= seen[q][0]) {
                    z51_err_at(r, lo->line, lo->col, "this value already has a case");
                    break;
                }
            }
            seen = z51_grow(seen, &capseen, nseen + 1, sizeof *seen);
            seen[nseen][0] = a, seen[nseen][1] = b, nseen++;
        }
    }
    if (t == Z51_T_BYTE || t == Z51_T_WORD) { /* every value a case (they do not overlap) */
        int32_t covered = 0;
        for (int q = 0; q < nseen; q++) {
            covered += seen[q][1] - seen[q][0] + 1;
        }
        s->exhaustive = covered == (t == Z51_T_BYTE ? 256 : 65536);
    }
    if (z51_kind_of(r, t) == Z51_TY_ENUM) { /* B-7: every value a case, or else: */
        const Z51TypeInfo *en = z51_ty(r, t);
        char missing[160] = "";
        int nmissing = 0;
        for (int v = 0; v < en->nvals; v++) {
            bool found = false;
            for (int q = 0; q < nseen && !found; q++) {
                found = en->vals[v].value >= seen[q][0] && en->vals[v].value <= seen[q][1];
            }
            if (!found && nmissing++ < 4) {
                size_t k = strlen(missing);
                snprintf(missing + k, sizeof missing - k, "%s%s", k ? ", " : "", en->vals[v].name);
            }
        }
        s->exhaustive = !nmissing;
        if (nmissing && !s->els) {
            z51_diag_at(r, Z51_D_MISSING_CASE, s->line, s->col,
                        "%s%s without a case (else: for the rest)", missing,
                        nmissing > 4 ? "..." : "");
        }
    }
    core_free(seen);
}

/* a variable's type from its first value (B-13): a bare number is a byte, one that is not a byte
 * asks for the type; -1 when told */
int z51_type_from_value(Z51 *r, const Z51Sym *v, const Z51Node *e)
{
    if (e->type == Z51_T_INT && e->value >= 0 && e->value <= 255) {
        return Z51_T_BYTE;
    }
    if (e->type == Z51_T_INT) {
        z51_err_at(r, v->line, v->col, "%d is not a byte: %s needs a type (var %s: word = %d)",
                   (int)e->value, v->name, v->name, (int)e->value);
        return -1;
    }
    if (e->type == Z51_T_VOID || e->type == Z51_T_NULL) {
        z51_err_at(r, v->line, v->col, "%s needs a type", v->name);
        return -1;
    }
    return e->type;
}

/* Whether e is a literal: an array's, a struct's or a string */
static bool is_literal(const Z51Node *e)
{
    return e->kind == Z51_N_LIT || e->kind == Z51_N_ARRAY || e->kind == Z51_N_STR;
}

/* B-5: a struct or an array is not copied by = (a literal is a value, not a copy) */
bool z51_no_agg_copy(Z51 *r, const Z51Node *e, int type)
{
    if (!z51_is_agg(r, type) || is_literal(e)) {
        return true;
    }
    z51_err_at(r, e->line, e->col, "%s is not copied by =: copy(a, b)",
               z51_kind_of(r, type) == Z51_TY_STRUCT ? "a struct" : "an array");
    return false;
}

/* a local array's or struct's value is written on every call (D-12); { i => ... } is computed
 * while compiling, so a local cannot have one (D-8) */
static void local_value(Z51 *r, const Z51Node *e, const Z51Sym *v)
{
    if (!z51_is_agg(r, v->type)) {
        return;
    }
    if (e->kind == Z51_N_ARRAY && e->computed) {
        z51_err_at(r, e->line, e->col,
                   "{ i => ... } is computed while compiling: a local cannot have one (a const "
                   "or a global can)");
        return;
    }
    z51_diag_at(r, Z51_D_LOCAL_INIT, e->line, e->col,
                "%s's value is written on every call (a const or a global's is not)", v->name);
}

/* A number of a slice's bounds as `type` (a byte or a word): a constant takes it, a byte widens
 * to a word. */
static Z51Node *as_count(Z51 *r, Z51Node *e, int type)
{
    if (e->kind == Z51_N_NUM) {
        e->type = type;
        return e;
    }
    return e->type == type ? e : z51_synth(r, Z51_N_WIDEN, e, type);
}

/* The elements a slice p[a..<b] / p[a..b] goes through: b - a (+ 1). Its first element's place
 * in s->e; its count in s->count (known) or s->e3 (a byte when a..<b of bytes, else a word). */
static bool check_slice(Z51 *r, Z51Stmt *s, Z51Node *sl)
{
    Z51Node *lo = sl->b, *hi = sl->args[0];
    bool upto = sl->op == Z51_OP_UPTO;
    if (!z51_check_expr(r, lo) || !z51_check_expr(r, hi)) {
        return false;
    }
    for (int i = 0; i < 2; i++) {
        Z51Node *e = i ? hi : lo;
        if (e->type != Z51_T_BYTE && e->type != Z51_T_WORD &&
            !(e->type == Z51_T_INT && e->value >= 0 && e->value <= 65535)) {
            z51_err_at(r, e->line, e->col, "a slice's bounds are bytes or words, not %s",
                       z51_atn(r, e->type));
            return false;
        }
    }
    Z51Node *first = z51_new_node(r, Z51_N_INDEX, &r->tok);
    first->line = sl->line, first->col = sl->col, first->a = sl->a, first->b = lo;
    if (!z51_check_expr(r, first)) {
        return false;
    }
    s->e = first;
    bool down = s->step < 0; /* a..b by -1: from a down to b (D-16) */
    if (down && upto) {
        z51_err_at(r, sl->line, sl->col, "a..<b counts up: down is a..b by -1, its end included");
        return false;
    }
    if (down) { /* the count is lo - hi + 1: as going up from hi to lo */
        Z51Node *t = lo;
        lo = hi, hi = t;
    }
    if (lo->kind == Z51_N_NUM && hi->kind == Z51_N_NUM) {
        s->count = hi->value - lo->value + (upto ? 0 : 1);
        if (s->count <= 0) {
            z51_diag_at(r, Z51_D_NEVER_RUNS, s->line, s->col,
                        "this for never runs: its end is not above its start");
            s->count = 0; /* (none: not a count to make when it runs) */
        }
        return true;
    }
    bool bytes = upto && lo->type != Z51_T_WORD && hi->type != Z51_T_WORD &&
                 (lo->kind != Z51_N_NUM || lo->value <= 255) &&
                 (hi->kind != Z51_N_NUM || hi->value <= 255);
    int type = bytes ? Z51_T_BYTE : Z51_T_WORD;
    Z51Node *n = as_count(r, hi, type);
    if (lo->kind != Z51_N_NUM || lo->value != 0) { /* p[0..<n]: n itself */
        n = z51_synth(r, Z51_N_BIN, n, type);
        n->op = '-', n->b = as_count(r, lo, type);
    }
    if (!upto) {
        Z51Node *plus = z51_synth(r, Z51_N_BIN, n, type);
        plus->op = '+', plus->b = z51_num(r, 1, type);
        n = plus;
    }
    s->e3 = n, s->count = -1;
    return true;
}

/* ---- a for over arrays' indexes, walked by pointers ---- */

/* each expression of statements s (and on, and inside them) given to fn; false as soon as fn says
 * so */
typedef bool (*ExprFn)(Z51Node *e, void *u);
static bool each_expr(Z51Stmt *s, ExprFn fn, void *u)
{
    for (; s; s = s->next) {
        Z51Node *roots[] = { s->target, s->e, s->e2, s->e3, s->cond,
                             s->kind == Z51_ST_VAR && s->var ? s->var->e : NULL };
        for (size_t i = 0; i < sizeof roots / sizeof *roots; i++) {
            if (roots[i] && !fn(roots[i], u)) {
                return false;
            }
        }
        for (int i = 0; i < s->n; i++) {
            if (!fn(s->targets[i], u) || !fn(s->values[i], u)) {
                return false;
            }
        }
        for (int c = 0; c < s->ncases; c++) {
            if (!each_expr(s->cases[c].body, fn, u)) {
                return false;
            }
        }
        if (!each_expr(s->body, fn, u) || !each_expr(s->els, fn, u) ||
            !each_expr(s->first, fn, u)) {
            return false;
        }
    }
    return true;
}

static bool has_asm(const Z51Stmt *s)
{
    for (; s; s = s->next) {
        if (s->kind == Z51_ST_ASM || has_asm(s->body) || has_asm(s->els) || has_asm(s->first)) {
            return true;
        }
        for (int c = 0; c < s->ncases; c++) {
            if (has_asm(s->cases[c].body)) {
                return true;
            }
        }
    }
    return false;
}

typedef struct {
    Z51Sym *v;       /* the for's variable */
    Z51Sym *x[2];    /* the arrays it indexes */
    Z51Sym *p[2];    /* their pointers */
    int n;
    bool call; /* a call somewhere (not a conversion) */
} IndexUse;

/* every use of v is an array variable's index, x[v], of two arrays at most; the calls seen */
static bool only_indexes(Z51Node *e, void *u)
{
    IndexUse *iu = u;
    if (!e) {
        return true;
    }
    if (e->kind == Z51_N_NAME && e->sym == iu->v) {
        return false; /* (any other use) */
    }
    iu->call |= e->kind == Z51_N_CALL && !e->cast;
    if (e->kind == Z51_N_INDEX && e->b && e->b->kind == Z51_N_NAME && e->b->sym == iu->v) {
        if (e->a->kind != Z51_N_NAME || !e->a->sym) {
            return false;
        }
        int k = 0;
        while (k < iu->n && iu->x[k] != e->a->sym) {
            k++;
        }
        if (k == iu->n) {
            if (iu->n == 2) {
                return false;
            }
            iu->x[iu->n++] = e->a->sym;
        }
        return true;
    }
    if (!only_indexes(e->a, u) || !only_indexes(e->b, u)) {
        return false;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (!only_indexes(e->args[i], u)) {
            return false;
        }
    }
    return true;
}

/* x[v] made *p (x's pointer), in place */
static bool to_pointer(Z51Node *e, void *u)
{
    IndexUse *iu = u;
    if (!e) {
        return true;
    }
    if (e->kind == Z51_N_INDEX && e->b && e->b->kind == Z51_N_NAME && e->b->sym == iu->v) {
        Z51Sym *p = iu->p[iu->x[0] == e->a->sym ? 0 : 1];
        Z51Node *n = e->b; /* (the index's node becomes the pointer's name) */
        n->sym = p, n->name = p->name, n->type = p->type;
        e->kind = Z51_N_DEREF, e->a = n, e->b = NULL;
        return true;
    }
    to_pointer(e->a, u), to_pointer(e->b, u);
    for (int i = 0; i < e->nargs; i++) {
        to_pointer(e->args[i], u);
    }
    return true;
}

/* x's element at the place `at` (an index checked) */
static Z51Node *element_at(Z51 *r, Z51Sym *x, Z51Node *at, const Z51Stmt *s)
{
    Z51Node *base = z51_new_node(r, Z51_N_NAME, &r->tok), *first = z51_new_node(r, Z51_N_INDEX,
                                                                                &r->tok);
    base->line = first->line = s->line, base->col = first->col = s->col;
    base->name = x->name, base->sym = x, base->type = x->type, base->checked = true;
    first->a = base, first->b = at;
    return z51_check_expr(r, first) ? first : NULL;
}

/* for i in a..b (a..<b, a..b by n) whose i is only an array's index, x[i]: as for p in
 * &x[a..b] by n, each x[i] *p (one pointer moved on, no address made from i each time); two arrays,
 * two pointers, where nothing in the loop calls (so that BC and DE can hold them: in memory they
 * cost more than the index). The bounds numbers, or 0..<n (n elements: none when n is 0, as the
 * for). i is gone for the debugger. */
static void index_to_pointer(Z51 *r, Z51Stmt *s)
{
    IndexUse iu = { s->var, { NULL, NULL }, { NULL, NULL }, 0, false };
    int32_t by = s->e3 ? s->e3->value : 1; /* by k (the check made it positive, s->down) */
    bool zero_upto = s->upto && s->e->kind == Z51_N_NUM && s->e->value == 0 && by == 1;
    bool known = !s->upto && s->e->kind == Z51_N_NUM && s->e2->kind == Z51_N_NUM;
    if ((!zero_upto && !known) || !s->body ||
        has_asm(s->body) || !each_expr(s->body, only_indexes, &iu) || !iu.n ||
        (iu.n == 2 && iu.call)) {
        return;
    }
    Z51Node *first[2] = { NULL, NULL };
    for (int k = 0; k < iu.n; k++) {
        if (z51_kind_of(r, iu.x[k]->type) != Z51_TY_ARRAY ||
            !(first[k] = element_at(r, iu.x[k], s->e, s))) {
            return;
        }
    }
    for (int k = 0; k < iu.n; k++) {
        iu.p[k] = hidden(r, z51_ptr_to(r, z51_ty(r, iu.x[k]->type)->elem), s->line);
        iu.p[k]->loop_role = Z51_LOOP_POINTER;
    }
    each_expr(s->body, to_pointer, &iu);
    int32_t count = !known ? -1
                    : s->down ? (s->e->value - s->e2->value) / by + 1
                              : (s->e2->value - s->e->value) / by + 1;
    Z51Node *n = known ? NULL : s->e2; /* 0..<n: n elements */
    bool big = count > 256 || (n && n->type == Z51_T_WORD);
    s->kind = Z51_ST_FORIN, s->byaddr = true, s->var = iu.p[0];
    s->elem = z51_ty(r, iu.x[0]->type)->elem;
    s->e = first[0], s->e2 = first[0]->a, s->count = count, s->e3 = n;
    s->var2 = iu.p[1], s->e4 = first[1];
    s->step = s->down ? -by : by;
    s->upto = false, s->idx = NULL, s->cond = NULL, s->h2 = NULL, s->by = NULL;
    s->h1 = hidden(r, big ? Z51_T_WORD : Z51_T_BYTE, s->line);
    iu.v->gone = true;
}

/* for e in a, for p in &a, for e, i in a; a an array, a slice of an array or a pointer
 * (p[a..<b]), or a pointer with while (for c in s while c != 0) */
static void check_forin(Z51 *r, Z51Stmt *s)
{
    Z51Node *a = s->e2, *base = a->kind == Z51_N_SLICE ? a->a : a;
    if (!z51_check_expr(r, base)) {
        return;
    }
    int kind = z51_kind_of(r, base->type);
    if (kind == Z51_TY_ARRAY) {
        if (!z51_is_place(r, base)) {
            z51_err_at(r, a->line, a->col, "for ... in goes through an array, not %s",
                       z51_atn(r, base->type));
            return;
        }
        if (s->byaddr && readonly_place(base)) {
            z51_err_at(r, a->line, a->col,
                       "this is constant data: it cannot change (for %s in ... gives its values)",
                       s->var->name);
            return;
        }
        s->count = z51_ty(r, base->type)->n;
    } else if (kind == Z51_TY_PTR) {
        if (a->kind != Z51_N_SLICE && !s->cond) {
            z51_err_at(r, a->line, a->col,
                       "a pointer has no end: for %s in p while ..., or for %s in p[0..<n]",
                       s->var->name, s->var->name);
            return;
        }
        s->count = -1;
    } else {
        z51_err_at(r, a->line, a->col, "for ... in goes through an array or a pointer, not %s",
                   z51_atn(r, base->type));
        return;
    }
    s->elem = z51_ty(r, base->type)->elem;
    a->type = base->type, a->checked = true;
    s->step = 1;
    if (s->by) { /* by n (D-16): a number, not 0 */
        if (!z51_check_expr(r, s->by)) {
            return;
        }
        if (s->by->kind != Z51_N_NUM || s->by->type == Z51_T_BOOL || !s->by->value ||
            s->by->value > 255 || s->by->value < -255) {
            z51_err_at(r, s->by->line, s->by->col,
                       "by is a number the compiler knows, not 0 (below 0: down)");
            return;
        }
        s->step = s->by->value;
    }
    if (a->kind == Z51_N_SLICE && !check_slice(r, s, a)) {
        return;
    }
    if (a->kind != Z51_N_SLICE && s->step < 0) { /* the whole array down: from its last */
        if (kind != Z51_TY_ARRAY || s->count <= 0) {
            z51_err_at(r, a->line, a->col,
                       "a pointer has no end to start from: for e in p[n..0] by -1");
            return;
        }
        Z51Node *last = z51_new_node(r, Z51_N_INDEX, &r->tok);
        last->line = a->line, last->col = a->col, last->a = base,
        last->b = z51_num(r, s->count - 1, Z51_T_WORD);
        if (!z51_check_expr(r, last)) {
            return;
        }
        s->e = last;
    }
    int32_t k = s->step < 0 ? -s->step : s->step;
    if (k > 1 && s->count > 0) { /* every k-th: count / k, rounded up */
        s->count = (s->count + k - 1) / k;
    } else if (k > 1 && s->e3) {
        Z51Node *plus = z51_synth(r, Z51_N_BIN, s->e3, s->e3->type), *div;
        plus->op = '+', plus->b = z51_num(r, k - 1, s->e3->type);
        div = z51_synth(r, Z51_N_BIN, plus, s->e3->type);
        div->op = '/', div->b = z51_num(r, k, s->e3->type);
        s->e3 = div;
    }
    int saved = r->nscope;
    if (s->byaddr) { /* each element's address: a pointer, the element written through it */
        s->var->type = z51_ptr_to(r, s->elem);
        s->var->loop_role = Z51_LOOP_POINTER;
    } else { /* each element's value: a copy, from a hidden pointer */
        if (z51_is_agg(r, s->elem)) {
            z51_err_at(r, a->line, a->col, "%s goes by its address: for %s in &%s",
                       z51_kind_of(r, s->elem) == Z51_TY_STRUCT ? "a struct" : "an array",
                       s->var->name, base->kind == Z51_N_NAME ? base->name : "...");
            return;
        }
        s->var->type = s->elem;
        s->var->loop_role = Z51_LOOP_VALUE;
        s->h2 = hidden(r, z51_ptr_to(r, s->elem), s->line);
    }
    int end = r->blk_end;
    if (s->body) {
        r->blk_end = s->body->end_line;
    }
    declare_local(r, s->var);
    bool big = s->count > 256 || (s->count < 0 && (!s->e3 || s->e3->type == Z51_T_WORD));
    if (s->idx) {
        s->idx->type = big ? Z51_T_WORD : Z51_T_BYTE;
        declare_local(r, s->idx);
        s->idx->loop_role = Z51_LOOP_INDEX;
    }
    r->blk_end = end;
    if (s->count >= 0 || s->e3) { /* the count left */
        s->h1 = hidden(r, big ? Z51_T_WORD : Z51_T_BYTE, s->line);
    }
    if (s->cond) {
        check_cond(r, s->cond);
    }
    push_loop(r, s);
    z51_check_block(r, s->body);
    r->nloop_names--;
    r->nscope = saved;
}

static void check_stmt(Z51 *r, Z51Stmt *s)
{
    switch (s->kind) {
    case Z51_ST_VAR: {
        Z51Sym *v = s->var;
        if (v->type >= 0) {
            z51_layout(r, v->type);
        }
        if (s->e && z51_check_to(r, s->e, v->type, v->name)) {
            if (v->type < 0) {
                v->type = z51_type_from_value(r, v, s->e);
                if (v->type < 0) {
                    v->type = Z51_T_BYTE;
                }
            }
            if (z51_no_agg_copy(r, s->e, v->type)) {
                z51_coerce(r, s->e, v->type, v->name);
            }
            local_value(r, s->e, v);
        } else if (v->type < 0) {
            v->type = Z51_T_BYTE;
        }
        declare_local(r, v);
        break;
    }
    case Z51_ST_ASSIGN:
        if (check_target(r, s->target) && z51_check_to(r, s->e, s->target->type, NULL) &&
            z51_no_agg_copy(r, s->e, s->target->type)) {
            z51_coerce(r, s->e, s->target->type,
                       s->target->kind == Z51_N_NAME ? s->target->name : NULL);
            if (z51_is_agg(r, s->target->type)) {   /* (only a literal gets here) */
                z51_diag_at(r, Z51_D_LITERAL_COPY, s->e->line, s->e->col,
                            "a literal assigned is copied each time (a declaration's is not)");
            }
        }
        break;
    case Z51_ST_INC:
    case Z51_ST_DEC:
        if (!check_target(r, s->target)) {
            break;
        }
        if (s->target->type != Z51_T_BYTE && s->target->type != Z51_T_WORD &&
            !z51_is_ptr(r, s->target->type)) {
            z51_err_at(r, s->line, s->col, "%s is not counted", z51_atn(r, s->target->type));
            break;
        }
        if (z51_is_bitfield(r, s->target) ||
            (z51_is_ptr(r, s->target->type) &&
             z51_size_of(r, z51_ty(r, s->target->type)->elem) != 1)) {
            /* x = x + 1 */
            Z51Node *one = z51_alloc(r, sizeof *one);
            one->kind = Z51_N_NUM, one->type = Z51_T_INT, one->value = 1, one->line = s->line,
            one->col = s->col;
            Z51Node *b = z51_alloc(r, sizeof *b);
            b->kind = Z51_N_BIN, b->op = s->kind == Z51_ST_INC ? '+' : '-', b->a = s->target,
            b->b = one, b->line = s->line, b->col = s->col;
            s->kind = Z51_ST_ASSIGN, s->e = b;
            if (z51_check_expr(r, b)) {
                z51_coerce(r, b, s->target->type, NULL);
            }
        }
        break;
    case Z51_ST_SWAP:
        for (int i = 0; i < s->n; i++) {
            if (check_target(r, s->targets[i]) &&
                z51_check_to(r, s->values[i], s->targets[i]->type, NULL)) {
                if (z51_is_agg(r, s->targets[i]->type)) {
                    z51_err_at(r, s->line, s->col, "only numbers and pointers are swapped");
                } else {
                    z51_coerce(r, s->values[i], s->targets[i]->type, NULL);
                }
            }
        }
        break;
    case Z51_ST_EXPR: z51_check_expr(r, s->e); break;
    case Z51_ST_IF:
        check_cond(r, s->cond);
        z51_check_block(r, s->body);
        if (s->els) {
            if (s->els->kind == Z51_ST_BLOCK) {
                z51_check_block(r, s->els);
            } else {
                check_stmt(r, s->els);
            }
        }
        break;
    case Z51_ST_WHILE:
    case Z51_ST_DO:
    case Z51_ST_LOOP:
        if (s->kind == Z51_ST_WHILE) {
            check_cond(r, s->cond);
        }
        push_loop(r, s);
        z51_check_block(r, s->body);
        r->nloop_names--;
        if (s->kind == Z51_ST_DO) {
            check_cond(r, s->cond);
        }
        break;
    case Z51_ST_FOR: {
        bool ok = z51_check_expr(r, s->e) && z51_check_expr(r, s->e2) &&
                  (!s->e3 || z51_check_expr(r, s->e3));
        if (!ok) {
            break;
        }
        bool never = false;
        if (s->upto && s->e3 && s->e3->kind == Z51_N_NUM && s->e3->value < 0) {
            z51_err_at(r, s->e3->line, s->e3->col,
                       "a..<b counts up: down is a..b by -1, its end included");
            break;
        }
        if (s->upto && s->e2->kind == Z51_N_NUM) { /* a..<n: a..n - 1; ..<0 never runs */
            never = s->e2->value == 0 || (s->e->kind == Z51_N_NUM && s->e->value >= s->e2->value);
            if (never) {
                z51_diag_at(r, Z51_D_NEVER_RUNS, s->line, s->col,
                            "this for never runs: its end is not above its start");
            }
            if (s->e2->value > 0) {
                s->e2->value--, s->upto = false;
            }
        }
        int t = s->vtype;
        if (t < 0) {
            int a = s->e->type, b = s->e2->type;
            if (a == Z51_T_WORD || b == Z51_T_WORD) {
                t = Z51_T_WORD;
            } else if (a == Z51_T_BYTE || b == Z51_T_BYTE) {
                t = Z51_T_BYTE;
            } else if (a == Z51_T_INT && b == Z51_T_INT) {
                t = s->e->value >= 0 && s->e->value <= 255 && s->e2->value >= 0 &&
                            s->e2->value <= 255
                        ? Z51_T_BYTE
                        : Z51_T_WORD;
            } else {
                t = a;
            }
        }
        if (t != Z51_T_BYTE && t != Z51_T_WORD) {
            z51_err_at(r, s->line, s->col, "a for counts with a byte or a word, not %s",
                       z51_atn(r, t));
            break;
        }
        if (s->e3) { /* by n: a number the compiler knows; below 0, the loop goes down */
            int32_t lim = t == Z51_T_BYTE ? 255 : 65535;
            if (s->e3->kind != Z51_N_NUM || s->e3->type == Z51_T_BOOL || s->e3->value == 0 ||
                s->e3->value > lim || s->e3->value < -lim) {
                z51_err_at(r, s->e3->line, s->e3->col,
                           "by is a number the compiler knows, not 0 (below 0: down)");
                break;
            }
            if (s->e3->value < 0) {
                s->down = true, s->e3->value = -s->e3->value;
            }
            s->e3->type = t;
        }
        if (!s->e3 && !s->upto && !never && s->e->kind == Z51_N_NUM && s->e2->kind == Z51_N_NUM &&
            s->e->value > s->e2->value) {
            z51_err_at(r, s->line, s->col, "%d..%d goes down: for %s in %d..%d by -1",
                       (int)s->e->value, (int)s->e2->value, s->var->name, (int)s->e->value,
                       (int)s->e2->value);
            break;
        }
        if (!z51_coerce(r, s->e, t, "the start") || !z51_coerce(r, s->e2, t, "the end")) {
            break;
        }
        s->var->type = t;
        s->var->loop_role = Z51_LOOP_COUNTER;
        int saved = r->nscope, end = r->blk_end;
        if (s->body) {
            r->blk_end = s->body->end_line;
        }
        declare_local(r, s->var);
        r->blk_end = end;
        if (s->e2->kind != Z51_N_NUM) {
            s->h1 = hidden(r, t, s->line); /* the end, computed once */
        }
        push_loop(r, s);
        z51_check_block(r, s->body);
        r->nloop_names--;
        r->nscope = saved;
        if (!r->nerrors) {
            index_to_pointer(r, s);
        }
        break;
    }
    case Z51_ST_FORIN: check_forin(r, s); break;
    case Z51_ST_REPEAT: {
        if (!z51_check_expr(r, s->e)) {
            break;
        }
        Z51Node *n = s->e;
        if (n->type == Z51_T_INT) {
            if (n->value < 1 || n->value > 65535) {
                z51_err_at(r, n->line, n->col, "repeat %d", (int)n->value);
                break;
            }
            n->type = n->value <= 256 ? Z51_T_BYTE : Z51_T_WORD;
            n->value &=
                n->type == Z51_T_BYTE ? 0xFF : 0xFFFF; /* 256 is 0: DEC from 0 makes 256 turns */
        }
        if (n->type != Z51_T_BYTE && n->type != Z51_T_WORD) {
            z51_err_at(r, n->line, n->col, "repeat takes a count, not %s", z51_atn(r, n->type));
            break;
        }
        s->h1 = hidden(r, n->type, s->line);
        push_loop(r, s);
        z51_check_block(r, s->body);
        r->nloop_names--;
        break;
    }
    case Z51_ST_WHEN:
        check_when(r, s);
        for (int i = 0; i <= s->ncases; i++) {
            Z51Stmt *b = i < s->ncases ? s->cases[i].body : s->els;
            if (b && b->kind == Z51_ST_BLOCK) {
                z51_check_block(r, b);
            } else if (b) {
                check_stmt(r, b);
            }
        }
        break;
    case Z51_ST_FALL:
        if (!s->n) {
            z51_err_at(r, s->line, s->col, "fall is the last statement of a case in braces");
        }
        break;
    case Z51_ST_BREAK:
    case Z51_ST_CONTINUE:
        if (!r->nloop_names) {
            z51_err_at(r, s->line, s->col, "%s outside a loop",
                       s->kind == Z51_ST_BREAK ? "break" : "continue");
        } else if (s->label) {
            bool found = false;
            for (int i = 0; i < r->nloop_names; i++) {
                found |= !strcmp(r->loop_names[i], s->label);
            }
            if (!found) {
                z51_err_at(r, s->line, s->col, "no loop called %s around here", s->label);
            }
        }
        break;
    case Z51_ST_RETURN: {
        Z51Fn *f = r->cur;
        if (!s->e) {
            if (f->rtype != Z51_T_VOID) {
                z51_err_at(r, s->line, s->col, "%s returns %s", f->s->name, z51_atn(r, f->rtype));
            }
        } else if (f->rtype == Z51_T_VOID) {
            z51_err_at(r, s->line, s->col, "%s returns nothing", f->s->name);
        } else if (z51_check_to(r, s->e, f->rtype, "the result")) {
            z51_coerce(r, s->e, f->rtype, "the result");
        }
        break;
    }
    case Z51_ST_ASM:
        z51_rewrite_asm(r, s->text, s->text_line, &s->asm_lines, &s->nasm);
        r->cur->has_asm = true;
        break;
    case Z51_ST_BLOCK: z51_check_block(r, s); break;
    }
}

void z51_check_block(Z51 *r, Z51Stmt *b)
{
    if (!b) {
        return;
    }
    int saved = r->nscope, end = r->blk_end;
    r->blk_end = b->end_line;
    for (Z51Stmt *s = b->first; s; s = s->next) {
        check_stmt(r, s);
    }
    r->nscope = saved, r->blk_end = end;
}
