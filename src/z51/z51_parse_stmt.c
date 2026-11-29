/*
 * z51/z51_parse_stmt.c - The parser: statements.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <string.h>

static Z51Stmt *new_stmt(Z51 *r, int kind, const Z51Token *at)
{
    Z51Stmt *s = z51_alloc(r, sizeof *s);
    s->kind = kind, s->line = at->line, s->col = at->col;
    return s;
}

static Z51Stmt *statement(Z51 *r);

void z51_end_of_statement(Z51 *r)
{
    if (r->tok.kind == Z51_TK_NL) {
        z51_next(r);
        return;
    }
    if (z51_is_op(&r->tok, '}') || r->tok.kind == Z51_TK_EOF) {
        return;
    }
    z51_expected(r, "the end of the statement");
    z51_skip_line(r);
    if (r->tok.kind == Z51_TK_NL) {
        z51_next(r);
    }
}

Z51Sym *z51_new_var(Z51 *r, const char *name, int line, int col)
{
    Z51Sym *v = z51_alloc(r, sizeof *v);
    v->kind = Z51_S_VAR, v->name = name;
    v->unit = r->unit;
    v->line = line, v->col = col;
    v->type = -1;
    return v;
}

static Z51Stmt *loop_statement(Z51 *r, const Z51Token *t, const char *label)
{
    if (z51_is_word(t, "for")) {
        z51_next(r);
        Z51Token vt = r->tok;
        const char *name = z51_ident(r, "the loop's variable");
        if (!name) {
            return z51_skip_line(r), NULL;
        }
        Z51Stmt *s = new_stmt(r, Z51_ST_FOR, t);
        s->label = label;
        s->var = z51_new_var(r, name, vt.line, vt.col);
        s->var->local = true;
        /* for x in a..b [by n], for x: T in a..b; for e in array, for e, i in array */
        Z51Token it = { 0 };
        if (z51_accept(r, ',')) {
            it = r->tok;
            const char *iname = z51_ident(r, "the index's name");
            if (!iname) {
                return z51_skip_line(r), NULL;
            }
            s->idx = z51_new_var(r, iname, it.line, it.col);
            s->idx->local = true;
        }
        s->vtype = -1;
        Z51Token tt = r->tok;
        if (z51_accept(r, ':')) {
            s->vtype = z51_parse_type(r);
            if (s->vtype < 0) {
                return z51_skip_line(r), NULL;
            }
        }
        if (!z51_is_word(&r->tok, "in")) {
            z51_expected(r, "in");
            return z51_skip_line(r), NULL;
        }
        z51_next(r);
        Z51Token at = r->tok;
        s->byaddr = z51_accept(r, '&');
        r->slice_ok = true;
        Z51Node *from = z51_expr(r);
        r->slice_ok = false;
        if (!from) {
            return z51_skip_line(r), NULL;
        }
        if (s->byaddr && (z51_is_op(&r->tok, Z51_OP_RANGE) || z51_is_op(&r->tok, Z51_OP_UPTO))) {
            z51_err_at(r, at.line, at.col,
                       "& goes with an array: for p in &a gives each element's address");
            return z51_skip_line(r), NULL;
        }
        if (z51_accept(r, Z51_OP_RANGE) || (s->upto = z51_accept(r, Z51_OP_UPTO))) {
            s->e = from;
            s->e2 = z51_expr(r);
            if (!s->e2) {
                return z51_skip_line(r), NULL;
            }
            if (z51_is_word(&r->tok, "by")) {
                z51_next(r);
                s->e3 = z51_expr(r);
                if (!s->e3) {
                    return z51_skip_line(r), NULL;
                }
            }
            if (s->idx) {
                z51_err_at(
                    r, it.line, it.col,
                    "an index goes with an array's elements (for e, i in a); here %s is the number",
                    name);
                return z51_skip_line(r), NULL;
            }
        } else {
            s->kind = Z51_ST_FORIN;
            s->e2 = from;
            if (s->vtype >= 0) {
                z51_err_at(r, tt.line, tt.col, "an element has the array's type: for %s in ...",
                           name);
                return z51_skip_line(r), NULL;
            }
            if (z51_is_word(&r->tok, "by")) { /* for e in &a by -1 (D-16) */
                z51_next(r);
                s->by = z51_expr(r);
                if (!s->by) {
                    return z51_skip_line(r), NULL;
                }
            }
            if (z51_is_word(&r->tok, "while")) { /* for c in s while c != 0 */
                z51_next(r);
                s->cond = z51_expr(r);
                if (!s->cond) {
                    return z51_skip_line(r), NULL;
                }
            }
        }
        s->body = z51_block(r);
        if (!s->body) {
            return NULL;
        }
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_word(t, "repeat")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, Z51_ST_REPEAT, t);
        s->label = label;
        s->e = z51_expr(r);
        if (!s->e) {
            return z51_skip_line(r), NULL;
        }
        s->body = z51_block(r);
        if (!s->body) {
            return NULL;
        }
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_word(t, "while") || z51_is_word(t, "loop")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, z51_is_word(t, "while") ? Z51_ST_WHILE : Z51_ST_LOOP, t);
        s->label = label;
        if (s->kind == Z51_ST_WHILE) {
            s->cond = z51_expr(r);
            if (!s->cond) {
                return z51_skip_line(r), NULL;
            }
        }
        s->body = z51_block(r);
        if (!s->body) {
            return NULL;
        }
        z51_end_of_statement(r);
        return s;
    }
    /* do */
    z51_next(r);
    Z51Stmt *s = new_stmt(r, Z51_ST_DO, t);
    s->label = label;
    s->body = z51_block(r);
    if (!s->body) {
        return NULL;
    }
    if (!z51_is_word(&r->tok, "while")) {
        z51_expected(r, "while after do's block");
        return z51_skip_line(r), NULL;
    }
    z51_next(r);
    s->cond = z51_expr(r);
    if (!s->cond) {
        return z51_skip_line(r), NULL;
    }
    z51_end_of_statement(r);
    return s;
}

static Z51Stmt *when_statement(Z51 *r, const Z51Token *t)
{
    z51_next(r);
    Z51Stmt *s = new_stmt(r, Z51_ST_WHEN, t);
    s->e = z51_expr(r);
    if (!s->e) {
        return z51_skip_line(r), NULL;
    }
    if (!z51_expect(r, '{')) {
        return z51_skip_line(r), NULL;
    }
    Z51Case *cases = NULL; /* grown on the heap, kept in the arena at the end: no limit */
    int n = 0, cap = 0;
    Z51Node **lo = NULL, **hi = NULL;
    int caplo = 0, caphi = 0;
    Z51Stmt *done = s;
    for (;;) {
        z51_skip_nl(r);
        if (z51_accept(r, '}')) {
            break;
        }
        if (r->tok.kind == Z51_TK_EOF) {
            z51_err_at(r, t->line, t->col, "this when has no }");
            done = NULL;
            break;
        }
        Z51Token ct = r->tok;
        if (z51_is_word(&ct, "else")) {
            z51_next(r);
            if (!z51_expect(r, ':')) {
                z51_skip_line(r), done = NULL;
                break;
            }
            if (s->els) {
                z51_err_at(r, ct.line, ct.col, "two else in a when");
            }
            s->els = statement(r);
            continue;
        }
        int k = 0;
        bool bad = false;
        do {
            Z51Node *a = z51_expr(r), *b = NULL;
            bool range = a && z51_accept(r, Z51_OP_RANGE);
            if (range) {
                b = z51_expr(r);
            }
            if (!a || (range && !b)) {
                bad = true;
                break;
            }
            lo = z51_grow(lo, &caplo, k + 1, sizeof *lo);
            hi = z51_grow(hi, &caphi, k + 1, sizeof *hi);
            lo[k] = a, hi[k] = b, k++;
        } while (z51_accept(r, ','));
        if (bad || !z51_expect(r, ':')) {
            z51_skip_line(r), done = NULL;
            break;
        }
        Z51Stmt *body = statement(r);
        cases = z51_grow(cases, &cap, n + 1, sizeof *cases);
        cases[n].lo = z51_node_list(r, lo, k), cases[n].hi = z51_node_list(r, hi, k);
        cases[n].n = k;
        cases[n].body = body, cases[n].line = ct.line, cases[n].col = ct.col;
        n++;
    }
    s->cases = z51_alloc(r, sizeof(Z51Case) * (size_t)(n ? n : 1));
    if (n) {
        memcpy(s->cases, cases, sizeof(Z51Case) * (size_t)n);
    }
    s->ncases = n;
    core_free(cases), core_free(lo), core_free(hi);
    if (done) {
        z51_end_of_statement(r);
    }
    return done;
}

static Z51Stmt *statement(Z51 *r)
{
    Z51Token t = r->tok;
    const char *label = NULL;
    if (z51_is_name(&t)) {
        Z51Token n = z51_peek(r);
        if (z51_is_op(&n, ':')) {
            label = z51_str_n(r, t.s, (size_t)t.n);
            z51_next(r), z51_next(r);
            t = r->tok;
            if (!z51_is_word(&t, "while") && !z51_is_word(&t, "loop") && !z51_is_word(&t, "do") &&
                !z51_is_word(&t, "for") && !z51_is_word(&t, "repeat")) {
                z51_expected(r, "a loop after its name");
                z51_skip_line(r);
                return NULL;
            }
        }
    }
    if (z51_is_word(&t, "while") || z51_is_word(&t, "loop") || z51_is_word(&t, "do") ||
        z51_is_word(&t, "for") || z51_is_word(&t, "repeat")) {
        return loop_statement(r, &t, label);
    }
    if (z51_is_word(&t, "when")) {
        return when_statement(r, &t);
    }
    if (z51_is_word(&t, "var")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, Z51_ST_VAR, &t);
        Z51Token nt = r->tok;
        const char *name = z51_ident(r, "a name");
        if (!name) {
            return z51_skip_line(r), NULL;
        }
        s->var = z51_new_var(r, name, nt.line, nt.col);
        s->var->local = true;
        if (z51_accept(r, ':')) {
            s->var->type = z51_parse_type(r);
            if (s->var->type < 0) {
                return z51_skip_line(r), NULL;
            }
        }
        if (z51_accept(r, '=')) {
            s->e = z51_expr(r);
            if (!s->e) {
                return z51_skip_line(r), NULL;
            }
        }
        if (z51_is_op(&r->tok, '@') || z51_is_word(&r->tok, "align")) {
            z51_err_at(r, r->tok.line, r->tok.col,
                       "a local is placed by the compiler (no @ or align)");
            return z51_skip_line(r), NULL;
        }
        if (s->var->type < 0 && !s->e) {
            z51_err_at(r, nt.line, nt.col, "%s needs a type", name);
            return z51_skip_line(r), NULL;
        }
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_word(&t, "if")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, Z51_ST_IF, &t);
        s->cond = z51_expr(r);
        if (!s->cond) {
            return z51_skip_line(r), NULL;
        }
        s->body = z51_block(r);
        if (!s->body) {
            return NULL;
        }
        if (z51_is_word(&r->tok, "else")) {
            z51_next(r);
            if (z51_is_word(&r->tok, "if")) {
                s->els = statement(r);
            } else {
                s->els = z51_block(r);
                z51_end_of_statement(r);
            }
        } else {
            z51_end_of_statement(r);
        }
        return s;
    }
    if (z51_is_word(&t, "fall")) { /* D-5: into the next case, untested */
        z51_next(r);
        Z51Stmt *s = new_stmt(r, Z51_ST_FALL, &t);
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_word(&t, "break") || z51_is_word(&t, "continue")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, z51_is_word(&t, "break") ? Z51_ST_BREAK : Z51_ST_CONTINUE, &t);
        if (z51_is_name(&r->tok)) {
            s->label = z51_ident(r, "a loop's name");
        }
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_word(&t, "return")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, Z51_ST_RETURN, &t);
        if (r->tok.kind != Z51_TK_NL && !z51_is_op(&r->tok, '}')) {
            s->e = z51_expr(r);
            if (!s->e) {
                return z51_skip_line(r), NULL;
            }
        }
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_word(&t, "asm")) {
        z51_next(r);
        Z51Stmt *s = new_stmt(r, Z51_ST_ASM, &t);
        if (!z51_is_op(&r->tok, '{')) {
            z51_expected(r, "'{'");
            return z51_skip_line(r), NULL;
        }
        if (!z51_raw_block(r, r->parsing, &s->text, &s->text_line)) {
            return NULL;
        }
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_op(&t, '{')) {
        Z51Stmt *b = z51_block(r);
        z51_end_of_statement(r);
        return b;
    }
    /* an assignment or a call */
    Z51Node *e = z51_expr(r);
    if (!e) {
        return z51_skip_line(r), NULL;
    }
    if (z51_is_op(&r->tok, ',')) {
        Z51Stmt *s = new_stmt(r, Z51_ST_SWAP, &t);
        Z51Node *tg[8], *vs[8];
        int n = 0;
        tg[n++] = e;
        while (z51_accept(r, ',')) {
            Z51Node *x = z51_expr(r);
            if (!x) {
                return z51_skip_line(r), NULL;
            }
            if (n < 8) {
                tg[n++] = x;
            }
        }
        if (!z51_expect(r, '=')) {
            return z51_skip_line(r), NULL;
        }
        int m = 0;
        do {
            Z51Node *x = z51_expr(r);
            if (!x) {
                return z51_skip_line(r), NULL;
            }
            if (m < 8) {
                vs[m++] = x;
            }
        } while (z51_accept(r, ','));
        if (m != n) {
            z51_err_at(r, t.line, t.col, "%d places and %d values", n, m);
            return z51_skip_line(r), NULL;
        }
        s->n = n;
        s->targets = z51_node_list(r, tg, n);
        s->values = z51_node_list(r, vs, n);
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_op(&r->tok, '=') || z51_is_op(&r->tok, Z51_OP_OPEQ)) {
        Z51Token op = r->tok;
        z51_next(r);
        Z51Node *v = z51_expr(r);
        if (!v) {
            return z51_skip_line(r), NULL;
        }
        Z51Stmt *s = new_stmt(r, Z51_ST_ASSIGN, &t);
        s->target = e;
        if (op.op == Z51_OP_OPEQ) {
            Z51Node *b = z51_new_node(r, Z51_N_BIN, &op);
            b->op = op.num;
            b->a = e; /* the same tree: read, then written (an index is computed twice) */
            b->b = v;
            v = b;
        }
        s->e = v;
        z51_end_of_statement(r);
        return s;
    }
    if (z51_is_op(&r->tok, Z51_OP_INC) || z51_is_op(&r->tok, Z51_OP_DEC)) {
        Z51Stmt *s = new_stmt(r, z51_is_op(&r->tok, Z51_OP_INC) ? Z51_ST_INC : Z51_ST_DEC, &t);
        s->target = e;
        z51_next(r);
        z51_end_of_statement(r);
        return s;
    }
    if (e->kind != Z51_N_CALL) {
        z51_err_at(r, e->line, e->col, "a value alone is not a statement");
        z51_skip_line(r);
        return NULL;
    }
    Z51Stmt *s = new_stmt(r, Z51_ST_EXPR, &t);
    s->e = e;
    z51_end_of_statement(r);
    return s;
}

Z51Stmt *z51_block(Z51 *r)
{
    Z51Token t = r->tok;
    if (!z51_expect(r, '{')) {
        z51_skip_line(r);
        return NULL;
    }
    Z51Stmt *b = new_stmt(r, Z51_ST_BLOCK, &t);
    Z51Stmt **tail = &b->first;
    for (;;) {
        z51_skip_nl(r);
        if (z51_is_op(&r->tok, '}')) {
            b->end_line = r->tok.line;
            z51_next(r);
            return b;
        }
        if (r->tok.kind == Z51_TK_EOF) {
            z51_err_at(r, t.line, t.col, "this { has no }");
            return b;
        }
        Z51Stmt *s = statement(r);
        if (s) {
            *tail = s;
            tail = &s->next;
        }
    }
}
