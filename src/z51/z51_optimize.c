/*
 * z51/z51_optimize.c - The choices of B-10's modes: where the code has
 * several good translations, which one.
 *
 * balanced (the default) makes fixed choices, rules measured on the
 * benchmark. speed and size weigh each way by a cost model: the T-states
 * and bytes of the instructions each one writes, as the Z80's manual gives
 * them (no contention; data, not branches in the code). speed takes the
 * fewest T-states (a way of more than SPEED_MAX_BYTES bytes is not taken:
 * the program has to fit), size the fewest bytes; a tie goes to the other
 * measure.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <string.h>

#define SPEED_MAX_BYTES 64

/* ---- Copies of a known count (HL from, DE to) --------------------------------------------- */

/* bytes and T-states of n bytes copied: per byte and once */
static const struct {
    int bytes_per, bytes_once, t_per, t_once;
} COPY_COST[] = {
    [Z51_COPY_THROUGH_A] = { 4, -2, 26, -12 }, /* ld a,(hl) / ld (de),a / inc hl / inc de */
    [Z51_COPY_LDI] = { 2, 0, 16, 0 },          /* ldi */
    [Z51_COPY_LDIR] = { 0, 5, 21, 5 },         /* ld bc,n / ldir */
};

static void copy_cost(Z51CopyWay way, int n, long *bytes, long *t)
{
    *bytes = (long)COPY_COST[way].bytes_per * n + COPY_COST[way].bytes_once;
    *t = (long)COPY_COST[way].t_per * n + COPY_COST[way].t_once;
}

/* `n` bytes: the way the mode takes; `balanced` is the fixed rule's way for this place */
Z51CopyWay z51_copy_way(const Z51 *r, int n, Z51CopyWay balanced)
{
    if (r->optimize == Z51_OPTIMIZE_BALANCED) {
        return balanced;
    }
    if (balanced == Z51_COPY_THROUGH_A) { /* BC kept: it may hold locals or a DJNZ's count */
        return balanced;
    }
    Z51CopyWay best = Z51_COPY_LDIR;
    long best_b, best_t;
    copy_cost(best, n, &best_b, &best_t);
    for (int w = Z51_COPY_THROUGH_A; w <= Z51_COPY_LDI; w++) {
        long b, t;
        copy_cost((Z51CopyWay)w, n, &b, &t);
        bool better = r->optimize == Z51_OPTIMIZE_SPEED
                          ? b <= SPEED_MAX_BYTES && (t < best_t || (t == best_t && b < best_b))
                          : b < best_b || (b == best_b && t < best_t);
        if (better) {
            best = (Z51CopyWay)w, best_b = b, best_t = t;
        }
    }
    return best;
}

/* the copy, HL from and DE to already loaded */
void z51_emit_copy(Z51 *r, int n, Z51CopyWay way)
{
    switch (way) {
    case Z51_COPY_THROUGH_A:
        for (int i = 0; i < n; i++) {
            z51_emit(r, "ld a,(hl)"), z51_emit(r, "ld (de),a");
            if (i + 1 < n) {
                z51_emit(r, "inc hl"), z51_emit(r, "inc de");
            }
        }
        return;
    case Z51_COPY_LDI:
        for (int i = 0; i < n; i++) {
            z51_emit(r, "ldi");
        }
        return;
    case Z51_COPY_LDIR: z51_emit(r, "ld bc,%d", n), z51_emit(r, "ldir"); return;
    }
}

/* ---- A when on a byte: a table of jumps or compares in a row --------------------------- */

/* what gen_when writes: the table's dispatch (sub, cp, jp nc, then 10 instructions) and 2 bytes
 * a value; a compare: cp n / jp z (a value), cp lo / jr c / cp hi + 1 / jp c (a range) */
enum {
    TABLE_BYTES = 20,
    TABLE_T = 95,
    VALUE_BYTES = 5,
    VALUE_T = 17,
    RANGE_BYTES = 9,
    RANGE_T = 31
};

bool z51_when_by_table(const Z51 *r, int values, int ranges, int32_t covered, int32_t span)
{
    switch (r->optimize) {
    case Z51_OPTIMIZE_SPEED: /* the compares' time to the middle of the row against the table's */
        return (values * VALUE_T + ranges * RANGE_T) / 2 > TABLE_T &&
               TABLE_BYTES + 2 * span <= SPEED_MAX_BYTES * 4;
    case Z51_OPTIMIZE_SIZE:
        return TABLE_BYTES + 2 * span < values * VALUE_BYTES + ranges * RANGE_BYTES;
    default: return covered >= 5 && span <= 2 * covered; /* the fixed rule */
    }
}

/* ---- repeat n: its body n times ---------------------------------------------------------- */

#define UNROLL_MAX 4       /* turns */
#define UNROLL_MAX_STMTS 4 /* statements in the body */

/* statements in a body, -1 when it has what cannot be written twice or leaves the loop (an asm
 * block's labels, break, continue) */
static int unroll_size(const Z51Stmt *s)
{
    int n = 0;
    for (; s; s = s->next) {
        switch (s->kind) {
        case Z51_ST_ASM:
        case Z51_ST_BREAK:
        case Z51_ST_CONTINUE: return -1;
        case Z51_ST_BLOCK: {
            int k = unroll_size(s->first);
            if (k < 0) {
                return -1;
            }
            n += k;
            break;
        }
        default: { /* and what it holds: an if's, a loop's, a when's statements */
            int k = 1 + (s->body ? unroll_size(s->body) : 0);
            int e = s->els ? unroll_size(s->els) : 0;
            for (int i = 0; i < s->ncases && k >= 0; i++) {
                int c = unroll_size(s->cases[i].body);
                k = c < 0 ? -1 : k + c;
            }
            if (k < 0 || e < 0) {
                return -1;
            }
            n += k + e;
        }
        }
    }
    return n;
}

/* speed: repeat n with n a small number the compiler knows and a short body: n (else 0) */
int z51_repeat_unroll(const Z51 *r, const Z51Stmt *s)
{
    if (r->optimize != Z51_OPTIMIZE_SPEED || s->e->kind != Z51_N_NUM || s->label ||
        s->e->value < 2 || s->e->value > UNROLL_MAX) {
        return 0;
    }
    int n = unroll_size(s->body);
    return n >= 0 && n <= UNROLL_MAX_STMTS ? (int)s->e->value : 0;
}

/* ---- Functions called once, inlined (speed and size) ------------------------------------- */

typedef struct InlineScan {
    const char *name;               /* the function counted */
    int calls, names;               /* its calls; its name as a value (its address) */
    const Z51Fn *scanning, *caller; /* the body being scanned; the one with the (last) call */
    const Z51Fn **callees;          /* every function a body calls by name (the graph) */
    int ncallees, capcallees;
    bool other_calls; /* the body scanned calls a function (not a leaf) */
    bool has_asm;
    Z51 *r;
} InlineScan;

static bool is_fn_name(const Z51 *r, const char *name)
{
    for (int i = 0; i < r->nfns; i++) {
        if (!strcmp(r->fns[i]->s->name, name)) {
            return true;
        }
    }
    return false;
}

static void scan_node(InlineScan *sc, const Z51Node *e)
{
    if (!e) {
        return;
    }
    if (e->kind == Z51_N_CALL) {
        if (!e->name || !strcmp(e->name, "(*)")) {
            sc->other_calls = true;
        } else if (sc->name && !strcmp(e->name, sc->name)) {
            sc->calls++, sc->caller = sc->scanning;
        } else if (is_fn_name(sc->r, e->name)) {
            sc->other_calls = true;
        }
        if (e->name && sc->callees) {
            for (int i = 0; i < sc->r->nfns; i++) {
                if (!strcmp(sc->r->fns[i]->s->name, e->name)) {
                    sc->callees = z51_grow(sc->callees, &sc->capcallees, sc->ncallees + 1,
                                           sizeof *sc->callees);
                    sc->callees[sc->ncallees++] = sc->r->fns[i];
                }
            }
        }
    } else if (e->kind == Z51_N_NAME && sc->name && e->name && !strcmp(e->name, sc->name)) {
        sc->names++;
    }
    scan_node(sc, e->a), scan_node(sc, e->b);
    for (int i = 0; i < e->nargs; i++) {
        scan_node(sc, e->args[i]);
    }
}

static void scan_stmt(InlineScan *sc, const Z51Stmt *s)
{
    for (; s; s = s->next) {
        sc->has_asm |= s->kind == Z51_ST_ASM;
        scan_node(sc, s->target), scan_node(sc, s->e), scan_node(sc, s->e2);
        scan_node(sc, s->e3), scan_node(sc, s->cond);
        for (int i = 0; i < s->n; i++) {
            scan_node(sc, s->targets[i]), scan_node(sc, s->values[i]);
        }
        for (int i = 0; i < s->ncases; i++) {
            for (int k = 0; k < s->cases[i].n; k++) {
                scan_node(sc, s->cases[i].lo[k]), scan_node(sc, s->cases[i].hi[k]);
            }
            scan_stmt(sc, s->cases[i].body);
        }
        scan_stmt(sc, s->body), scan_stmt(sc, s->els), scan_stmt(sc, s->first);
    }
}

/* whether `from` can reach `to` through calls by name (depth-first, `seen` by index) */
static bool reaches_by_name(Z51 *r, const Z51Fn *from, const Z51Fn *to, bool *seen)
{
    int i = 0;
    while (r->fns[i] != from) {
        i++;
    }
    if (seen[i]) {
        return false;
    }
    seen[i] = true;
    InlineScan sc = { NULL, 0, 0, NULL, NULL, NULL, 0, 0, false, false, r };
    sc.callees = z51_grow(NULL, &sc.capcallees, 1, sizeof *sc.callees);
    scan_stmt(&sc, from->body);
    bool found = false;
    for (int k = 0; k < sc.ncallees && !found; k++) {
        found = sc.callees[k] == to || reaches_by_name(r, sc.callees[k], to, seen);
    }
    core_free(sc.callees);
    return found;
}

/* a function that can call itself (inlining into it would put the callee's locals in the frame it
 * saves around each call that comes back) */
static bool maybe_recursive(Z51 *r, const Z51Fn *f)
{
    bool *seen = core_alloc_zero(sizeof(bool) * (size_t)(r->nfns ? r->nfns : 1));
    bool rec = false;
    InlineScan sc = { NULL, 0, 0, NULL, NULL, NULL, 0, 0, false, false, r };
    sc.callees = z51_grow(NULL, &sc.capcallees, 1, sizeof *sc.callees);
    scan_stmt(&sc, f->body);
    for (int k = 0; k < sc.ncallees && !rec; k++) {
        rec = sc.callees[k] == f || reaches_by_name(r, sc.callees[k], f, seen);
    }
    core_free(sc.callees), core_free(seen);
    return rec;
}

/* a function the modes may inline: a leaf of plain code, its places the compiler's */
static bool inline_candidate(Z51 *r, const Z51Fn *f)
{
    if (f->is_inline || f->no_code || f->is_asm || f->external || f->interrupt || f->is_sig ||
        !f->body || f->rreg || f->keeps || f->s->bd || !strcmp(f->s->name, "main")) {
        return false;
    }
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].reg || f->params[i].imm) {
            return false; /* (imm: its calls write its code) */
        }
    }
    for (int i = 0; i < r->nfns; i++) { /* one function of the name (modules' private ones) */
        if (r->fns[i] != f && !strcmp(r->fns[i]->s->name, f->s->name)) {
            return false;
        }
    }
    InlineScan body = { NULL, 0, 0, NULL, NULL, NULL, 0, 0, false, false, r };
    scan_stmt(&body, f->body);
    return !body.other_calls && !body.has_asm;
}

/* speed and size (B-10): a leaf called from one place, its address never taken, is inline there
 * (no CALL, no RET); before the signatures are placed */
void z51_inline_once_called(Z51 *r)
{
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (z51_fn_optimize(r, f) == Z51_OPTIMIZE_BALANCED || !inline_candidate(r, f)) {
            continue;
        }
        InlineScan sc = { f->s->name, 0, 0, NULL, NULL, NULL, 0, 0, false, false, r };
        for (int k = 0; k < r->nfns; k++) {
            sc.scanning = r->fns[k];
            scan_stmt(&sc, r->fns[k]->body);
        }
        sc.scanning = NULL;
        for (int k = 0; k < r->nsyms; k++) { /* globals' first values, constants */
            scan_node(&sc, r->syms[k]->e);
        }
        if (sc.calls == 1 && !sc.names && sc.caller && !maybe_recursive(r, sc.caller)) {
            f->is_inline = true;
        }
    }
}

/* ---- Functions that make no code (every mode) -------------------------------------------- */

/* the value of a condition as written (true, false, a number, a constant given one, ! of them),
 * in `f`'s file; false: not known before the program is checked */
static bool known_cond(Z51 *r, const Z51Fn *f, const Z51Node *e, int32_t *v)
{
    if (!e) {
        return false;
    }
    if (e->kind == Z51_N_NUM && e->type != Z51_T_REAL) {
        *v = e->value;
        return true;
    }
    if (e->kind == Z51_N_UN && e->op == '!' && known_cond(r, f, e->a, v)) {
        *v = !*v;
        return true;
    }
    if (e->kind != Z51_N_NAME || !e->name) {
        return false;
    }
    Z51Fn *cur = r->cur;
    int nscope = r->nscope, unit = r->unit;
    r->cur = NULL, r->nscope = 0, r->unit = f->unit; /* (no local hides it: none is declared) */
    const Z51Sym *c = z51_lookup(r, e->name);
    r->cur = cur, r->nscope = nscope, r->unit = unit;
    return c && c->kind == Z51_S_CONST && c->e && c->e->kind != Z51_N_NAME &&
           known_cond(r, f, c->e, v);
}

/* statements that make no code: blocks of none, an if whose condition is known and whose branch
 * taken makes none, a while never entered; a return without a value ends them (what follows is
 * never run). No variable is declared (one would hide a constant's name). */
static bool makes_no_code(Z51 *r, const Z51Fn *f, const Z51Stmt *s)
{
    int32_t v;
    for (; s; s = s->next) {
        switch (s->kind) {
        case Z51_ST_BLOCK:
            if (!makes_no_code(r, f, s->first)) {
                return false;
            }
            break;
        case Z51_ST_RETURN:
            return !s->e;
        case Z51_ST_IF:
            if (!known_cond(r, f, s->cond, &v) ||
                !makes_no_code(r, f, v ? s->body : s->els)) {
                return false;
            }
            break;
        case Z51_ST_WHILE:
            if (!known_cond(r, f, s->cond, &v) || v) {
                return false;
            }
            break;
        default: return false;
        }
    }
    return true;
}

/* every mode: the functions whose body makes no code (all of it left out by #if, or under if false)
 * are no_code: their calls are none (only their arguments' effects), and they have code of their
 * own only when something needs its address (a pointer, asm) */
void z51_find_no_code(Z51 *r)
{
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        f->no_code = f->body && !f->is_inline && !f->is_asm && !f->external && !f->interrupt &&
                     !f->is_sig && f->rtype == Z51_T_VOID && strcmp(f->s->name, "main") &&
                     makes_no_code(r, f, f->body);
    }
}

/* ---- A byte divided by a number ------------------------------------------------------------ */

bool z51_div8_reciprocal_any(int d, int *m, int *s)
{
    if (d < 3 || d > 255) {
        return false;
    }
    for (int sh = 8; sh <= 16; sh++) {
        long mul = ((1L << sh) + d - 1) / d; /* rounded up */
        if (mul > 511 || (mul > 255 && sh < 9)) {
            return false;
        }
        bool all = true;
        for (long x = 0; x < 256 && all; x++) {
            all = (x * mul) >> sh == x / d;
        }
        if (all) {
            *m = (int)mul, *s = sh;
            return true;
        }
    }
    return false;
}

bool z51_div8_reciprocal(const Z51 *r, int d, int *m, int *s)
{
    /* (size: LD B,d / CALL is 5 bytes, this 15 or more) */
    return r->optimize != Z51_OPTIMIZE_SIZE && z51_div8_reciprocal_any(d, m, s);
}

bool z51_signed_div_inline(const Z51 *r)
{
    return r->optimize != Z51_OPTIMIZE_SIZE; /* (size: the routine's call, 5 bytes) */
}

/* ---- #optimize (D-15) ---------------------------------------------------------------------- */

bool z51_optimize_directive(Z51 *r, int unit, int line, int col, const char *rest)
{
    static const char *const names[] = { [Z51_OPTIMIZE_BALANCED] = "balanced",
                                         [Z51_OPTIMIZE_SPEED] = "speed",
                                         [Z51_OPTIMIZE_SIZE] = "size" };
    while (*rest == ' ' || *rest == '\t') {
        rest++;
    }
    size_t n = 0;
    while (isalpha((unsigned char)rest[n])) {
        n++;
    }
    const char *after = rest + n;
    while (*after == ' ' || *after == '\t' || *after == '\r') {
        after++;
    }
    for (int m = 0; m < 3; m++) {
        if (strlen(names[m]) == n && !strncmp(names[m], rest, n) &&
            (!*after || (after[0] == '/' && after[1] == '/'))) {
            r->optimizes = z51_grow(r->optimizes, &r->capoptimizes, r->noptimizes + 1,
                                    sizeof *r->optimizes);
            r->optimizes[r->noptimizes++] = (Z51OptimizeAt){ unit, line + 1, col, m };
            return true;
        }
    }
    z51_err_at(r, line, col, "#optimize speed, size or balanced");
    return false;
}

void z51_optimize_place(Z51 *r)
{
    for (int i = 0; i < r->noptimizes; i++) {
        const Z51OptimizeAt *o = &r->optimizes[i];
        Z51Fn *f = NULL;
        for (int k = 0; k < r->nfns && !f; k++) {
            if (r->fns[k]->s && r->fns[k]->unit == o->unit && r->fns[k]->s->line == o->line) {
                f = r->fns[k];
            }
        }
        if (!f || f->is_sig) {
            int unit = r->unit;
            r->unit = o->unit;
            z51_err_at(r, o->line - 1, o->col,
                       "#optimize goes on the line before a function (fn ...)");
            r->unit = unit;
            continue;
        }
        f->optimize = o->mode + 1;
    }
}

int z51_fn_optimize(const Z51 *r, const Z51Fn *f)
{
    return f && f->optimize ? f->optimize - 1 : r->optimize;
}
