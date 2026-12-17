/*
 * z51/z51_inline.c - An inline fn's body for one call (z51_inline_body): the parameters whose
 * arguments are numbers put in a copy of it as numbers, and what that makes known folded, so
 * the generators see the call's own code (z51_set_bg_scroll(2, x, y) writes only BG2's
 * variables, and the others stay out of the program).
 *
 * A parameter is put in when its argument is a number (after folding), it is a number, a bool,
 * an enum or bits, not in a register, and the body never writes it, takes its address or
 * has assembly (which names the copy). The copy's expressions are folded where their operands
 * became numbers (z51_fold_known), an if on a known condition is the way it takes, a when on a
 * known value the case it takes (not one that falls into the next).
 */
#include "z51/z51_internal.h"

#include <string.h>

/* ---- what the body does with a parameter --------------------------------------------------- */

static bool mentions(const Z51Node *e, const Z51Sym *s)
{
    if (!e) {
        return false;
    }
    if (e->kind == Z51_N_NAME && e->sym == s) {
        return true;
    }
    if (mentions(e->a, s) || mentions(e->b, s)) {
        return true;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (mentions(e->args[i], s) || (e->his && mentions(e->his[i], s))) {
            return true;
        }
    }
    return false;
}

/* its address taken somewhere in e */
static bool addressed(const Z51Node *e, const Z51Sym *s)
{
    if (!e) {
        return false;
    }
    if (e->kind == Z51_N_ADDR && mentions(e->a, s)) {
        return true;
    }
    if (addressed(e->a, s) || addressed(e->b, s)) {
        return true;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (addressed(e->args[i], s) || (e->his && addressed(e->his[i], s))) {
            return true;
        }
    }
    return false;
}

/* a place whose variable is s (s, s.field) */
static bool is_place_of(const Z51Node *t, const Z51Sym *s)
{
    while (t && (t->kind == Z51_N_FIELD || t->kind == Z51_N_INDEX) && !t->arrow) {
        t = t->a;
    }
    return t && t->kind == Z51_N_NAME && t->sym == s;
}

static bool stmt_touches(const Z51Stmt *st, const Z51Sym *s);

static bool chain_touches(const Z51Stmt *st, const Z51Sym *s)
{
    for (; st; st = st->next) {
        if (stmt_touches(st, s)) {
            return true;
        }
    }
    return false;
}

/* whether st (and what it holds) writes s, takes its address or has assembly */
static bool stmt_touches(const Z51Stmt *st, const Z51Sym *s)
{
    if (st->kind == Z51_ST_ASM || st->var == s || st->idx == s) {
        return true;
    }
    if (is_place_of(st->target, s)) {
        return true;
    }
    for (int i = 0; i < st->n; i++) {
        if (st->targets && is_place_of(st->targets[i], s)) {
            return true;
        }
    }
    const Z51Node *nodes[] = { st->target, st->e, st->e2, st->e3, st->e4, st->cond, st->by };
    for (size_t i = 0; i < sizeof nodes / sizeof *nodes; i++) {
        if (addressed(nodes[i], s)) {
            return true;
        }
    }
    for (int i = 0; i < st->n; i++) {
        if ((st->targets && addressed(st->targets[i], s)) ||
            (st->values && addressed(st->values[i], s))) {
            return true;
        }
    }
    if (chain_touches(st->first, s) || (st->body && chain_touches(st->body, s)) ||
        (st->els && chain_touches(st->els, s))) {
        return true;
    }
    for (int k = 0; k < st->ncases; k++) {
        if (st->cases[k].body && chain_touches(st->cases[k].body, s)) {
            return true;
        }
    }
    return false;
}

static bool known_kind(Z51 *r, int type)
{
    int k = z51_kind_of(r, type);
    return z51_is_number(type) || type == Z51_T_BOOL || k == Z51_TY_ENUM || k == Z51_TY_BITS;
}

/* ---- the copy ------------------------------------------------------------------------------ */

typedef struct {
    const Z51Sym *var[Z51_MAX_PARAMS];
    const Z51Node *value[Z51_MAX_PARAMS];
    int n;
    Z51Sym *const *from, *const *to; /* the interrupt's copy: its own locals for the original's */
    int nlocals;
    bool interrupt; /* calls to a function with an interrupt copy made to it, inline bodies
                       copied (z51_interrupt_body) */
} Bound;

static Z51Sym *own(const Bound *b, Z51Sym *s)
{
    for (int i = 0; i < b->nlocals; i++) {
        if (b->from[i] == s) {
            return b->to[i];
        }
    }
    return s;
}

static Z51Node **copy_nodes(Z51 *r, Z51Node *const *v, int n, const Bound *b);
static Z51Stmt *copy_stmt(Z51 *r, const Z51Stmt *st, const Bound *b);

/* e copied, the bound parameters numbers, folded where it can be */
static Z51Node *copy_node(Z51 *r, const Z51Node *e, const Bound *b)
{
    if (!e) {
        return NULL;
    }
    if (e->kind == Z51_N_NAME) {
        for (int i = 0; i < b->n; i++) {
            if (e->sym == b->var[i]) {
                Z51Node *c = z51_copy_node(r, b->value[i]);
                c->line = e->line, c->col = e->col;
                return c;
            }
        }
    }
    Z51Node *c = z51_copy_node(r, e);
    if (e->sym) {
        c->sym = own(b, e->sym);
    }
    if (b->interrupt && e->kind == Z51_N_CALL && !e->builtin && e->sym->f->irq_copy) {
        c->sym = e->sym->f->irq_copy->s;
    }
    if (b->interrupt && e->inl_body) {
        c->inl_body = copy_stmt(r, e->inl_body, b);
    }
    c->a = copy_node(r, e->a, b), c->b = copy_node(r, e->b, b);
    c->args = copy_nodes(r, e->args, e->nargs, b);
    c->his = copy_nodes(r, e->his, e->his ? e->nargs : 0, b);
    z51_fold_known(r, c);
    return c;
}

static Z51Node **copy_nodes(Z51 *r, Z51Node *const *v, int n, const Bound *b)
{
    if (!v || !n) {
        return (Z51Node **)v;
    }
    Z51Node **c = z51_alloc(r, sizeof *c * (size_t)n);
    for (int i = 0; i < n; i++) {
        c[i] = copy_node(r, v[i], b);
    }
    return c;
}

static Z51Stmt *copy_chain(Z51 *r, const Z51Stmt *st, const Bound *b);

static Z51Stmt *empty_block(Z51 *r, const Z51Stmt *st)
{
    Z51Stmt *c = z51_alloc(r, sizeof *c);
    memset(c, 0, sizeof *c);
    c->kind = Z51_ST_BLOCK, c->line = st->line, c->col = st->col, c->end_line = st->line;
    return c;
}

/* the case of a when that a known value takes: its index, -1 for the else, -2 when it cannot
 * be known (a value not a number, a case that falls into the next) */
static int case_taken(Z51 *r, const Z51Stmt *st, const Z51Node *v)
{
    int32_t x = z51_signed_value(v->value, v->type);
    for (int k = 0; k < st->ncases; k++) {
        const Z51Case *c = &st->cases[k];
        for (int j = 0; j < c->n; j++) {
            const Z51Node *lo = c->lo[j], *hi = c->hi ? c->hi[j] : NULL;
            if (lo->kind != Z51_N_NUM || (hi && hi->kind != Z51_N_NUM)) {
                return -2;
            }
            int32_t l = z51_signed_value(lo->value, lo->type);
            int32_t h = hi ? z51_signed_value(hi->value, hi->type) : l;
            if (x >= l && x <= h) {
                const Z51Stmt *last = c->body && c->body->kind == Z51_ST_BLOCK ? c->body->first
                                                                                 : c->body;
                while (last && last->next) {
                    last = last->next;
                }
                return last && last->kind == Z51_ST_FALL ? -2 : k;
            }
        }
    }
    (void)r;
    return -1;
}

/* st copied (its next not), or what it comes to when its way is known */
static Z51Stmt *copy_stmt(Z51 *r, const Z51Stmt *st, const Bound *b)
{
    if (st->kind == Z51_ST_IF || st->kind == Z51_ST_WHEN) {
        const Z51Node *v = copy_node(r, st->kind == Z51_ST_IF ? st->cond : st->e, b);
        if (v->kind == Z51_N_NUM) {
            const Z51Stmt *way = NULL;
            if (st->kind == Z51_ST_IF) {
                way = v->value ? st->body : st->els;
            } else {
                int k = case_taken(r, st, v);
                way = k >= 0 ? st->cases[k].body : k == -1 ? st->els : st;
            }
            if (way != st) {
                return way ? copy_stmt(r, way, b) : empty_block(r, st);
            }
        }
    }
    Z51Stmt *c = z51_alloc(r, sizeof *c);
    *c = *st;
    c->next = NULL;
    c->target = copy_node(r, st->target, b), c->e = copy_node(r, st->e, b);
    c->e2 = copy_node(r, st->e2, b), c->e3 = copy_node(r, st->e3, b);
    c->e4 = copy_node(r, st->e4, b), c->cond = copy_node(r, st->cond, b);
    c->by = copy_node(r, st->by, b);
    c->var = own(b, st->var), c->idx = own(b, st->idx), c->var2 = own(b, st->var2);
    c->h1 = own(b, st->h1), c->h2 = own(b, st->h2);
    c->targets = copy_nodes(r, st->targets, st->targets ? st->n : 0, b);
    c->values = copy_nodes(r, st->values, st->values ? st->n : 0, b);
    c->first = copy_chain(r, st->first, b);
    c->body = st->body ? copy_stmt(r, st->body, b) : NULL;
    c->els = st->els ? copy_stmt(r, st->els, b) : NULL;
    if (st->ncases) {
        c->cases = z51_alloc(r, sizeof *c->cases * (size_t)st->ncases);
        for (int k = 0; k < st->ncases; k++) {
            c->cases[k] = st->cases[k];
            c->cases[k].body = st->cases[k].body ? copy_stmt(r, st->cases[k].body, b) : NULL;
        }
    }
    return c;
}

static Z51Stmt *copy_chain(Z51 *r, const Z51Stmt *st, const Bound *b)
{
    Z51Stmt *first = NULL, **link = &first;
    for (; st; st = st->next) {
        *link = copy_stmt(r, st, b);
        link = &(*link)->next;
    }
    return first;
}

Z51Stmt *z51_interrupt_body(Z51 *r, const Z51Stmt *body, Z51Sym *const *from, Z51Sym *const *to,
                             int n)
{
    Bound b;
    memset(&b, 0, sizeof b);
    b.from = from, b.to = to, b.nlocals = n, b.interrupt = true;
    return copy_stmt(r, body, &b);
}

Z51Stmt *z51_inline_body(Z51 *r, const Z51Fn *f, Z51Node *const *args, uint32_t *bound)
{
    Bound b;
    memset(&b, 0, sizeof b);
    *bound = 0;
    for (int i = 0; i < f->nparams && f->body; i++) {
        const Z51Param *p = &f->params[i];
        if (p->reg || p->imm || !p->var || !known_kind(r, p->type)) {
            continue;
        }
        Z51Node *v = copy_node(r, args[i], &b);   /* (b: none bound yet that it names) */
        if (v->kind != Z51_N_NUM || stmt_touches(f->body, p->var)) {
            continue;
        }
        v->type = p->type;
        b.var[b.n] = p->var, b.value[b.n++] = v;
        *bound |= 1u << i;
    }
    return b.n ? copy_stmt(r, f->body, &b) : f->body;
}

/* ---- the calls the bodies make ------------------------------------------------------------- */

static void calls_in_stmt(Z51 *r, Z51Fn *c, const Z51Stmt *st, int depth);

/* the number an inline fn's call comes to: its body for the call one return of a number, its
 * arguments numbers (nothing of theirs to do); else NULL */
static const Z51Node *known_result(const Z51Node *e)
{
    const Z51Stmt *b = e->inl_body;
    if (b && b->kind == Z51_ST_BLOCK) {
        b = b->first;
    }
    if (!b || b->next || b->kind != Z51_ST_RETURN || !b->e || b->e->kind != Z51_N_NUM ||
        b->e->type == Z51_T_REAL) {
        return NULL;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (e->args[i]->kind != Z51_N_NUM) {
            return NULL;
        }
    }
    return b->e;
}

/* what e calls (and names: a function's address), into c; an inline fn's call its body for it,
 * whose calls are c's, and the call a number where it comes to one (inline fn w(): word
 * { return W }: x >= w() compares with W itself), what it is in folded */
static void calls_in(Z51 *r, Z51Fn *c, Z51Node *e, int depth)
{
    if (!e) {
        return;
    }
    if ((e->kind == Z51_N_CALL || e->kind == Z51_N_NAME) && !e->builtin && e->sym &&
        e->sym->kind == Z51_S_FN) {
        Z51Fn *f = e->sym->f;
        if (e->kind == Z51_N_NAME || !f->no_code) {   /* (a call of no code is none) */
            z51_add_call(c, f);
        }
        if (e->kind == Z51_N_CALL && f->is_inline && depth < 16) {
            if (!e->inl_body) {
                e->inl_body = z51_inline_body(r, f, e->args, &e->inl_bound);
            }
            calls_in_stmt(r, c, e->inl_body, depth + 1);
            const Z51Node *v = known_result(e);
            if (v) {
                int line = e->line, col = e->col;
                *e = *v;
                e->line = line, e->col = col;
                return;
            }
        }
    }
    calls_in(r, c, e->a, depth), calls_in(r, c, e->b, depth);
    for (int i = 0; i < e->nargs; i++) {
        calls_in(r, c, e->args[i], depth);
        if (e->his) {
            calls_in(r, c, e->his[i], depth);
        }
    }
    z51_fold_known(r, e);
}

static void calls_in_stmt(Z51 *r, Z51Fn *c, const Z51Stmt *st, int depth)
{
    for (; st; st = st->next) {
        Z51Node *nodes[] = { st->target, st->e, st->e2, st->e3, st->e4, st->cond, st->by };
        for (size_t i = 0; i < sizeof nodes / sizeof *nodes; i++) {
            calls_in(r, c, nodes[i], depth);
        }
        for (int i = 0; i < st->n; i++) {
            calls_in(r, c, st->targets ? st->targets[i] : NULL, depth);
            calls_in(r, c, st->values ? st->values[i] : NULL, depth);
        }
        calls_in_stmt(r, c, st->first, depth);
        if (st->body) {
            calls_in_stmt(r, c, st->body, depth);
        }
        if (st->els) {
            calls_in_stmt(r, c, st->els, depth);
        }
        for (int k = 0; k < st->ncases; k++) {
            if (st->cases[k].body) {
                calls_in_stmt(r, c, st->cases[k].body, depth);
            }
        }
    }
}

void z51_inline_calls(Z51 *r)
{
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *c = r->fns[i];
        if (!c->is_inline && c->body) {
            calls_in_stmt(r, c, c->body, 0);
        }
    }
}
