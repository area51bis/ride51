/*
 * z51/z51_check_fn.c - Checking: functions, the call graph, frames and overlays, the program.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- functions */

/* where each parameter and the result go */
void z51_place_params(Z51 *r, Z51Fn *f)
{
    int used = 0;
    for (int i = 0; i < f->nparams; i++) {
        Z51Param *p = &f->params[i];
        z51_layout(r, p->type);
        if (z51_is_agg(r, p->type)) {
            z51_err_at(r, p->line, p->col, "%s is %s: pass a pointer (*T) to it", p->name,
                       z51_atn(r, p->type));
            p->type = Z51_T_WORD;
        }
        if (p->imm && f->is_inline) {
            z51_err_at(r, p->line, p->col,
                       "an inline fn is copied where it is called already: %s needs no imm",
                       p->name);
            p->imm = false;
        }
        if (p->imm && z51_size_of(r, p->type) != 1 && z51_size_of(r, p->type) != 2) {
            z51_err_at(r, p->line, p->col, "an imm parameter is a byte or a word, not %s",
                       z51_atn(r, p->type));
            p->imm = false;
        }
        if (p->imm && r->in_rom && f->is_asm) {
            z51_err_at(r, p->line, p->col,
                       "%s is imm, and the code is in the ROM: an asm fn's imm needs it in RAM "
                       "(--code ram)", p->name);
            p->imm = false;
        }
        f->imm_fn |= p->imm && !r->in_rom;
        if (p->imm && (r->imm_plain || r->in_rom) && !f->is_asm) {
            p->imm = false; /* the program imm is weighed against; the ROM's code is not written */
        }
        if (!p->reg || p->imm) {
            continue; /* (an imm parameter is in the code) */
        }
        if (f->is_inline) {
            z51_err_at(r, p->line, p->col,
                       "an inline fn's parameters go where the compiler puts them: no in");
            p->reg = Z51_R_NONE;
            continue;
        }
        if (z51_word_like(r, p->type) != z51_reg_is_word(p->reg)) {
            z51_err_at(r, p->line, p->col, "%s does not go in %s", z51_atn(r, p->type),
                       z51_reg_names[p->reg]);
            continue;
        }
        if (used & z51_reg_mask(p->reg)) {
            z51_err_at(r, p->line, p->col, "%s is used twice", z51_reg_names[p->reg]);
        }
        used |= z51_reg_mask(p->reg);
    }
    for (int i = 0; i < f->nparams; i++) {
        Z51Param *p = &f->params[i];
        if (p->reg || f->is_inline || p->imm) {
            continue; /* inline: each one straight into its copy; imm: in the code */
        }
        static const int bytes[] = { Z51_R_A, Z51_R_B, Z51_R_C, Z51_R_D, Z51_R_E },
                         words[] = { Z51_R_HL, Z51_R_DE, Z51_R_BC };
        bool w = z51_word_like(r, p->type);
        const int *list = w ? words : bytes;
        int n = w ? 3 : 5;
        for (int k = 0; k < n; k++) {
            if (!(used & z51_reg_mask(list[k]))) {
                p->reg = list[k];
                used |= z51_reg_mask(list[k]);
                break;
            }
        }
        if (!p->reg && f->is_asm) {
            z51_err_at(r, p->line, p->col, "no register left for %s: say where it goes (in ...)",
                       p->name);
        }
    }
    if (f->rtype != Z51_T_VOID) {
        z51_layout(r, f->rtype);
        if (z51_is_agg(r, f->rtype)) {
            z51_err_at(r, f->s->line, f->s->col,
                       "a function returns a number, a bool or a pointer, not %s",
                       z51_atn(r, f->rtype));
            f->rtype = Z51_T_WORD;
        }
        if (f->rreg && f->is_inline) {
            z51_err_at(r, f->s->line, f->s->col,
                       "an inline fn's result goes where the compiler puts it: no in");
        }
        if (f->is_inline) {
            f->rreg = Z51_R_NONE;
        }
        if (!f->rreg) {
            f->rreg = f->rtype == Z51_T_BOOL       ? Z51_F_CARRY
                      : z51_word_like(r, f->rtype) ? Z51_R_HL
                                                   : Z51_R_A;
        }
        bool good =
            z51_word_like(r, f->rtype)
                ? z51_reg_is_word(f->rreg)
                : z51_reg_is_byte(f->rreg) || (f->rtype == Z51_T_BOOL && f->rreg >= Z51_F_CARRY);
        if (!good) {
            z51_err_at(r, f->s->line, f->s->col, "%s result does not go in %s",
                       z51_atn(r, f->rtype), z51_reg_names[f->rreg]);
        }
        if (f->keeps & z51_reg_mask(f->rreg)) {
            z51_err_at(r, f->s->line, f->s->col, "the result goes in %s, which it keeps",
                       z51_reg_names[f->rreg]);
        }
    } else if (f->rreg) {
        z51_err_at(r, f->s->line, f->s->col, "a function without a result has nothing to place");
    }
}

/* Recursion is found, not declared (B-9): the call graph's strongly connected components (Tarjan),
 * each function of a cycle recursive (its locals kept on the stack around the calls that can come
 * back). f->mark is the function's place in r->fns meanwhile. */
typedef struct SccState {
    Z51 *r;
    int *index, *low, next;
    bool *on;
    Z51Fn **stack;
    int depth;
} SccState;

static void scc_visit(SccState *st, Z51Fn *f)
{
    int v = f->mark;
    bool self = false;
    st->index[v] = st->low[v] = st->next++;
    st->stack[st->depth++] = f, st->on[v] = true;
    for (int i = 0; i < f->ncalls; i++) {
        int w = f->calls[i]->mark;
        self |= f->calls[i] == f;
        if (st->index[w] < 0) {
            scc_visit(st, f->calls[i]);
            st->low[v] = st->low[w] < st->low[v] ? st->low[w] : st->low[v];
        } else if (st->on[w] && st->index[w] < st->low[v]) {
            st->low[v] = st->index[w];
        }
    }
    if (st->low[v] != st->index[v]) {
        return;
    }
    int top = st->depth;
    while (st->stack[--st->depth] != f) {
    }
    if (top - st->depth == 1 && !self) {
        st->on[v] = false;
        return;
    }
    char chain[400] = "";
    for (int i = st->depth; i < top; i++) {
        strncat(chain, st->stack[i]->s->name, sizeof chain - strlen(chain) - 1);
        strncat(chain, " -> ", sizeof chain - strlen(chain) - 1);
    }
    strncat(chain, f->s->name, sizeof chain - strlen(chain) - 1);
    for (int i = st->depth; i < top; i++) {
        Z51Fn *g = st->stack[i];
        st->on[g->mark] = false;
        if (g->is_inline) { /* its expansion would never end */
            st->r->unit = g->unit;
            z51_err_at(st->r, g->s->line, g->s->col, "%s is inline and calls itself (%s)",
                       g->s->name, chain);
        }
        g->recursive = true;
    }
}

static void find_recursion(Z51 *r)
{
    int n = r->nfns ? r->nfns : 1;
    SccState st = { r, core_alloc(sizeof(int) * (size_t)n), core_alloc(sizeof(int) * (size_t)n), 0,
                    core_alloc_zero(sizeof(bool) * (size_t)n),
                    core_alloc(sizeof(Z51Fn *) * (size_t)n), 0 };
    for (int i = 0; i < r->nfns; i++) {
        r->fns[i]->mark = i, st.index[i] = -1;
    }
    for (int i = 0; i < r->nfns; i++) {
        if (st.index[i] < 0) {
            scc_visit(&st, r->fns[i]);
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        r->fns[i]->mark = 0;
    }
    core_free(st.index), core_free(st.low), core_free(st.on), core_free(st.stack);
}

/* the frames: a function's locals after those of every function that can be active when it runs
 * (the callers'); functions never active together share memory */
static void topo(Z51Fn *f, Z51Fn **order, int *n)
{
    if (f->mark == 3) {
        return;
    }
    f->mark = 3;
    for (int i = 0; i < f->ncalls; i++) {
        topo(f->calls[i], order, n);
    }
    order[(*n)++] = f;
}

static void mark_reach(Z51Fn *f, int bit)
{
    if (f->reach & bit) {
        return;
    }
    f->reach |= bit;
    for (int i = 0; i < f->ncalls; i++) {
        mark_reach(f->calls[i], bit);
    }
}

/* the frames of the functions the program uses (their locals with a place: not nomem); the
 * interrupt's (and what it calls) above all the others: it can come at any moment */
void z51_place_frames(Z51 *r)
{
    Z51Fn **order = core_alloc(sizeof(Z51Fn *) * (size_t)(r->nfns ? r->nfns : 1));
    int n = 0;
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->mark == 3) {
            r->fns[i]->mark = 0; /* (placed again after the passes: z51_locals_pass) */
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->reach) {
            topo(r->fns[i], order, &n);
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        f->frame = 0;
        for (int k = 0; k < f->nlocals && !f->is_inline;
             k++) { /* (an inline fn's are its callers') */
            Z51Sym *v = f->locals[k];
            v->off = f->frame;
            f->frame += v->nomem ? 0 : z51_size_of(r, v->type);
        }
        if (f->recursive) {
            f->frame = (f->frame + 1) & ~1; /* saved and restored word by word */
        }
        f->frame_off = 0;
    }
    for (int i = n - 1; i >= 0; i--) { /* callers before what they call */
        Z51Fn *f = order[i];
        for (int k = 0; k < f->ncalls; k++) {
            if (f->calls[k]->frame_off < f->frame_off + f->frame) {
                f->calls[k]->frame_off = f->frame_off + f->frame;
            }
        }
    }
    int top = 0;
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->reach == 1 && r->fns[i]->frame_off + r->fns[i]->frame > top) {
            top = r->fns[i]->frame_off + r->fns[i]->frame;
        }
    }
    r->overlay = top;
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (f->reach != 2) {
            continue;
        }
        f->frame_off += top;
        if (f->frame_off + f->frame > r->overlay) {
            r->overlay = f->frame_off + f->frame;
        }
    }
    core_free(order);
}

/* a value the compiler writes as data: a number, an address known when assembling (a string's, a
 * global's, a function's), or a literal of those (a global's first value, constant data, a local's
 * copy) */
bool z51_init_ok(Z51 *r, const Z51Node *e)
{
    switch (e->kind) {
    case Z51_N_NUM:
    case Z51_N_STR: return true;
    case Z51_N_LIT:
    case Z51_N_ARRAY: return e->constant;
    case Z51_N_ADDR:
    case Z51_N_DECAY: {
        const Z51Node *p = e->a;
        while (p->kind == Z51_N_FIELD || (p->kind == Z51_N_INDEX && p->b->kind == Z51_N_NUM)) {
            p = p->a;
        }
        return (p->kind == Z51_N_NAME && p->sym && (p->sym->kind == Z51_S_FN || !p->sym->local)) ||
               p->kind == Z51_N_STR ||
               ((p->kind == Z51_N_LIT || p->kind == Z51_N_ARRAY) && p->constant);
    }
    }
    (void)r;
    return false;
}

/* whether every call to inline fn `f` that `x` makes hands its arguments on (z51_hands_on), and
 * so do those of the inline fns x expands (`depth` against an inline fn that expands itself) */
static bool hands_on_to(const Z51Fn *x, const Z51Fn *f, int depth)
{
    for (int i = 0; i < x->ninl_calls; i++) {
        const Z51Node *e = x->inl_calls[i];
        if (e->sym->f == f && !z51_hands_on(e)) {
            return false;
        }
    }
    for (int i = 0; i < x->ncalls; i++) {
        const Z51Fn *h = x->calls[i];
        if (h->is_inline && h != f && (depth > 8 || !hands_on_to(h, f, depth + 1))) {
            return false;
        }
    }
    return true;
}

/* whether every expansion of inline fn `f` in `c`, itself or through the inline fns it expands,
 * hands its arguments on: f then has no copies of its parameters in c */
static bool handed_on_in(const Z51Fn *c, const Z51Fn *f)
{
    return f->nlocals <= f->nparams && hands_on_to(c, f, 0);
}

/* each function's own copies of the locals (parameters too) of the inline fns expanded in it,
 * through other inline fns: each expansion uses the caller's, which live (and may go to registers)
 * as its other locals do; none for one whose every call hands its arguments on */
static void inline_copies_of(Z51 *r, Z51Fn *c, Z51Fn *f)
{
    for (int i = 0; i < c->ninl; i++) {
        if (c->inl_of[i]->owner == f) {
            return; /* done */
        }
    }
    for (int k = 0; k < f->nlocals && !handed_on_in(c, f); k++) {
        Z51Sym *v = f->locals[k];
        const char *name = v->name[0] == '@' ? z51_strf(r, "@%s.%s", f->s->name, v->name + 1)
                                             : z51_strf(r, "%s.%s", f->s->name, v->name);
        Z51Sym *x = z51_new_var(r, name, v->line, v->col);
        x->unit = v->unit, x->type = v->type, x->readonly = v->readonly, x->copy = true;
        r->cur = c;
        z51_add_local(r, x);
        c->inl_of = z51_grow(c->inl_of, &c->capinl, c->ninl + 1, sizeof *c->inl_of);
        c->inl_as = core_realloc(c->inl_as, sizeof(Z51Sym *) * (size_t)c->capinl);
        c->inl_of[c->ninl] = v, c->inl_as[c->ninl++] = x;
    }
    if (!f->nlocals || handed_on_in(c, f)) { /* (marked done without copies too) */
        c->inl_of = z51_grow(c->inl_of, &c->capinl, c->ninl + 1, sizeof *c->inl_of);
        c->inl_as = core_realloc(c->inl_as, sizeof(Z51Sym *) * (size_t)c->capinl);
        Z51Sym *none = z51_new_var(r, "@none", 0, 0);
        none->owner = f;
        c->inl_of[c->ninl] = none, c->inl_as[c->ninl++] = NULL;
    }
    for (int i = 0; i < f->ncalls; i++) {
        if (f->calls[i]->is_inline) {
            inline_copies_of(r, c, f->calls[i]);
        }
    }
}

static void inline_copies(Z51 *r)
{
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *c = r->fns[i];
        if (!c->reach || c->is_inline || c->is_sig) {
            continue;
        }
        for (int k = 0; k < c->ncalls; k++) {
            if (c->calls[k]->is_inline) {
                inline_copies_of(r, c, c->calls[k]);
            }
        }
    }
    r->cur = NULL;
}

/* ---- #assert (D-18) ---- */

void z51_assert_directive(Z51 *r, int unit, int line, int col, const char *text)
{
    size_t n = strlen(text);
    const char *cut = strstr(text, "//"); /* (a comment after it) */
    if (cut) {
        n = (size_t)(cut - text);
    }
    while (n && (text[n - 1] == ' ' || text[n - 1] == '\t' || text[n - 1] == '\r')) {
        n--;
    }
    if (!n) {
        z51_err_at(r, line, col, "#assert needs a condition: #assert sizeof(Ship) == 6");
        return;
    }
    r->asserts = z51_grow(r->asserts, &r->capasserts, r->nasserts + 1, sizeof *r->asserts);
    r->asserts[r->nasserts++] = (Z51AssertAt){ unit, line, col, z51_str_n(r, text, n) };
}

void z51_check_asserts(Z51 *r)
{
    for (int i = 0; i < r->nasserts; i++) {
        const Z51AssertAt *a = &r->asserts[i];
        /* its text read where it was: spaces up to its column, so that messages point there */
        size_t n = strlen(a->text), pad = a->col > 1 ? (size_t)(a->col - 1) : 0;
        char *src = z51_alloc(r, pad + n + 1);
        memset(src, ' ', pad), memcpy(src + pad, a->text, n);
        r->unit = a->unit, r->cur = NULL, r->nscope = 0, r->ctx_bank = -1;
        r->lx = (Z51LexState){ src, 0, pad + n, a->line, 0, false };
        z51_next(r);
        Z51Node *e = z51_expr(r);
        if (!e) {
            continue;
        }
        if (r->tok.kind != Z51_TK_EOF && r->tok.kind != Z51_TK_NL) {
            z51_err_at(r, r->tok.line, r->tok.col, "#assert takes one condition");
            continue;
        }
        if (!z51_check_expr(r, e)) {
            continue;
        }
        if (e->kind != Z51_N_NUM || e->type == Z51_T_REAL) {
            z51_err_at(r, a->line, a->col, "#assert's condition is one the compiler knows");
        } else if (!e->value) {
            z51_err_at(r, a->line, a->col, "#assert failed: %s", a->text);
        }
    }
}

void z51_check_program(Z51 *r)
{
    z51_optimize_place(r);
    z51_find_no_code(r);
    z51_inline_once_called(r);
    for (int t = Z51_T_FIRST; t < r->ntypes; t++) {
        z51_layout(r, t);
    }
    for (int i = 0; i < r->nsyms; i++) {
        if (r->syms[i]->kind != Z51_S_CONST) {
            r->syms[i]->label = z51_global_label(r, r->syms[i]);
        }
    }
    /* the banks first: what is in them decides what can be named where */
    bool told48 = false;
    for (int i = 0; i < r->nbds; i++) {
        Z51BankDecl *bd = r->bds[i];
        r->unit = bd->unit, r->cur = NULL, r->nscope = 0, r->ctx_bank = -1;
        if (!z51_check_expr(r, bd->e)) {
            continue;
        }
        int32_t b = bd->e->kind == Z51_N_NUM && bd->e->type != Z51_T_REAL ? bd->e->value : -1;
        const Z51Banks *banks = r->profile->banks;
        if (!banks) {
            if (!told48) {
                z51_err_at(r, bd->line, bd->col, "this program is for the %s, which has no banks",
                           r->profile->name);
            }
            told48 = true;
        } else if (b < banks->first || b > banks->last) {
            z51_err_at(r, bd->e->line, bd->e->col, "%s's banks are %d to %d", banks->machine,
                       banks->first, banks->last);
        } else if (banks->always >> b & 1) {
            z51_err_at(
                r, bd->e->line, bd->e->col,
                "bank %d is the memory at %s, always there: what goes there needs no bank { }",
                (int)b, b == 2 ? "8000h" : "4000h (with the screen)");
        } else {
            bd->bank = (int)b, r->banks = true;
        }
    }
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        r->unit = s->unit, r->cur = NULL, r->nscope = 0, r->ctx_bank = z51_sym_bank(s);
        bool ok;
        if (s->kind == Z51_S_CONST) {
            z51_const_value(r, s, &ok);
        }
        if (s->kind != Z51_S_VAR) {
            continue;
        }
        if (s->type >= 0) {
            z51_layout(r, s->type);
        }
        if (s->e) {
            if (z51_check_to(r, s->e, s->type, s->name)) {
                if (s->type < 0) {
                    s->type = z51_type_from_value(r, s, s->e);
                    if (s->type < 0) {
                        s->type = Z51_T_BYTE;
                    }
                }
                if (z51_no_struct_copy(r, s->e, s->type) &&
                    z51_coerce(r, s->e, s->type, s->name)) {
                    if (!z51_init_ok(r, s->e)) {
                        z51_err_at(r, s->e->line, s->e->col,
                                   "a global's first value is one the compiler knows");
                    } else {
                        s->has_init = true;
                    }
                }
            }
            if (s->type < 0) {
                s->type = Z51_T_BYTE;
            }
        }
        if (s->at_e && z51_check_expr(r, s->at_e)) {
            if (s->at_e->kind != Z51_N_NUM || s->at_e->value < 0 || s->at_e->value > 0xFFFF) {
                z51_err_at(r, s->at_e->line, s->at_e->col,
                           "@ takes an address the compiler can compute");
            } else if (z51_sym_bank(s) >= 0 && !z51_in_window(r, s->at_e->value)) {
                z51_err_at(r, s->at_e->line, s->at_e->col,
                           "a bank is at %04Xh: @ in a bank { } takes an address from there",
                           (unsigned)r->profile->banks->window);
            } else if (z51_sym_bank(s) < 0 && r->banks && z51_in_window(r, s->at_e->value) &&
                       s->has_init) {
                z51_err_at(
                    r, s->at_e->line, s->at_e->col,
                    "with banks, %04Xh-%04Xh is the bank paged in: %s goes in a bank { } to be "
                    "there",
                    (unsigned)r->profile->banks->window,
                    (unsigned)r->profile->banks->window + 0x3FFFu, s->name);
            } else {
                s->at = true, s->addr = s->at_e->value;
            }
        }
        if (s->align_e && z51_check_expr(r, s->align_e)) {
            int32_t v = s->align_e->kind == Z51_N_NUM ? s->align_e->value : 0;
            if (v < 1 || v > 0x8000 || (v & (v - 1))) {
                z51_err_at(r, s->align_e->line, s->align_e->col, "align takes a power of two");
            } else {
                s->align = v;
            }
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (f->is_sig) {
            continue; /* (placed when made) */
        }
        r->unit = f->unit, r->cur = f;
        z51_place_params(r, f);
        for (int k = 0; k < f->nparams; k++) {
            Z51Param *p = &f->params[k];
            if (f->is_asm && !p->imm) {
                continue; /* an asm fn's parameters are its registers */
            }
            p->var = z51_new_var(r, p->name, p->line, p->col);
            p->var->type = p->type;
            if (p->imm) { /* no memory: the calls write the code's places (z51_imm_expand) */
                p->var->imm = true, p->var->local = true, p->var->owner = f;
                p->var->label = z51_strf(r, "%s.@set", z51_imm_token(r, f, p));
            } else {
                z51_add_local(r, p->var);
            }
        }
    }
    /* the parameters' values (= ...): numbers the compiler knows, given where a call leaves them
     * out */
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        r->unit = f->unit, r->cur = NULL, r->nscope = 0, r->ctx_bank = z51_fn_bank(f);
        for (int k = 0; k < f->nparams; k++) {
            Z51Param *p = &f->params[k];
            if (!p->def) {
                continue;
            }
            char what[160];
            snprintf(what, sizeof what, "%s's %s", f->s->name, p->name);
            bool good =
                z51_check_to(r, p->def, p->type, what) && z51_coerce(r, p->def, p->type, what);
            if (good && (p->def->kind != Z51_N_NUM || p->def->type == Z51_T_REAL)) {
                z51_err_at(r, p->def->line, p->def->col,
                           "a parameter's value (= ...) is a number the compiler knows");
                good = false;
            }
            if (!good) { /* (told): calls still leave it out */
                Z51Node *z = z51_new_node(r, Z51_N_NUM, &(Z51Token){ 0 });
                z->type = p->type, z->checked = true;
                p->def = z;
            }
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        r->unit = f->unit, r->cur = f, r->nscope = 0, r->nloop_names = 0,
        r->ctx_bank = z51_fn_bank(f);
        if (f->external && f->s->bd) {
            z51_err_at(
                r, f->s->line, f->s->col,
                "%s is in an import asm, which goes where its file puts it: declare it outside "
                "bank { }",
                f->s->name);
        }
        if (f->external || f->is_sig) {
            continue; /* its code is in an import asm; a signature has none */
        }
        z51_check_labels(r, f);
        if (f->is_asm) {
            if (!f->asm_text) {
                continue; /* its block could not be read */
            }
            z51_rewrite_asm(r, f->asm_text, f->asm_line, &f->asm_lines, &f->nasm);
            continue;
        }
        for (int k = 0; k < f->nparams; k++) {
            r->scope[r->nscope++] = f->params[k].var;
        }
        if (f->body) {
            z51_check_block(r, f->body);
            z51_check_uninit(r, f);
            if (f->rtype != Z51_T_VOID && !z51_must_return(f->body)) {
                z51_err_at(r, f->body->end_line, 1, "%s must return %s at its end", f->s->name,
                           z51_atn(r, f->rtype));
            }
        }
    }
    for (int t = Z51_T_FIRST; t < r->ntypes; t++) { /* [] where no first value gives the count */
        if (z51_ty(r, t)->kind == Z51_TY_ARRAY && z51_ty(r, t)->n == Z51_OPEN_COUNT) {
            Z51TypeInfo *x = z51_ty(r, t);
            r->unit = x->unit;
            z51_err_at(
                r, x->line, x->col,
                "[] takes the count of a first value (var a: byte[] = ...): here there is none");
            x->n = 1;
            z51_layout(r, t);
        }
    }
    /* the functions whose address is taken: what a call through a pointer of their signature may
     * call */
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!f->addressed) {
            continue;
        }
        r->unit = f->addr_unit, r->cur = NULL;
        const char *why =
            f->is_inline   ? "an inline fn has no code of its own"
            : f->interrupt ? "the interrupt fn is entered by IM 2, not called"
            : z51_fn_bank(f) >= 0
                ? "it is in a bank: its address means something only while that bank is paged in"
                : NULL;
        if (why) {
            z51_err_at(r, f->addr_line, f->addr_col, "%s has no address to point to: %s",
                       f->s->name, why);
            continue;
        }
        Z51Fn *sg = z51_sig_fn(r, f->sig_type, f->addr_line, f->addr_col);
        bool same = f->rreg == sg->rreg;
        for (int k = 0; k < f->nparams && same; k++) {
            same = f->params[k].reg == sg->params[k].reg;
        }
        if (!same) {
            z51_err_at(
                r, f->addr_line, f->addr_col,
                "%s's parameters or result are not where a call through a pointer puts them (the "
                "default places, "
                "without in)",
                f->s->name);
        }
        z51_add_call(sg, f);
    }
    r->cur = NULL, r->nscope = 0, r->unit = 0, r->ctx_bank = -1;
    Z51Sym *m = z51_lookup(r, "main");
    if ((!m || m->kind != Z51_S_FN) && r->module_allowed) {
        m = NULL; /* a module read on its own: every function of its file, as if called */
        for (int i = 0; i < r->nfns; i++) {
            if (r->fns[i]->unit == 0 && !r->fns[i]->is_inline && !r->fns[i]->is_sig &&
                !r->fns[i]->interrupt) {
                mark_reach(r->fns[i], 1);
            }
        }
    } else if (!m || m->kind != Z51_S_FN) {
        z51_err_file(r, r->units[0].file, 1, 1, "no main function: the program starts there");
    } else if (m->f->nparams || m->f->rtype != Z51_T_VOID) {
        r->unit = m->unit;
        z51_err_at(r, m->line, m->col, "main takes no values and returns nothing");
    } else if (m->bd) {
        r->unit = m->unit;
        z51_err_at(r, m->line, m->col, "main goes outside bank { }: the program starts there");
    }
    find_recursion(r);
    /* the interrupt: one, nothing in or out; what it calls is its own */
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!f->interrupt) {
            continue;
        }
        r->unit = f->unit;
        if (r->interrupt) {
            z51_err_at(r, f->s->line, f->s->col, "a second interrupt fn (the first: %s)",
                       r->interrupt->s->name);
        } else if (r->rom) {
            z51_err_at(
                r, f->s->line, f->s->col,
                "an interrupt fn in a program that imports \"rom\" (%s, line %d): the ROM's "
                "own interrupt runs",
                r->files[r->rom_line.file].path, r->rom_line.line);
        } else {
            r->interrupt = f;
        }
        if (f->nparams || f->rtype != Z51_T_VOID || f->is_asm) {
            z51_err_at(r, f->s->line, f->s->col,
                       "an interrupt fn takes nothing and returns nothing");
        }
        if (f->keeps) {
            z51_err_at(r, f->s->line, f->s->col, "an interrupt fn keeps every register already");
        }
        if (f->s->bd) {
            z51_err_at(r, f->s->line, f->s->col,
                       "an interrupt fn goes outside bank { }: it may come with any bank paged in");
        }
    }
    if (m && m->kind == Z51_S_FN) {
        mark_reach(m->f, 1);
    }
    if (r->interrupt) {
        mark_reach(r->interrupt, 2);
    }
    for (int i = 0; i < r->nfns;
         i++) { /* an address in a global's first value: its code is there */
        if (r->fns[i]->addressed && !r->fns[i]->reach && !r->fns[i]->is_inline) {
            mark_reach(r->fns[i], 1);
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->reach == 3 && !r->fns[i]->is_inline &&
            !r->fns[i]->is_sig) { /* (an inline fn's locals are each caller's) */
            Z51Fn *f = r->fns[i];
            r->unit = f->unit;
            z51_err_at(
                r, f->s->line, f->s->col,
                "%s is called from the interrupt and from the program: its locals would be shared",
                f->s->name);
        }
    }
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!f->is_inline) {
            continue;
        }
        r->unit = f->unit;
        if (f->has_asm) {
            z51_err_at(r, f->s->line, f->s->col,
                       "an inline fn has no asm { }: its labels would be there twice");
        }
    }
    z51_imm_check(r);
    z51_check_asserts(r);
    if (!r->nerrors) {
        inline_copies(r);
    }
    if (!r->nerrors) {
        z51_place_frames(r);
    }
}
