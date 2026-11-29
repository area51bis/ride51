/*
 * z51/z51_check_uninit.c - A local read before it is written (D-10).
 *
 * After a function's statements are checked, every path through them is
 * followed with the set of its locals surely written: a branch joins its
 * ways (written on each), a loop's body may run no time (while, for), a
 * break and a continue carry their state to where they go, a return ends
 * its path. Reading a local not in the set is the error `uninit`, which
 * #allow turns off (D-11); it is told once per local.
 *
 * What counts as a write: an assignment, a declaration with a value, a
 * for's variables, an element or a field written (an array or a struct is
 * written by any of its parts), its address taken (&x, an array passed as a
 * pointer: what is done there is not followed), clear(a, v), an asm block
 * (it may write any of them). Parameters, a for's hidden variables and an
 * inline fn's copies are written from the start: only a `var` without a
 * value starts unwritten, again each time the path meets it.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <string.h>

typedef struct {
    unsigned char *w; /* per local of the function (f->locals' order): surely written */
    bool dead;        /* no path reaches here */
} State;

typedef struct {
    const char *label;
    State brk, cont; /* the states its breaks and continues carry (joined) */
} LoopCtx;

typedef struct {
    Z51 *r;
    Z51Fn *f;
    int n;          /* f->nlocals */
    bool *told;     /* a local already reported */
    LoopCtx *loops; /* the loops around, innermost last */
    int nloops, caploops;
} Walk;

static State st_new(const Walk *k, bool dead)
{
    State s;
    s.w = core_alloc_zero((size_t)(k->n ? k->n : 1));
    s.dead = dead;
    return s;
}

static State st_copy(const Walk *k, const State *a)
{
    State s = st_new(k, a->dead);
    memcpy(s.w, a->w, (size_t)k->n);
    return s;
}

static void st_set(const Walk *k, State *to, const State *from)
{
    memcpy(to->w, from->w, (size_t)k->n);
    to->dead = from->dead;
}

/* to becomes what holds on both ways (a way no path reaches does not count) */
static void st_join(const Walk *k, State *to, const State *from)
{
    if (from->dead) {
        return;
    }
    if (to->dead) {
        st_set(k, to, from);
        return;
    }
    for (int i = 0; i < k->n; i++) {
        to->w[i] &= from->w[i];
    }
}

static void st_free(State *s)
{
    core_free(s->w);
    s->w = NULL;
}

/* the index of a local of this function, or -1 (a global, a constant, another's) */
static int local_index(const Walk *k, const Z51Sym *v)
{
    if (!v || v->kind != Z51_S_VAR || !v->local || v->owner != k->f) {
        return -1;
    }
    for (int i = 0; i < k->n; i++) {
        if (k->f->locals[i] == v) {
            return i;
        }
    }
    return -1;
}

static void write_sym(const Walk *k, State *s, const Z51Sym *v)
{
    int i = local_index(k, v);
    if (i >= 0) {
        s->w[i] = 1;
    }
}

static void read_sym(Walk *k, State *s, const Z51Sym *v, const Z51Node *at)
{
    int i = local_index(k, v);
    if (i < 0 || s->dead || s->w[i]) {
        return;
    }
    if (!k->told[i]) {
        k->told[i] = true;
        z51_diag_at(k->r, Z51_D_UNINIT, at->line, at->col, "%s is read before it is written",
                    v->name);
    }
    s->w[i] = 1; /* (once) */
}

/* a part of the variable it is in: an array's element, a struct's field (not through a pointer) */
static bool is_part(const Walk *k, const Z51Node *e)
{
    return (e->kind == Z51_N_INDEX && z51_kind_of(k->r, e->a->type) == Z51_TY_ARRAY) ||
           (e->kind == Z51_N_FIELD && !e->arrow);
}

/* the local an element, a field or the place itself belongs to (a[i].f -> a), or NULL */
static const Z51Sym *place_base(const Walk *k, const Z51Node *e)
{
    while (e && is_part(k, e)) {
        e = e->a;
    }
    return e && e->kind == Z51_N_NAME ? e->sym : NULL;
}

static void expr(Walk *k, State *s, const Z51Node *e);

/* the reads a place's address makes (indexes, a pointer followed), not the place's value */
static void place_reads(Walk *k, State *s, const Z51Node *e)
{
    while (e && is_part(k, e)) {
        if (e->kind == Z51_N_INDEX) {
            expr(k, s, e->b);
        }
        e = e->a;
    }
    if (e && e->kind != Z51_N_NAME) {
        expr(k, s, e); /* p->f, p[i], *p, mem[a]: the pointer is read */
    }
}

/* a place written: what its address needs is read, its local written */
static void write_place(Walk *k, State *s, const Z51Node *e)
{
    place_reads(k, s, e);
    write_sym(k, s, place_base(k, e));
}

static void expr(Walk *k, State *s, const Z51Node *e)
{
    if (!e) {
        return;
    }
    switch (e->kind) {
    case Z51_N_NAME: read_sym(k, s, e->sym, e); return;
    case Z51_N_ADDR:
    case Z51_N_DECAY: /* its address taken: what is done through it is not followed */
        place_reads(k, s, e->a);
        write_sym(k, s, place_base(k, e->a));
        return;
    case Z51_N_CALL:
        if (e->builtin == Z51_B_CLEAR && e->nargs) { /* clear(a, v) writes a */
            write_place(k, s, e->args[0]);
            for (int i = 1; i < e->nargs; i++) {
                expr(k, s, e->args[i]);
            }
            return;
        }
        expr(k, s, e->a); /* a call through a pointer */
        for (int i = 0; i < e->nargs; i++) {
            expr(k, s, e->args[i]);
        }
        return;
    default:
        expr(k, s, e->a), expr(k, s, e->b);
        for (int i = 0; i < e->nargs; i++) {
            expr(k, s, e->args[i]);
        }
        return;
    }
}

static void block(Walk *k, State *s, const Z51Stmt *b);

static LoopCtx *push_loop(Walk *k, const char *label)
{
    k->loops = z51_grow(k->loops, &k->caploops, k->nloops + 1, sizeof *k->loops);
    LoopCtx *c = &k->loops[k->nloops++];
    c->label = label, c->brk = st_new(k, true), c->cont = st_new(k, true);
    return c;
}

static void pop_loop(Walk *k)
{
    LoopCtx *c = &k->loops[--k->nloops];
    st_free(&c->brk), st_free(&c->cont);
}

/* the loop a break or a continue goes to: its name's, or the innermost */
static LoopCtx *target_loop(Walk *k, const char *label)
{
    for (int i = k->nloops - 1; i >= 0; i--) {
        if (!label || (k->loops[i].label && !strcmp(k->loops[i].label, label))) {
            return &k->loops[i];
        }
    }
    return NULL;
}

/* a loop's body from s; mode: 0 may run no time (while, for), 1 runs at least once (do, repeat),
 * 2 leaves only by break (loop). s becomes the state after it */
static void loop_body(Walk *k, State *s, const Z51Stmt *st, int mode)
{
    LoopCtx *c = push_loop(k, st->label);
    int ci = k->nloops - 1;
    State in = st_copy(k, s);
    block(k, &in, st->body);
    c = &k->loops[ci];
    st_join(k, &in, &c->cont); /* the end of a turn: the body's or a continue's */
    if (st->kind == Z51_ST_DO) {
        expr(k, &in, st->cond); /* do { } while c: c after the body */
    }
    State out = mode == 0 ? st_copy(k, s) : mode == 1 ? st_copy(k, &in) : st_new(k, true);
    st_join(k, &out, &c->brk);
    st_set(k, s, &out);
    st_free(&in), st_free(&out);
    pop_loop(k);
}

static void stmt(Walk *k, State *s, const Z51Stmt *st)
{
    switch (st->kind) {
    case Z51_ST_EXPR: expr(k, s, st->e); return;
    case Z51_ST_VAR: {
        int i = local_index(k, st->var);
        if (st->e) {
            expr(k, s, st->e);
        }
        if (i >= 0) {
            s->w[i] = st->e != NULL; /* each time the path meets it: again its value or none */
        }
        return;
    }
    case Z51_ST_ASSIGN:
        expr(k, s, st->e); /* (x op= y: the value reads x) */
        write_place(k, s, st->target);
        return;
    case Z51_ST_INC:
    case Z51_ST_DEC:
        expr(k, s, st->target);
        write_place(k, s, st->target);
        return;
    case Z51_ST_SWAP:
        for (int i = 0; i < st->n; i++) {
            expr(k, s, st->values[i]);
        }
        for (int i = 0; i < st->n; i++) {
            write_place(k, s, st->targets[i]);
        }
        return;
    case Z51_ST_IF: {
        expr(k, s, st->cond);
        State a = st_copy(k, s);
        block(k, &a, st->body);
        if (st->els) {
            block(k, s, st->els);
        }
        st_join(k, s, &a);
        st_free(&a);
        return;
    }
    case Z51_ST_WHEN: {
        expr(k, s, st->e);
        State out = st_new(k, true), fell = st_new(k, true);
        for (int i = 0; i < st->ncases; i++) {
            State in = st_copy(k, s);
            st_join(k, &in, &fell); /* a fall from the case before */
            block(k, &in, st->cases[i].body);
            const Z51Stmt *b = st->cases[i].body, *last = b && b->kind == Z51_ST_BLOCK ? b->first
                                                                                         : NULL;
            while (last && last->next) {
                last = last->next;
            }
            if (last && last->kind == Z51_ST_FALL) {
                st_set(k, &fell, &in);
            } else {
                fell.dead = true;
                st_join(k, &out, &in);
            }
            st_free(&in);
        }
        if (st->els) {
            State in = st_copy(k, s);
            block(k, &in, st->els);
            st_join(k, &out, &in);
            st_free(&in);
        } else if (!st->exhaustive) {
            st_join(k, &out, s); /* no case taken */
        }
        st_set(k, s, &out);
        st_free(&out), st_free(&fell);
        return;
    }
    case Z51_ST_WHILE:
        expr(k, s, st->cond);
        loop_body(k, s, st, 0);
        return;
    case Z51_ST_DO: loop_body(k, s, st, 1); return;
    case Z51_ST_LOOP: loop_body(k, s, st, 2); return;
    case Z51_ST_REPEAT: /* repeat 0 runs 256 times (B-8): always at least once */
        expr(k, s, st->e);
        loop_body(k, s, st, 1);
        return;
    case Z51_ST_FOR:
        expr(k, s, st->e), expr(k, s, st->e2), expr(k, s, st->e3);
        write_sym(k, s, st->var);
        loop_body(k, s, st, 0);
        return;
    case Z51_ST_FORIN:
        expr(k, s, st->e2);
        write_sym(k, s, st->var), write_sym(k, s, st->idx), write_sym(k, s, st->var2);
        expr(k, s, st->cond); /* for c in s while ...: after c is read */
        loop_body(k, s, st, 0);
        return;
    case Z51_ST_BREAK:
    case Z51_ST_CONTINUE: {
        LoopCtx *c = target_loop(k, st->label);
        if (c) {
            st_join(k, st->kind == Z51_ST_BREAK ? &c->brk : &c->cont, s);
        }
        s->dead = true;
        return;
    }
    case Z51_ST_RETURN:
        expr(k, s, st->e);
        s->dead = true;
        return;
    case Z51_ST_ASM: /* it may write any local */
        memset(s->w, 1, (size_t)k->n);
        return;
    case Z51_ST_BLOCK: block(k, s, st); return;
    default: return; /* fall: the when follows it */
    }
}

static void block(Walk *k, State *s, const Z51Stmt *b)
{
    if (!b) {
        return;
    }
    if (b->kind != Z51_ST_BLOCK) {
        stmt(k, s, b);
        return;
    }
    for (const Z51Stmt *x = b->first; x; x = x->next) {
        stmt(k, s, x);
    }
}

void z51_check_uninit(Z51 *r, Z51Fn *f)
{
    Walk k;
    memset(&k, 0, sizeof k);
    k.r = r, k.f = f, k.n = f->nlocals;
    k.told = core_alloc_zero((size_t)(k.n ? k.n : 1) * sizeof *k.told);
    State s = st_new(&k, false);
    memset(s.w, 1, (size_t)k.n); /* only a var without a value starts unwritten */
    block(&k, &s, f->body);
    st_free(&s);
    core_free(k.told);
    core_free(k.loops);
}
