/*
 * z51/z51_check_expr.c - Checking: names, expressions, constants, calls.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool sym_visible(const Z51 *r, const Z51Sym *s)
{
    return z51_visible_from(r, s->unit, s->priv, r->unit);
}

Z51Sym *z51_lookup(Z51 *r, const char *name)
{
    for (int i = r->nscope - 1; i >= 0; i--) {
        if (!strcmp(r->scope[i]->name, name)) {
            return r->scope[i];
        }
    }
    for (int i = 0; i < r->nsyms; i++) {
        if (!strcmp(r->syms[i]->name, name) && sym_visible(r, r->syms[i])) {
            return r->syms[i];
        }
    }
    return NULL;
}

static int32_t wrap(const Z51 *r, int32_t v, int type)
{
    if (type == Z51_T_BOOL) {
        return v != 0;
    }
    if (type == Z51_T_INT) {
        return v;
    }
    if (z51_byte_like(r, type)) {
        return v & 0xFF;
    }
    if (z51_word_like(r, type)) {
        return v & 0xFFFF;
    }
    return v;
}

static void make_num(Z51 *r, Z51Node *e, int32_t v, int type)
{
    e->kind = Z51_N_NUM, e->value = wrap(r, v, type), e->type = type;
    e->a = e->b = NULL, e->sym = NULL, e->checked = true;
}

Z51Node *z51_copy_node(Z51 *r, const Z51Node *e)
{
    Z51Node *c = z51_alloc(r, sizeof *c);
    *c = *e;
    return c;
}

/* a whole tree copied (checking changes the nodes: { i => ... } checks its value once per
 * element) */
static Z51Node *copy_tree(Z51 *r, const Z51Node *e)
{
    if (!e) {
        return NULL;
    }
    Z51Node *c = z51_copy_node(r, e);
    c->a = copy_tree(r, e->a), c->b = copy_tree(r, e->b);
    if (e->nargs) {
        c->args = z51_alloc(r, sizeof(Z51Node *) * (size_t)e->nargs);
        for (int i = 0; i < e->nargs; i++) {
            c->args[i] = copy_tree(r, e->args[i]);
        }
    }
    return c;
}

/* e becomes kind(copy of e) */
static Z51Node *wrap_node(Z51 *r, Z51Node *e, int kind, int type)
{
    Z51Node *c = z51_copy_node(r, e);
    memset(e, 0, sizeof *e);
    e->kind = kind, e->type = type, e->a = c, e->line = c->line, e->col = c->col, e->checked = true;
    return e;
}

/* a value made larger: a byte (zero) or an sbyte (its sign) to a word / sword; to a fix / sfix
 * as the integer part (N_WIDEN: op 0, 's', 'f') */
static void widen_to(Z51 *r, Z51Node *e, int to, bool warn)
{
    int from = e->type;
    if (e->kind == Z51_N_NUM) {
        int32_t v = from == Z51_T_SBYTE ? (int8_t)e->value : e->value & 0xFF;
        if (z51_is_fixed(to)) {
            v *= 256;
        }
        e->value = wrap(r, v, to), e->type = to;
        return;
    }
    if (warn) {
        z51_diag_at(r, Z51_D_WIDEN, e->line, e->col, "%s widened to %s (write %s to say so)",
                    z51_atn(r, from), z51_atn(r, to), z51_cast_text(r, z51_tn(r, to), e));
    }
    wrap_node(r, e, Z51_N_WIDEN, to);
    e->op = z51_is_fixed(to) ? 'f' : from == Z51_T_SBYTE ? 's' : 0;
}

static void widen(Z51 *r, Z51Node *e, bool warn)
{
    widen_to(r, e, e->type == Z51_T_SBYTE ? Z51_T_SWORD : Z51_T_WORD, warn);
}

bool z51_string_bytes(Z51 *r, Z51Node *e)
{
    if (!e->nargs) {
        return true;
    }
    int extra = 0;
    bool ok = true;
    for (int i = 0; i < e->nargs; i++) { /* their values: a byte each, a word two */
        Z51Node *c = e->args[i];
        if (!z51_check_expr(r, c)) {
            ok = false;
            continue;
        }
        bool number = c->kind == Z51_N_NUM && c->type != Z51_T_NULL && c->type != Z51_T_REAL &&
                      !z51_is_fixed(c->type);
        if (!number || c->value < -128 || c->value > 65535) {
            z51_err_at(r, c->line, c->col, "a string's \\{...} takes bytes and words, not %s",
                       c->kind == Z51_N_NUM ? "this number" : z51_atn(r, c->type));
            ok = false;
            continue;
        }
        extra += c->type == Z51_T_WORD || c->type == Z51_T_SWORD || c->value > 255 ? 2 : 1;
    }
    if (!ok) {
        e->nargs = 0;
        return false;
    }
    uint8_t *bytes = z51_alloc(r, (size_t)(e->nbytes + extra) + 1);
    int k = 0, from = 0;
    for (int i = 0; i < e->nargs; i++) {
        Z51Node *c = e->args[i];
        memcpy(bytes + k, e->bytes + from, (size_t)(e->at[i] - from));
        k += e->at[i] - from, from = e->at[i];
        bytes[k++] = (uint8_t)c->value;
        if (c->type == Z51_T_WORD || c->type == Z51_T_SWORD || c->value > 255) {
            bytes[k++] = (uint8_t)(c->value >> 8);
        }
    }
    memcpy(bytes + k, e->bytes + from, (size_t)(e->nbytes - from));
    e->nbytes = k + e->nbytes - from, e->bytes = bytes, e->nargs = 0;
    return true;
}

bool z51_is_place(const Z51 *r, const Z51Node *e)
{
    switch (e->kind) {
    case Z51_N_NAME: return e->sym && (e->sym->kind == Z51_S_VAR || e->sym->readonly);
    case Z51_N_INDEX:
    case Z51_N_DEREF:
    case Z51_N_STR: return true;
    case Z51_N_FIELD: return z51_kind_of(r, e->a->type) == Z51_TY_STRUCT;
    case Z51_N_LIT:
    case Z51_N_ARRAY: return e->constant;
    }
    return false;
}

/* a bits field: not a place of its own */
bool z51_is_bitfield(const Z51 *r, const Z51Node *e)
{
    return e->kind == Z51_N_FIELD && z51_kind_of(r, e->a->type) == Z51_TY_BITS;
}

/* a signed type's bits as a number */
int32_t z51_signed_value(int32_t v, int t)
{
    if (t == Z51_T_SBYTE) {
        return (int8_t)v;
    }
    if (t == Z51_T_SWORD || t == Z51_T_SFIX) {
        return (int16_t)v;
    }
    if (t == Z51_T_FIX) {
        return v & 0xFFFF;
    }
    return v;
}

/* a constant as a number: fix and sfix as 8.8 */
static double num_value(const Z51Node *e)
{
    if (e->type == Z51_T_REAL) {
        return e->real;
    }
    if (z51_is_fixed(e->type)) {
        return z51_signed_value(e->value, e->type) / 256.0;
    }
    return z51_signed_value(e->value, e->type);
}

static void make_real(Z51Node *e, double v)
{
    e->kind = Z51_N_NUM, e->type = Z51_T_REAL, e->real = v, e->value = (int32_t)v;
    e->a = e->b = NULL, e->sym = NULL, e->checked = true;
}

/* the integer nearest */
static int32_t round_real(double v)
{
    return (int32_t)(v < 0 ? v - 0.5 : v + 0.5);
}

/* the widening that mixing two types makes: the larger one, or -1 */
static int wider(int a, int b)
{
    static const int w[][3] = { { Z51_T_BYTE, Z51_T_WORD, Z51_T_WORD },
                                { Z51_T_SBYTE, Z51_T_SWORD, Z51_T_SWORD },
                                { Z51_T_BYTE, Z51_T_SWORD, Z51_T_SWORD },
                                { Z51_T_BYTE, Z51_T_FIX, Z51_T_FIX },
                                { Z51_T_SBYTE, Z51_T_SFIX, Z51_T_SFIX } };
    for (size_t i = 0; i < sizeof w / sizeof *w; i++) {
        if ((a == w[i][0] && b == w[i][1]) || (b == w[i][0] && a == w[i][1])) {
            return w[i][2];
        }
    }
    return -1;
}

bool z51_coerce(Z51 *r, Z51Node *e, int want, const char *what)
{
    int have = e->type;
    char w[200] = "";
    if (what) {
        snprintf(w, sizeof w, " for %s", what);
    }
    if (z51_same_type(r, have, want)) {
        return true;
    }
    if (have == Z51_T_INT && z51_is_number(want)) {
        int64_t v = e->value, lo, hi;
        if (z51_is_fixed(want)) {
            v *= 256;
        }
        switch (want) {
        case Z51_T_BYTE: lo = -128, hi = 255; break;
        case Z51_T_SBYTE: lo = -128, hi = 127; break;
        case Z51_T_SWORD:
        case Z51_T_SFIX: lo = -32768, hi = 32767; break;
        case Z51_T_FIX: lo = 0, hi = 65535; break;
        default: lo = -32768, hi = 65535;
        }
        if (v < lo || v > hi) {
            z51_err_at(r, e->line, e->col, "%d does not fit in %s%s", (int)e->value,
                       z51_atn(r, want), w);
            return false;
        }
        e->value = wrap(r, (int32_t)v, want), e->type = want;
        return true;
    }
    if (have == Z51_T_REAL && z51_is_fixed(want)) {
        int32_t v = round_real(e->real * 256);
        if (want == Z51_T_FIX ? v < 0 || v > 65535 : v < -32768 || v > 32767) {
            z51_err_at(r, e->line, e->col, "%g does not fit in %s%s", e->real, z51_atn(r, want), w);
            return false;
        }
        e->value = wrap(r, v, want), e->type = want;
        return true;
    }
    if (have == Z51_T_REAL) {
        z51_err_at(
            r, e->line, e->col,
            "a real number where %s is expected%s (a fix or an sfix holds one; (%s)x rounds it)",
            z51_atn(r, want), w, z51_tn(r, want));
        return false;
    }
    if (wider(have, want) == want) {
        widen_to(r, e, want, true);
        return true;
    }
    if ((have == Z51_T_NULL || (have == Z51_T_INT && e->kind == Z51_N_NUM)) &&
        z51_kind_of(r, want) == Z51_TY_PTR) { /* null, an address */
        if (have == Z51_T_INT && (e->value < 0 || e->value > 0xFFFF)) {
            z51_err_at(r, e->line, e->col, "%d is not an address", (int)e->value);
            return false;
        }
        e->type = want;
        return true;
    }
    if (z51_kind_of(r, have) == Z51_TY_ARRAY && z51_kind_of(r, want) == Z51_TY_PTR &&
        z51_same_type(r, z51_ty(r, have)->elem, z51_ty(r, want)->elem)) {
        if (!z51_is_place(r, e)) {
            z51_err_at(r, e->line, e->col, "this array has no address");
            return false;
        }
        wrap_node(r, e, Z51_N_DECAY, want);
        return true;
    }
    if (want == Z51_T_BOOL && (z51_is_number(have) || have == Z51_T_INT)) {
        z51_err_at(r, e->line, e->col, "%s where a bool is expected%s (write x != 0)",
                   z51_atn(r, have), w);
    } else if (want == Z51_T_BYTE && have == Z51_T_WORD) {
        z51_err_at(r, e->line, e->col,
                   "a word where a byte is expected%s ((byte)x takes its low byte)", w);
    } else if (have == Z51_T_INT) {
        z51_err_at(r, e->line, e->col, "a number where %s is expected%s", z51_atn(r, want), w);
    } else if (z51_is_number(have) && z51_is_number(want)) {
        z51_err_at(r, e->line, e->col, "%s where %s is expected%s ((%s)x converts it)",
                   z51_atn(r, have), z51_atn(r, want), w, z51_tn(r, want));
    } else {
        z51_err_at(r, e->line, e->col, "%s where %s is expected%s", z51_atn(r, have),
                   z51_atn(r, want), w);
    }
    return false;
}

bool z51_is_compare(int op)
{
    return op == Z51_OP_EQ || op == Z51_OP_NE || op == '<' || op == Z51_OP_LE || op == '>' ||
           op == Z51_OP_GE;
}

/* a bare name that is not anything here: maybe a value of the enum expected */
static bool unknown_name(Z51 *r, const Z51Node *e)
{
    return e->kind == Z51_N_NAME && !e->checked && !e->to && !z51_lookup(r, e->name) &&
           !z51_find_define(r, e->name, strlen(e->name), r->unit, e->line);
}

static bool enum_value(Z51 *r, Z51Node *e, int type)
{
    Z51TypeInfo *t = z51_ty(r, type);
    z51_layout(r, type);
    for (int i = 0; i < t->nvals; i++) {
        if (!strcmp(t->vals[i].name, e->name)) {
            make_num(r, e, t->vals[i].value, type);
            return true;
        }
    }
    z51_err_at(r, e->line, e->col, "%s has no value %s", t->name, e->name);
    return false;
}

/* checks e where a want is expected: bare enum values, array literals, then the conversion */
/* D-8: { i => value } gives element i the value the compiler computes for it: an N_ARRAY of those
 * values (computed). The count is the array type's. ({ v }, every element v, is an N_ARRAY whose a
 * is v: z51_check_to) */
static bool check_rule(Z51 *r, Z51Node *e, int want, const char *what)
{
    e->checked = true;
    if (want < 0) {
        z51_err_at(r, e->line, e->col,
                   "{ } makes an array: it needs an array's type (var a: byte[16] = { 0 })");
        return false;
    }
    if (z51_kind_of(r, want) != Z51_TY_ARRAY) {
        z51_err_at(r, e->line, e->col, "{ } makes an array, where %s is expected",
                   z51_atn(r, want));
        return false;
    }
    z51_layout(r, want);
    Z51TypeInfo *a = z51_ty(r, want);
    Z51Node *value = e->a;
    Z51Sym *i_ = z51_alloc(r, sizeof *i_);
    i_->kind = Z51_S_CONST, i_->name = e->names[0], i_->state = 2, i_->type = Z51_T_INT,
    i_->unit = r->unit;
    if (r->nscope >= Z51_MAX_SCOPE) {
        return false;
    }
    Z51Node **items = z51_alloc(r, sizeof(Z51Node *) * (size_t)a->n);
    r->scope[r->nscope++] = i_;
    bool ok = true;
    for (int i = 0; i < a->n && ok; i++) {
        i_->value = i;
        Z51Node *v = copy_tree(r, value);
        ok = z51_check_to(r, v, a->elem, what) && z51_coerce(r, v, a->elem, what);
        if (ok && v->kind != Z51_N_NUM && !v->constant) {
            z51_err_at(r, v->line, v->col, "{ %s => ... }'s value is one the compiler computes",
                       e->names[0]);
            ok = false;
        }
        items[i] = v;
    }
    r->nscope--;
    if (!ok) {
        return false;
    }
    e->names = NULL, e->args = items, e->nargs = a->n, e->type = want, e->constant = true,
    e->computed = true, e->a = e->b = NULL;
    return true;
}

/* T[] = value: the count is the value's (a list's, a string's, another array's) */
static bool open_count(Z51 *r, Z51Node *e, int want)
{
    Z51TypeInfo *a = z51_ty(r, want);
    int n = -1;
    if (e->kind == Z51_N_ARRAY && (e->a || e->names)) {
        z51_err_at(r, e->line, e->col,
                   "{ } takes the count of the array's type: write it (byte[16] = { ... })");
        a->n = 1; /* (told) */
        z51_layout(r, want);
        return false;
    }
    if (e->kind == Z51_N_ARRAY) {
        n = e->nargs;
    } else if (e->kind == Z51_N_STR) {
        z51_string_bytes(r, e);
        n = e->nbytes;
    } else if (z51_check_expr(r, e) && z51_kind_of(r, e->type) == Z51_TY_ARRAY) {
        n = z51_ty(r, e->type)->n;
    }
    if (n < 1 || n > 65535) {
        z51_err_at(
            r, e->line, e->col,
            n == 0 ? "an array of 0 elements"
                   : "[] takes the count of its first value: a list [...], a string or an array");
        a->n = 1; /* (told) */
        z51_layout(r, want);
        return false;
    }
    a->n = n;
    z51_layout(r, want);
    return true;
}

bool z51_check_to(Z51 *r, Z51Node *e, int want, const char *what)
{
    if (want >= 0 && z51_kind_of(r, want) == Z51_TY_ARRAY && z51_ty(r, want)->n == Z51_OPEN_COUNT &&
        !open_count(r, e, want)) {
        return false;
    }
    if (want >= 0 && z51_kind_of(r, want) == Z51_TY_ENUM && unknown_name(r, e)) {
        return enum_value(r, e, want);
    }
    if (e->kind == Z51_N_ARRAY && e->names && !e->checked) {
        return check_rule(r, e, want, what);
    }
    if (e->kind == Z51_N_ARRAY && !e->checked) {
        e->checked = true;
        if (want < 0 || z51_kind_of(r, want) != Z51_TY_ARRAY) {
            const char *form = e->a ? "{ }" : "[ ]";
            if (want < 0) {
                z51_err_at(r, e->line, e->col,
                           "%s makes an array: it needs an array's type (var a: byte[4] = ...)",
                           form);
            } else {
                z51_err_at(r, e->line, e->col, "%s makes an array, where %s is expected", form,
                           z51_atn(r, want));
            }
            return false;
        }
        z51_layout(r, want);
        Z51TypeInfo *a = z51_ty(r, want);
        e->type = want;
        bool ok = true, all = true;
        if (e->a) { /* { value } */
            if (!z51_check_to(r, e->a, a->elem, what) || !z51_coerce(r, e->a, a->elem, what)) {
                return false;
            }
            all = z51_init_ok(r, e->a);
        } else {
            if (e->nargs > a->n) {
                z51_err_at(r, e->line, e->col, "%d values for %d elements", e->nargs, a->n);
                ok = false;
            } else if (e->nargs < a->n) { /* D-9: a global's rest is 0; in code only the values */
                e->short_list = true;
                z51_diag_at(r, Z51_D_SHORT_LIST, e->line, e->col,
                            "%d values for %d elements: the rest %s", e->nargs, a->n,
                            r->cur ? "is not written" : "is 0");
            }
            for (int i = 0; i < e->nargs; i++) {
                Z51Node *x = e->args[i];
                if (!z51_check_to(r, x, a->elem, what) || !z51_coerce(r, x, a->elem, what)) {
                    ok = false;
                } else if (!z51_init_ok(r, x)) {
                    all = false;
                }
            }
        }
        e->constant = all;
        return ok;
    }
    if (e->kind == Z51_N_LIT && e->to < 0 && want >= 0) { /* { x: 1 }: the type the context's */
        int k = z51_kind_of(r, want);
        if (k != Z51_TY_STRUCT && k != Z51_TY_BITS) {
            z51_err_at(r, e->line, e->col, "{ field: value } is a struct's, where %s is expected",
                       z51_atn(r, want));
            return false;
        }
        e->to = want;
    }
    if (e->kind == Z51_N_STR && want >= 0 && z51_kind_of(r, want) == Z51_TY_ARRAY &&
        z51_ty(r, want)->elem == Z51_T_BYTE && !e->checked) {
        if (!z51_check_expr(r, e)) {
            return false;
        }
        if (e->nbytes > z51_ty(r, want)->n) {
            z51_err_at(r, e->line, e->col, "%d characters for %d bytes", e->nbytes,
                       z51_ty(r, want)->n);
            return false;
        }
        e->type = want; /* the rest filled with 0 */
        return true;
    }
    return z51_check_expr(r, e);
}

void z51_add_call(Z51Fn *from, Z51Fn *to)
{
    if (!from) {
        return;
    }
    for (int i = 0; i < from->ncalls; i++) {
        if (from->calls[i] == to) {
            return;
        }
    }
    from->calls = z51_grow(from->calls, &from->capcalls, from->ncalls + 1, sizeof *from->calls);
    from->calls[from->ncalls++] = to;
}

void z51_add_asm_call(Z51Fn *from, Z51Fn *to)
{
    if (!from) {
        return;
    }
    for (int i = 0; i < from->nasm_calls; i++) {
        if (from->asm_calls[i] == to) {
            return;
        }
    }
    from->asm_calls = z51_grow(from->asm_calls, &from->capasm_calls, from->nasm_calls + 1,
                               sizeof *from->asm_calls);
    from->asm_calls[from->nasm_calls++] = to;
}

/* what is in a bank is there only while that bank is paged in: code in the same bank names it */
bool z51_bank_visible(Z51 *r, const Z51Sym *s, int line, int col)
{
    int b = z51_sym_bank(s);
    if (b < 0 || b == r->ctx_bank) {
        return true;
    }
    z51_err_at(
        r, line, col,
        "%s is in bank %d: only what is in bank %d can name it (a function there can copy it out)",
        s->name, b, b);
    return false;
}

bool z51_far_call(const Z51 *r, const Z51Fn *f, int from)
{
    int to = z51_fn_bank(f);
    return (to >= 0 && to != from) ||
           (to < 0 && from >= 0 && !f->is_inline && z51_banks_apart(r));
}

/* a call into another bank pages the caller's out: no address of the caller's bank may go along
 * (with far pointers every bank is there, the pointer has its bank: D-142) */
void z51_far_args(Z51 *r, Z51Node *e, const Z51Fn *f, bool addr)
{
    if (!e || r->far_ptrs) {
        return;
    }
    if (e->kind == Z51_N_NAME && addr && e->sym && z51_sym_bank(e->sym) >= 0) {
        z51_err_at(r, e->line, e->col,
                   "%s is in bank %d, which the call to %s (in bank %d) pages out", e->sym->name,
                   z51_sym_bank(e->sym), f->s->name, z51_fn_bank(f));
    }
    bool a = addr || e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY || e->kind == Z51_N_STR;
    z51_far_args(r, e->a, f, a);
    z51_far_args(r, e->b, f, a);
    for (int i = 0; i < e->nargs; i++) {
        z51_far_args(r, e->args[i], f, a);
    }
}

static bool check_name(Z51 *r, Z51Node *e)
{
    if (e->to) {
        return enum_value(r, e, e->to);
    }
    Z51Sym *s = z51_lookup(r, e->name);
    if (!s && !strcmp(e->name, "pi") && !z51_find_define(r, "pi", 2, r->unit, e->line)) {
        make_real(e, 3.14159265358979323846);
        return true;
    }
    if (!s) {
        Z51Define *d = z51_find_define(r, e->name, strlen(e->name), r->unit, e->line);
        if (d) {
            if (!d->has_value) {
                z51_err_at(r, e->line, e->col, "%s is defined without a number", e->name);
                return false;
            }
            make_num(r, e, d->value, Z51_T_INT);
            return true;
        }
        for (int i = 0; i < r->nsyms; i++) {
            if (!strcmp(r->syms[i]->name, e->name) && r->syms[i]->priv) {
                z51_err_at(r, e->line, e->col, "%s is private to its file", e->name);
                return false;
            }
        }
        z51_err_at(r, e->line, e->col, "%s is not defined", e->name);
        return false;
    }
    if (s->kind == Z51_S_CONST) {
        bool ok;
        int32_t v = z51_const_value(r, s, &ok);
        if (!ok) {
            return false;
        }
        if (z51_is_agg(r, s->type)) { /* constant data: a read-only place */
            if (!z51_bank_visible(r, s, e->line, e->col)) {
                return false;
            }
            e->sym = s, e->type = s->type;
            s->used = true;
            return true;
        }
        make_num(r, e, v, s->type);
        return true;
    }
    if (s->kind == Z51_S_FN) { /* its address: a *(fn(...)) */
        Z51Fn *f = s->f;
        Z51Field ps[Z51_MAX_PARAMS];
        for (int i = 0; i < f->nparams; i++) {
            ps[i] =
                (Z51Field){ NULL, f->params[i].type, 0, 0, f->params[i].line, f->params[i].col };
        }
        f->sig_type = z51_fn_type(r, ps, f->nparams, f->rtype);
        if (!f->addressed) {
            f->addr_unit = r->unit, f->addr_line = e->line, f->addr_col = e->col;
        }
        f->addressed = true;
        z51_add_call(r->cur, f); /* (in it, at least: its frame after the caller's) */
        Z51Node *n = z51_copy_node(r, e);
        n->sym = s, n->type = Z51_T_WORD, n->checked = true;
        memset(e, 0, sizeof *e);
        e->kind = Z51_N_ADDR, e->a = n, e->line = n->line, e->col = n->col, e->checked = true;
        e->type = z51_ptr_to(r, f->sig_type);
        return true;
    }
    if (!z51_bank_visible(r, s, e->line, e->col)) {
        return false;
    }
    e->sym = s, e->type = s->type;
    s->used = true;
    if (s->imm) {
        e->kind = Z51_N_IMM; /* read from the instruction that uses it (D-071) */
    }
    return true;
}

/* the type both sides of an arithmetic operator take */
static int unify(Z51 *r, Z51Node *e)
{
    Z51Node *a = e->a, *b = e->b;
    int ta = a->type, tb = b->type;
    bool ka = ta == Z51_T_INT || ta == Z51_T_REAL,
         kb = tb == Z51_T_INT || tb == Z51_T_REAL; /* constants without a type */
    if (ka && kb) {
        return ta == Z51_T_REAL || tb == Z51_T_REAL ? Z51_T_REAL : Z51_T_INT;
    }
    if (ka && z51_is_number(tb)) {
        return z51_coerce(r, a, tb, NULL) ? tb : -1;
    }
    if (kb && z51_is_number(ta)) {
        return z51_coerce(r, b, ta, NULL) ? ta : -1;
    }
    if (ta == tb && z51_is_number(ta)) {
        return ta;
    }
    int w = wider(ta, tb);
    if (w >= 0) {
        widen_to(r, ta == w ? b : a, w, true);
        return w;
    }
    if (z51_is_number(ta) && z51_is_number(tb)) {
        z51_err_at(r, e->line, e->col, "%s and %s together: convert one ((%s)x, (%s)x)",
                   z51_atn(r, ta), z51_atn(r, tb), z51_tn(r, ta), z51_tn(r, tb));
        return -1;
    }
    Z51Node *x = z51_is_number(ta) || ka ? b : a;
    z51_err_at(r, x->line, x->col, "%s cannot be used in arithmetic%s", z51_atn(r, x->type),
               z51_kind_of(r, x->type) == Z51_TY_ENUM || z51_kind_of(r, x->type) == Z51_TY_BITS
                   ? " ((byte)x makes it a number)"
                   : "");
    return -1;
}

/* p + n: n times the size of what p points to */
static void scale(Z51 *r, Z51Node *n, int size)
{
    if (n->type != Z51_T_WORD) {
        if (n->kind == Z51_N_NUM) {
            n->type = Z51_T_WORD, n->value &= 0xFFFF;
        } else {
            widen(r, n, false);
        }
    }
    if (size == 1) {
        return;
    }
    if (n->kind == Z51_N_NUM) {
        n->value = (n->value * size) & 0xFFFF;
        return;
    }
    Z51Node *c = z51_copy_node(r, n);
    Z51Node *k = z51_alloc(r, sizeof *k);
    k->kind = Z51_N_NUM, k->type = Z51_T_WORD, k->value = size, k->checked = true,
    k->line = n->line, k->col = n->col;
    memset(n, 0, sizeof *n);
    n->kind = Z51_N_BIN, n->op = '*', n->a = c, n->b = k, n->type = Z51_T_WORD, n->checked = true,
    n->line = c->line, n->col = c->col;
}

/* x read as a word, without changing x (it may also be the place an assignment writes) */
static Z51Node *as_word(Z51 *r, Z51Node *x)
{
    Z51Node *c = z51_alloc(r, sizeof *c);
    c->kind = Z51_N_CAST, c->a = x, c->type = Z51_T_WORD, c->checked = true, c->line = x->line,
    c->col = x->col;
    return c;
}

static bool check_pointer_arith(Z51 *r, Z51Node *e)
{
    Z51Node *a = e->a, *b = e->b;
    bool pa = z51_is_ptr(r, a->type), pb = z51_is_ptr(r, b->type);
    if (z51_is_fnptr(r, a->type) || z51_is_fnptr(r, b->type)) {
        z51_err_at(r, e->line, e->col,
                   "a pointer to a function is called or compared, nothing else");
        return false;
    }
    if (e->op == '-' && pa && pb) { /* a count of elements */
        if (!z51_same_type(r, a->type, b->type)) {
            z51_err_at(r, e->line, e->col, "%s - %s", z51_tn(r, a->type), z51_tn(r, b->type));
            return false;
        }
        int size = z51_size_of(r, z51_ty(r, a->type)->elem);
        Z51Node *d = z51_copy_node(r, e);
        d->type = Z51_T_WORD;
        d->a = as_word(r, a), d->b = as_word(r, b); /* the same code as words */
        if (size > 1) {
            Z51Node *k = z51_alloc(r, sizeof *k);
            k->kind = Z51_N_NUM, k->type = Z51_T_WORD, k->value = size, k->checked = true;
            e->kind = Z51_N_BIN, e->op = '/', e->a = d, e->b = k;
        } else {
            *e = *d;
        }
        e->type = Z51_T_WORD, e->checked = true;
        return true;
    }
    if ((e->op != '+' && e->op != '-') || (pb && e->op == '-')) {
        z51_err_at(r, e->line, e->col, "a pointer only moves with + and -");
        return false;
    }
    Z51Node *p = pa ? a : b, *n = pa ? b : a;
    if (p->type == Z51_T_NULL) {
        z51_err_at(r, e->line, e->col, "null does not move");
        return false;
    }
    if (n->type != Z51_T_BYTE && n->type != Z51_T_WORD && n->type != Z51_T_INT) {
        z51_err_at(r, n->line, n->col, "a pointer moves by a number, not %s", z51_atn(r, n->type));
        return false;
    }
    if (n->type == Z51_T_INT && !z51_coerce(r, n, Z51_T_WORD, NULL)) {
        return false;
    }
    int ptype = p->type;
    scale(r, n, z51_size_of(r, z51_ty(r, ptype)->elem));
    if (pa) {
        e->a = as_word(r, p); /* the same code as words; the result is the pointer */
    } else {
        e->b = as_word(r, p);
    }
    e->type = ptype;
    return true;
}

/* e (both sides numbers the compiler knows) made a number of type t: signed types by their
 * sign, fix and sfix as 8.8 (a product shifted back, a quotient shifted first), real numbers
 * as such */
static bool fold_binary(Z51 *r, Z51Node *e, int t)
{
    Z51Node *a = e->a, *b = e->b;
    int op = e->op;
    if (a->type == Z51_T_REAL || b->type == Z51_T_REAL) {
        double x = num_value(a), y = num_value(b), v = 0;
        switch (op) {
        case '+': v = x + y; break;
        case '-': v = x - y; break;
        case '*': v = x * y; break;
        case '/':
            if (y == 0) {
                z51_err_at(r, e->line, e->col, "division by zero");
                return false;
            }
            v = x / y;
            break;
        case Z51_OP_EQ: make_num(r, e, x == y, Z51_T_BOOL); return true;
        case Z51_OP_NE: make_num(r, e, x != y, Z51_T_BOOL); return true;
        case '<': make_num(r, e, x < y, Z51_T_BOOL); return true;
        case Z51_OP_LE: make_num(r, e, x <= y, Z51_T_BOOL); return true;
        case '>': make_num(r, e, x > y, Z51_T_BOOL); return true;
        case Z51_OP_GE: make_num(r, e, x >= y, Z51_T_BOOL); return true;
        default:
            z51_err_at(r, e->line, e->col, "this operator is not for real numbers");
            return false;
        }
        make_real(e, v);
        return true;
    }
    int64_t x = z51_signed_value(a->value, a->type), y = z51_signed_value(b->value, b->type), v = 0;
    bool fx = z51_is_fixed(t) && !e->value; /* fix * fix (not fix * a whole number) */
    if (fx && (op == '*' || op == '/') && y) {   /* toward 0, as the Z80 routine */
        v = op == '*' ? x * y / 256 : x * 256 / y;
    } else if (!z51_int_op(op, x, y, &v)) {
        z51_err_at(r, e->line, e->col, "division by zero");
        return false;
    }
    make_num(r, e, (int32_t)v, t);
    return true;
}

bool z51_int_op(int op, int64_t x, int64_t y, int64_t *v)
{
    switch (op) {
    case '+': *v = x + y; break;
    case '-': *v = x - y; break;
    case '*': *v = x * y; break;
    case '/':
    case '%':
        if (!y) {
            return false;
        }
        *v = op == '%' ? x % y : x / y;
        break;
    case '&': *v = x & y; break;
    case '|': *v = x | y; break;
    case '^': *v = x ^ y; break;
    case Z51_OP_SHL: *v = y >= 32 ? 0 : x << y; break;
    case Z51_OP_SHR: *v = y >= 32 ? (x < 0 ? -1 : 0) : x >> y; break;
    case Z51_OP_EQ: *v = x == y; break;
    case Z51_OP_NE: *v = x != y; break;
    case '<': *v = x < y; break;
    case Z51_OP_LE: *v = x <= y; break;
    case '>': *v = x > y; break;
    case Z51_OP_GE: *v = x >= y; break;
    case Z51_OP_ANDAND: *v = x && y; break;
    case Z51_OP_OROR: *v = x || y; break;
    default: *v = 0; break;
    }
    return true;
}

/* !x, -x, ~x of a number made a number */
static void fold_unary(Z51 *r, Z51Node *e)
{
    const Z51Node *a = e->a;
    if (e->op == '!') {
        make_num(r, e, !a->value, Z51_T_BOOL);
    } else if (a->type == Z51_T_REAL) {
        make_real(e, -a->real);
    } else {
        int32_t v = e->op == '-' ? -z51_signed_value(a->value, a->type) : ~a->value;
        make_num(r, e, v, a->type);
    }
}

/* e, checked, made a number when what it is made of is one (an inline fn's constant arguments
 * put in its body: z51_inline_body); whether it is one now. Real numbers, pointers and what
 * would be an error are left as they are */
bool z51_fold_known(Z51 *r, Z51Node *e)
{
    Z51Node *a = e->a, *b = e->b;
    if (e->kind == Z51_N_NUM) {
        return e->type != Z51_T_REAL;
    }
    if (!a || a->kind != Z51_N_NUM || a->type == Z51_T_REAL || z51_is_ptr(r, e->type)) {
        return false;
    }
    switch (e->kind) {
    case Z51_N_BIN:
        if (!b || b->kind != Z51_N_NUM || b->type == Z51_T_REAL || z51_is_ptr(r, a->type) ||
            ((e->op == '/' || e->op == '%') && !b->value)) {
            return false;
        }
        return fold_binary(r, e, e->type);
    case Z51_N_UN:   fold_unary(r, e); return true;
    case Z51_N_WIDEN: {
        int to = e->type;
        *e = *a;
        widen_to(r, e, to, false);
        return true;
    }
    case Z51_N_CAST: make_num(r, e, a->value, e->type); return true;
    default:         return false;
    }
}

static bool check_binary(Z51 *r, Z51Node *e)
{
    Z51Node *a = e->a, *b = e->b;
    int op = e->op;
    /* a bare enum value on one side takes the other's enum */
    if (z51_is_compare(op) && unknown_name(r, a)) {
        if (!z51_check_expr(r, b) || !z51_check_to(r, a, b->type, NULL)) {
            return false;
        }
    } else if (!z51_check_expr(r, a) || !z51_check_to(r, b, a->type, NULL)) {
        return false;
    }
    e->value = 0;
    if (op == Z51_OP_ANDAND || op == Z51_OP_OROR) {
        if (!z51_coerce(r, a, Z51_T_BOOL, NULL) || !z51_coerce(r, b, Z51_T_BOOL, NULL)) {
            return false;
        }
        e->type = Z51_T_BOOL;
        return a->kind == Z51_N_NUM && b->kind == Z51_N_NUM ? fold_binary(r, e, Z51_T_BOOL) : true;
    }
    if (z51_is_compare(op)) {
        int ta = a->type, tb = b->type;
        if (ta == Z51_T_BOOL || tb == Z51_T_BOOL) {
            if (op != Z51_OP_EQ && op != Z51_OP_NE) {
                z51_err_at(r, e->line, e->col, "bools are only compared with == and !=");
                return false;
            }
            if (!z51_coerce(r, a, Z51_T_BOOL, NULL) || !z51_coerce(r, b, Z51_T_BOOL, NULL)) {
                return false;
            }
        } else if (z51_is_ptr(r, ta) || z51_is_ptr(r, tb)) {
            if (ta == Z51_T_NULL && tb != Z51_T_NULL) {
                z51_coerce(r, a, tb, NULL);
            } else if (tb == Z51_T_NULL && ta != Z51_T_NULL) {
                z51_coerce(r, b, ta, NULL);
            } else if (!z51_same_type(r, ta, tb)) {
                z51_err_at(r, e->line, e->col, "comparing %s with %s", z51_atn(r, ta),
                           z51_atn(r, tb));
                return false;
            }
        } else if (z51_kind_of(r, ta) == Z51_TY_ENUM || z51_kind_of(r, tb) == Z51_TY_ENUM ||
                   z51_kind_of(r, ta) == Z51_TY_BITS || z51_kind_of(r, tb) == Z51_TY_BITS) {
            if (!z51_same_type(r, ta, tb)) {
                z51_err_at(r, e->line, e->col, "comparing %s with %s", z51_atn(r, ta),
                           z51_atn(r, tb));
                return false;
            }
            if (z51_kind_of(r, ta) == Z51_TY_BITS && op != Z51_OP_EQ && op != Z51_OP_NE) {
                z51_err_at(r, e->line, e->col, "bits are only compared with == and !=");
                return false;
            }
        } else if (z51_is_agg(r, ta) || z51_is_agg(r, tb)) {
            z51_err_at(r, e->line, e->col,
                       "arrays and structs are not compared: compare their parts");
            return false;
        } else if (unify(r, e) < 0) {
            return false;
        }
        e->type = Z51_T_BOOL;
        return a->kind == Z51_N_NUM && b->kind == Z51_N_NUM ? fold_binary(r, e, Z51_T_BOOL) : true;
    }
    if ((op == '+' || op == '-') && (z51_is_ptr(r, a->type) || z51_is_ptr(r, b->type))) {
        return check_pointer_arith(r, e);
    }
    if (op == Z51_OP_SHL || op == Z51_OP_SHR) {
        if (!z51_is_number(a->type) && a->type != Z51_T_INT) {
            z51_err_at(r, a->line, a->col, "%s cannot be shifted", z51_atn(r, a->type));
            return false;
        }
        if (z51_word_like(r, b->type)) {
            z51_err_at(r, b->line, b->col, "a shift's count is a byte");
            return false;
        }
        if (!z51_coerce(r, b, Z51_T_BYTE, "a shift's count")) {
            return false;
        }
        if (a->kind == Z51_N_NUM && b->kind == Z51_N_NUM) {
            return fold_binary(r, e, a->type);
        }
        if (a->type == Z51_T_INT &&
            !z51_coerce(r, a, a->value >= -128 && a->value <= 255 ? Z51_T_BYTE : Z51_T_WORD,
                        NULL)) {
            return false;
        }
        e->type = a->type;
        return true;
    }
    /* fix * n, fix / n with n a whole number: the 8.8 bits times (or divided by) n */
    if ((op == '*' || op == '/' || op == '%') && (z51_is_fixed(a->type) || z51_is_fixed(b->type))) {
        if (op == '%') {
            z51_err_at(r, e->line, e->col, "%% is for whole numbers");
            return false;
        }
        Z51Node *f = z51_is_fixed(a->type) ? a : b, *n = f == a ? b : a;
        if ((z51_is_integer(n->type) || n->type == Z51_T_INT) && (op == '*' || n == b)) {
            if (n->type == Z51_T_INT) {
                if (n->value < -32768 || n->value > 65535) {
                    z51_err_at(r, n->line, n->col, "%d does not fit in a word", (int)n->value);
                    return false;
                }
                n->type = n->value < 0 ? Z51_T_SWORD : Z51_T_WORD, n->value &= 0xFFFF;
            } else if (z51_byte_like(r, n->type)) {
                widen(r, n, false);
            }
            e->type = f->type;
            e->value = 1; /* by a whole number */
            if (op == '/' && n->kind == Z51_N_NUM && !n->value) {
                z51_err_at(r, n->line, n->col, "division by zero");
                return false;
            }
            return a->kind == Z51_N_NUM && b->kind == Z51_N_NUM ? fold_binary(r, e, e->type) : true;
        }
    }
    int t = unify(r, e);
    if (t < 0) {
        return false;
    }
    if (t == Z51_T_REAL && op != '+' && op != '-' && op != '*' && op != '/') {
        z51_err_at(r, e->line, e->col, "this operator is not for real numbers");
        return false;
    }
    if (z51_is_fixed(t) && (op == '&' || op == '|' || op == '^')) {
        z51_err_at(r, e->line, e->col, "%c is for whole numbers", op);
        return false;
    }
    e->type = t;
    if (a->kind == Z51_N_NUM && b->kind == Z51_N_NUM) {
        return fold_binary(r, e, t);
    }
    if ((op == '/' || op == '%') && b->kind == Z51_N_NUM && !b->value) {
        z51_err_at(r, b->line, b->col, "division by zero");
        return false;
    }
    return true;
}

static const struct {
    const char *name;
    int id, nargs, result;
    int args[3];
} builtins[] = {
    { "byte", Z51_B_BYTE, 1, Z51_T_BYTE, { 0 } },
    { "word", Z51_B_WORD, 1, Z51_T_WORD, { 0 } },
    { "hi", Z51_B_HI, 1, Z51_T_BYTE, { Z51_T_WORD } },
    { "lo", Z51_B_LO, 1, Z51_T_BYTE, { Z51_T_WORD } },
    { "peek", Z51_B_PEEK, 1, Z51_T_BYTE, { Z51_T_WORD } },
    { "peekw", Z51_B_PEEKW, 1, Z51_T_WORD, { Z51_T_WORD } },
    { "poke", Z51_B_POKE, 2, Z51_T_VOID, { Z51_T_WORD, Z51_T_BYTE } },
    { "pokew", Z51_B_POKEW, 2, Z51_T_VOID, { Z51_T_WORD, Z51_T_WORD } },
    { "in", Z51_B_IN, 1, Z51_T_BYTE, { Z51_T_WORD } },
    { "out", Z51_B_OUT, 2, Z51_T_VOID, { Z51_T_WORD, Z51_T_BYTE } },
    { "halt", Z51_B_HALT, 0, Z51_T_VOID, { 0 } },
    { "di", Z51_B_DI, 0, Z51_T_VOID, { 0 } },
    { "ei", Z51_B_EI, 0, Z51_T_VOID, { 0 } },
    { "rol", Z51_B_ROL, 1, Z51_T_BYTE, { Z51_T_BYTE } },
    { "ror", Z51_B_ROR, 1, Z51_T_BYTE, { Z51_T_BYTE } },
    { "swap", Z51_B_SWAP, 1, Z51_T_BYTE, { Z51_T_BYTE } },
    { "copy", Z51_B_COPY, 3, Z51_T_VOID, { Z51_T_WORD, Z51_T_WORD, Z51_T_WORD } },
    { "fill", Z51_B_FILL, 3, Z51_T_VOID, { Z51_T_WORD, Z51_T_BYTE, Z51_T_WORD } },
    { "clear", Z51_B_CLEAR, 2, Z51_T_VOID, { 0 } },
    { "len", Z51_B_LEN, 1, Z51_T_WORD, { 0 } },
    { "sizeof", Z51_B_SIZEOF, 1, Z51_T_INT, { 0 } },
    { "offset", Z51_B_OFFSET, 2, Z51_T_INT, { 0 } },
    { "sbyte", Z51_B_SBYTE, 1, Z51_T_SBYTE, { 0 } },
    { "sword", Z51_B_SWORD, 1, Z51_T_SWORD, { 0 } },
    { "fix", Z51_B_FIX, 1, Z51_T_FIX, { 0 } },
    { "sfix", Z51_B_SFIX, 1, Z51_T_SFIX, { 0 } },
    { "int", Z51_B_INT, 1, Z51_T_BYTE, { 0 } },
    { "frac", Z51_B_FRAC, 1, Z51_T_BYTE, { 0 } },
};

/* byte(x), sword(x), fix(x)...: a number made another; a constant computed (a real one rounded).
 * The same size keeps the bits (word(f): a fix's 8.8 bits; byte(w): a word's low byte,
 * sbyte(b)...); a byte or an sbyte made a fix is its integer part; a fix made a byte is int(f) or
 * frac(f) */
static bool convert(Z51 *r, Z51Node *e, Z51Node *x, int to)
{
    int from = x->type;
    bool ok = z51_is_number(from) || from == Z51_T_INT || from == Z51_T_REAL ||
              (from == Z51_T_BOOL && (to == Z51_T_BYTE || to == Z51_T_WORD)) ||
              z51_kind_of(r, from) == Z51_TY_ENUM || z51_kind_of(r, from) == Z51_TY_BITS ||
              (z51_is_ptr(r, from) && to == Z51_T_WORD);
    if (z51_size_of(r, to) == 1 && z51_is_fixed(from)) {
        z51_err_at(r, e->line, e->col,
                   "(%s) of %s: int(f) is its integer part, frac(f) its fraction", z51_tn(r, to),
                   z51_atn(r, from));
        return false;
    }
    if ((z51_kind_of(r, from) == Z51_TY_ENUM || z51_kind_of(r, from) == Z51_TY_BITS) &&
        z51_is_fixed(to)) {
        ok = false;
    }
    if (!ok) {
        z51_err_at(r, e->line, e->col, "%s does not become %s", z51_atn(r, from), z51_atn(r, to));
        return false;
    }
    if (x->kind == Z51_N_NUM) {
        if (from == Z51_T_REAL) {
            if (z51_is_fixed(to)) {
                return make_num(r, e, round_real(x->real * 256), to), true;
            }
            return make_num(r, e, round_real(x->real), to), true;
        }
        int32_t v = z51_signed_value(x->value, from);
        if (!z51_is_fixed(from) && z51_is_fixed(to) && z51_size_of(r, from) != 2) {
            v *= 256; /* a byte: the integer part */
        }
        make_num(r, e, v, to);
        return true;
    }
    if (from == Z51_T_BOOL) {
        return e->type = to, true; /* (built-in code: 0 / 1) */
    }
    e->type = to;
    if (z51_size_of(r, from) == z51_size_of(r, to) ||
        (z51_is_far(r, from) && to == Z51_T_WORD)) { /* the same bits (a far pointer's address) */
        Z51Node *c = z51_copy_node(r, x); /* (x keeps its type: an operation is done as its own) */
        int line = e->line, col = e->col;
        memset(e, 0, sizeof *e);
        e->kind = Z51_N_CAST, e->a = c, e->type = to, e->to = to, e->checked = true, e->line = line,
        e->col = col;
        return true;
    }
    if (!z51_is_fixed(from) && !z51_is_fixed(to) && z51_size_of(r, from) == 1 &&
        z51_size_of(r, to) == 2) { /* widened */
        *e = *x;
        widen_to(r, e, to, false);
        return true;
    }
    return true; /* the rest in the code: gen_convert */
}

/* an address for a built-in: a word, a pointer or an array */
static bool address_arg(Z51 *r, Z51Node *x, const char *what)
{
    if (z51_is_ptr(r, x->type)) {
        x->type = Z51_T_WORD;
        return true;
    }
    if (z51_kind_of(r, x->type) == Z51_TY_ARRAY) {
        if (!z51_is_place(r, x)) {
            z51_err_at(r, x->line, x->col, "this array has no address");
            return false;
        }
        wrap_node(r, x, Z51_N_DECAY, Z51_T_WORD);
        return true;
    }
    return z51_coerce(r, x, Z51_T_WORD, what);
}

/* What copy(a, b) copies of x: an array or a struct, or what a pointer points to when it is one;
 * -1 when it is neither */
static int copied_type(Z51 *r, const Z51Node *x)
{
    if (z51_is_agg(r, x->type)) {
        return x->type;
    }
    if (x->type != Z51_T_NULL && z51_is_ptr(r, x->type) &&
        z51_is_agg(r, z51_ty(r, x->type)->elem)) {
        return z51_ty(r, x->type)->elem;
    }
    return -1;
}

/* copy(a, b): b's array or struct into a's (or through pointers to them), the size their type's;
 * made copy(&a, &b, sizeof) */
static bool check_copy_sized(Z51 *r, Z51Node *e)
{
    int t[2];
    for (int k = 0; k < 2; k++) {
        Z51Node *x = e->args[k];
        if (!z51_check_expr(r, x)) {
            return false;
        }
        t[k] = copied_type(r, x);
        if (t[k] < 0) {
            z51_err_at(r, x->line, x->col, "copy(a, b) copies an array or a struct (or through "
                       "pointers to them); else copy(a, b, count)");
            return false;
        }
        if (z51_is_agg(r, x->type) && !z51_is_place(r, x)) {
            z51_err_at(r, x->line, x->col, "this %s has no address",
                       z51_kind_of(r, x->type) == Z51_TY_STRUCT ? "struct" : "array");
            return false;
        }
    }
    if (!z51_same_type(r, t[0], t[1])) {
        z51_err_at(r, e->line, e->col, "copy(a, b) of a %s and a %s: copy(a, b, count)",
                   z51_tn(r, t[0]), z51_tn(r, t[1]));
        return false;
    }
    Z51Node *args[3];
    for (int k = 0; k < 2; k++) {
        Z51Node *x = args[k] = e->args[k];
        if (z51_is_agg(r, x->type)) {
            wrap_node(r, x, z51_kind_of(r, x->type) == Z51_TY_ARRAY ? Z51_N_DECAY : Z51_N_ADDR,
                      Z51_T_WORD);
        } else {
            x->type = Z51_T_WORD;
        }
    }
    args[2] = z51_num(r, z51_size_of(r, t[0]), Z51_T_WORD);
    e->args = z51_node_list(r, args, 3), e->nargs = 3;
    e->builtin = Z51_B_COPY, e->type = Z51_T_VOID;
    return true;
}

/* whether in() and out() are there, by Z51Cpu */
static const bool PORTS[] = { true, false, false, false };
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(PORTS) == Z51_CPU_COUNT, ports_by_cpu);

static bool check_builtin(Z51 *r, Z51Node *e, int id)
{
    int bi = 0;
    while (builtins[bi].id != id) {
        bi++;
    }
    if ((id == Z51_B_IN || id == Z51_B_OUT) && !PORTS[r->profile->cpu]) {
        z51_err_at(r, e->line, e->col, "%s(): %s has no ports (its hardware is in the memory)",
                   builtins[bi].name, r->profile->name);
        return false;
    }
    if (id == Z51_B_SIZEOF) {
        int t = e->to;
        if (t < 0) {
            if (!z51_check_expr(r, e->args[0])) {
                return false;
            }
            t = e->args[0]->type;
        }
        z51_layout(r, t);
        if (t == Z51_T_INT || t == Z51_T_VOID) {
            z51_err_at(r, e->line, e->col, "sizeof of %s", z51_atn(r, t));
            return false;
        }
        make_num(r, e, z51_size_of(r, t), Z51_T_INT);
        return true;
    }
    if (id == Z51_B_OFFSET) {
        z51_layout(r, e->to);
        Z51TypeInfo *t = z51_ty(r, e->to);
        for (int i = 0; t->kind == Z51_TY_STRUCT && i < t->nfields; i++) {
            if (!strcmp(t->fields[i].name, e->names[0])) {
                make_num(r, e, t->fields[i].off, Z51_T_INT);
                return true;
            }
        }
        z51_err_at(r, e->line, e->col,
                   t->kind == Z51_TY_STRUCT ? "%s has no field %s" : "offset() is for structs",
                   t->name, e->names[0]);
        return false;
    }
    if (id == Z51_B_WORD &&
        e->nargs == 2) { /* word(h, l): a word made of two bytes, high and low */
        for (int k = 0; k < 2; k++) {
            if (!z51_check_to(r, e->args[k], Z51_T_BYTE,
                              k ? "word()'s low byte" : "word()'s high byte") ||
                !z51_coerce(r, e->args[k], Z51_T_BYTE,
                            k ? "word()'s low byte" : "word()'s high byte")) {
                return false;
            }
        }
        if (e->args[0]->kind == Z51_N_NUM && e->args[1]->kind == Z51_N_NUM) {
            make_num(r, e, (e->args[0]->value & 0xFF) << 8 | (e->args[1]->value & 0xFF),
                     Z51_T_WORD);
            return true;
        }
        e->builtin = Z51_B_WORD2, e->type = Z51_T_WORD;
        return true;
    }
    if (id == Z51_B_PEEK || id == Z51_B_PEEKW || id == Z51_B_POKE || id == Z51_B_POKEW) {
        static const char *const NEW[] = { "mem[a]", "memw[a]", "mem[a] = v", "memw[a] = v" };
        z51_err_at(r, e->line, e->col, "%s(...) is %s", e->name,
                   NEW[id == Z51_B_PEEK    ? 0
                       : id == Z51_B_PEEKW ? 1
                       : id == Z51_B_POKE  ? 2
                                           : 3]);
        return false;
    }
    if ((id == Z51_B_BYTE || id == Z51_B_WORD || id == Z51_B_SBYTE || id == Z51_B_SWORD ||
         id == Z51_B_FIX || id == Z51_B_SFIX) &&
        !e->cast) {
        z51_err_at(r, e->line, e->col, "a conversion is a cast: %s",
                   z51_cast_text(r, e->name, e->nargs == 1 ? e->args[0] : NULL));
        return false;
    }
    if (id == Z51_B_COPY && e->nargs == 2) {
        return check_copy_sized(r, e);
    }
    if (e->nargs != builtins[bi].nargs) {
        z51_err_at(r, e->line, e->col, "%s takes %d value%s, not %d", e->name, builtins[bi].nargs,
                   builtins[bi].nargs == 1 ? "" : "s", e->nargs);
        return false;
    }
    e->builtin = id;
    e->type = builtins[bi].result;
    for (int k = 0; k < e->nargs; k++) {
        Z51Node *x = e->args[k];
        if (id == Z51_B_CLEAR && k == 1) {
            continue; /* checked against the array's elements below */
        }
        if (!z51_check_expr(r, x)) {
            return false;
        }
        int want = builtins[bi].args[k];
        if (want == Z51_T_WORD && (k == 0 || id == Z51_B_COPY || (id == Z51_B_FILL && k == 2))) {
            bool addr = k == 0 || (id == Z51_B_COPY && k < 2);
            if (addr ? !address_arg(r, x, e->name) : !z51_coerce(r, x, Z51_T_WORD, e->name)) {
                return false;
            }
        } else if (want && !z51_coerce(r, x, want, e->name)) {
            return false;
        }
    }
    Z51Node *x = e->nargs ? e->args[0] : NULL;
    switch (id) {
    case Z51_B_EI:
        if (r->profile->family == Z51_ZX81_FAMILY) {
            z51_err_at(r, e->line, e->col,
                       "ei(): on the ZX81 the interrupt is the ROM's display's alone (the "
                       "interrupt fn runs once a frame without it)");
            return false;
        }
        break;
    case Z51_B_LEN:
        if (z51_kind_of(r, x->type) != Z51_TY_ARRAY) {
            z51_err_at(r, x->line, x->col, "len() is for arrays");
            return false;
        }
        make_num(r, e, z51_ty(r, x->type)->n, Z51_T_INT);
        return true;
    case Z51_B_BYTE:
    case Z51_B_WORD:
    case Z51_B_SBYTE:
    case Z51_B_SWORD:
    case Z51_B_FIX:
    case Z51_B_SFIX:
        if (x->type == Z51_T_VOID || z51_is_agg(r, x->type)) {
            return z51_coerce(r, x, e->type, e->name);
        }
        if (x->type == Z51_T_BOOL && id == Z51_B_WORD) {
            z51_err_at(r, x->line, x->col, "(word) of a bool: (byte)b is 0 or 1");
            return false;
        }
        return convert(r, e, x, e->type);
    case Z51_B_INT:
    case Z51_B_FRAC:
        if (!z51_is_fixed(x->type) && x->type != Z51_T_REAL) {
            z51_err_at(r, x->line, x->col, "%s() is for a fix or an sfix", e->name);
            return false;
        }
        if (x->type == Z51_T_REAL) {
            z51_coerce(r, x, x->real < 0 ? Z51_T_SFIX : Z51_T_FIX, NULL);
        }
        if (id == Z51_B_INT && x->type == Z51_T_SFIX) {
            e->type = Z51_T_SBYTE;
        }
        if (x->kind == Z51_N_NUM) {
            make_num(r, e,
                     id == Z51_B_INT ? z51_signed_value(x->value, x->type) >> 8 : x->value & 0xFF,
                     e->type);
        }
        break;
    case Z51_B_HI:
    case Z51_B_LO:
        if (x->kind == Z51_N_NUM) {
            make_num(r, e, id == Z51_B_HI ? x->value >> 8 : x->value, Z51_T_BYTE);
        }
        break;
    case Z51_B_CLEAR:
        if (z51_kind_of(r, x->type) != Z51_TY_ARRAY || !z51_is_place(r, x) ||
            (x->sym && x->sym->readonly)) {
            z51_err_at(r, x->line, x->col, "clear() fills an array");
            return false;
        }
        if (!z51_check_to(r, e->args[1], z51_ty(r, x->type)->elem, "clear()") ||
            !z51_coerce(r, e->args[1], z51_ty(r, x->type)->elem, "clear()")) {
            return false;
        }
        break;
    }
    return true;
}

/* min / max of values known only at run time: of the wider type of the two (a number without a
 * type takes the other's), the smaller or the larger, signed ones as such */
static bool check_minmax(Z51 *r, Z51Node *e, int builtin)
{
    int t = -1;
    for (int i = 0; i < 2; i++) {
        Z51Node *x = e->args[i];
        if (x->kind == Z51_N_NUM && (x->type == Z51_T_INT || x->type == Z51_T_REAL)) {
            continue;
        }
        if (!z51_is_number(x->type)) {
            z51_err_at(r, x->line, x->col, "%s() takes numbers, not %s", e->name,
                       z51_atn(r, x->type));
            return false;
        }
        if (t < 0 || wider(t, x->type) == x->type) {
            t = x->type;
        }
    }
    char what[16];
    snprintf(what, sizeof what, "%s()", e->name);
    for (int i = 0; i < 2; i++) {
        if (!z51_coerce(r, e->args[i], t, what)) {
            return false;
        }
    }
    e->builtin = builtin;
    e->type = t;
    return true;
}

/* sin, cos, sqrt and abs of a value known only at run time: the types each takes and what it gives
 * (abs: a signed number's size without its sign, so abs(-128) is 128; sin and cos: radians) */
static const struct {
    const char *name;
    int from, to, builtin;
} RUN_TIME_FNS[] = {
    { "abs", Z51_T_SBYTE, Z51_T_BYTE, Z51_B_ABS },  { "abs", Z51_T_SWORD, Z51_T_WORD, Z51_B_ABS },
    { "abs", Z51_T_SFIX, Z51_T_FIX, Z51_B_ABS },    { "sin", Z51_T_SFIX, Z51_T_SFIX, Z51_B_SIN },
    { "cos", Z51_T_SFIX, Z51_T_SFIX, Z51_B_COS },   { "sqrt", Z51_T_FIX, Z51_T_FIX, Z51_B_SQRT },
};

static bool check_run_time_fn(Z51 *r, Z51Node *e)
{
    Z51Node *x = e->args[0];
    char takes[64] = "";
    for (size_t i = 0; i < sizeof RUN_TIME_FNS / sizeof *RUN_TIME_FNS; i++) {
        if (strcmp(RUN_TIME_FNS[i].name, e->name)) {
            continue;
        }
        if (x->type == RUN_TIME_FNS[i].from) {
            e->builtin = RUN_TIME_FNS[i].builtin;
            e->type = RUN_TIME_FNS[i].to;
            return true;
        }
        size_t k = strlen(takes);
        snprintf(takes + k, sizeof takes - k, "%s%s", k ? ", " : "",
                 z51_atn(r, RUN_TIME_FNS[i].from));
    }
    z51_err_at(r, x->line, x->col, "%s() at run time takes %s, not %s", e->name, takes,
               z51_atn(r, x->type));
    return false;
}

/* sin, cos, sqrt, abs, min, max: computed by the compiler when it knows the values (real numbers
 * exist only there), else at run time. Each: its values, what the compiler computes (NaN: out of
 * its domain), whether whole numbers give a whole number, min's and max's at run time. */
static double fold_sin(const double *v)
{
    return sin(v[0]);
}

static double fold_cos(const double *v)
{
    return cos(v[0]);
}

static double fold_sqrt(const double *v)
{
    return v[0] < 0 ? NAN : sqrt(v[0]);
}

static double fold_abs(const double *v)
{
    return fabs(v[0]);
}

static double fold_min(const double *v)
{
    return v[0] < v[1] ? v[0] : v[1];
}

static double fold_max(const double *v)
{
    return v[0] > v[1] ? v[0] : v[1];
}


static const struct RealFn {
    const char *name;
    int nargs;
    double (*fold)(const double *v);
    bool whole;   /* whole numbers in, a whole number out */
    int minmax;   /* min's and max's builtin at run time (0: the others, RUN_TIME_FNS) */
} REAL_FNS[] = {
    { "sin", 1, fold_sin, false, 0 },          { "cos", 1, fold_cos, false, 0 },
    { "sqrt", 1, fold_sqrt, false, 0 },        { "abs", 1, fold_abs, true, 0 },
    { "min", 2, fold_min, true, Z51_B_MIN },   { "max", 2, fold_max, true, Z51_B_MAX },
};

static bool check_real_fn(Z51 *r, Z51Node *e, const struct RealFn *fn)
{
    if (e->nargs != fn->nargs) {
        z51_err_at(r, e->line, e->col, "%s takes %d value%s", e->name, fn->nargs,
                   fn->nargs == 1 ? "" : "s");
        return false;
    }
    bool whole = fn->whole, known = true;
    double v[2];
    for (int i = 0; i < e->nargs; i++) {
        if (!z51_check_expr(r, e->args[i])) {
            return false;
        }
        Z51Node *x = e->args[i];
        known &= x->kind == Z51_N_NUM &&
                 (z51_is_number(x->type) || x->type == Z51_T_INT || x->type == Z51_T_REAL);
    }
    if (!known) {
        return fn->minmax ? check_minmax(r, e, fn->minmax) : check_run_time_fn(r, e);
    }
    for (int i = 0; i < e->nargs; i++) {
        v[i] = num_value(e->args[i]);
        whole &= e->args[i]->type == Z51_T_INT;
    }
    double out = fn->fold(v);
    if (isnan(out)) {
        z51_err_at(r, e->line, e->col, "%s of %g", e->name, v[0]);
        return false;
    }
    if (whole) {
        make_num(r, e, (int32_t)out, Z51_T_INT);
    } else {
        make_real(e, out);
    }
    return true;
}

/* a signature's function: its parameters and result where the default convention puts them (all in
 * registers: a function reached through a pointer has no known place for the rest) */
Z51Fn *z51_sig_fn(Z51 *r, int sig, int line, int col)
{
    Z51TypeInfo *x = z51_ty(r, sig);
    if (x->sig) {
        return x->sig;
    }
    Z51Fn *f = z51_alloc(r, sizeof *f);
    Z51Sym *s = z51_alloc(r, sizeof *s);
    s->kind = Z51_S_FN, s->name = z51_strf(r, "*%s", z51_tn(r, sig)),
    s->label = z51_strf(r, "@sig%d", sig), s->f = f;
    s->unit = r->unit, s->line = x->line, s->col = x->col;
    f->s = s, f->unit = r->unit, f->is_sig = true, f->sig_type = sig;
    for (int i = 0; i < x->nfields; i++) {
        Z51Param *p = &f->params[f->nparams++];
        memset(p, 0, sizeof *p);
        p->name = z51_strf(r, "@%d", i), p->type = x->fields[i].type, p->reg = Z51_R_NONE;
    }
    f->rtype = x->elem;
    z51_place_params(r, f);
    for (int i = 0; i < f->nparams; i++) {
        if (!f->params[i].reg) {
            z51_err_at(r, line, col,
                       "%s: a function reached through a pointer takes what fits in registers "
                       "(%s)",
                       z51_tn(r, sig),
                       r->far_ptrs ? "bytes in A X Y, a word in AX, a far pointer in AXY"
                       : z51_m6(r) ? "bytes in A X Y, a word in AX"
                                   : "bytes in A B C D E, words in HL DE BC");
            break;
        }
    }
    x->sig = f;
    r->fns = z51_grow(r->fns, &r->capfns, r->nfns + 1, sizeof *r->fns);
    r->fns[r->nfns++] = f;
    return f;
}

/* a call through a *(fn(...)): to its signature's function (which has no code: the pointer's goes
 * in the CALL) */
static bool check_icall(Z51 *r, Z51Node *e)
{
    if (!z51_check_expr(r, e->a)) {
        return false;
    }
    if (!z51_is_fnptr(r, e->a->type)) {
        z51_err_at(r, e->line, e->col, "%s is called, but it is %s",
                   e->a->kind == Z51_N_NAME ? e->a->name : "this", z51_atn(r, e->a->type));
        return false;
    }
    Z51Fn *f = z51_sig_fn(r, z51_ty(r, e->a->type)->elem, e->line, e->col);
    if (!f) {
        return false;
    }
    if (e->nargs != f->nparams) {
        z51_err_at(r, e->line, e->col, "%s takes %d value%s, not %d", z51_tn(r, e->a->type),
                   f->nparams, f->nparams == 1 ? "" : "s", e->nargs);
        return false;
    }
    bool ok = true;
    for (int i = 0; i < e->nargs; i++) {
        char what[160];
        snprintf(what, sizeof what, "its value %d", i + 1);
        if (!z51_check_to(r, e->args[i], f->params[i].type, what) ||
            !z51_coerce(r, e->args[i], f->params[i].type, what)) {
            ok = false;
        }
    }
    e->sym = f->s, e->type = f->rtype;
    if (!f->no_code) { /* (a call to it is none) */
        z51_add_call(r->cur, f);
    }
    return ok;
}

static bool check_call(Z51 *r, Z51Node *e)
{
    if (e->a) {
        return check_icall(r, e);
    }
    Z51Sym *s = z51_lookup(r, e->name);
    if (s && s->kind != Z51_S_FN && z51_is_fnptr(r, s->type)) { /* p(x): through the pointer p */
        Z51Node *n = z51_new_node(r, Z51_N_NAME, &(Z51Token){ 0 });
        n->name = e->name, n->line = e->line, n->col = e->col;
        e->a = n;
        return check_icall(r, e);
    }
    for (size_t i = 0; !s && i < CORE_ARRAY_COUNT(REAL_FNS); i++) {
        if (!strcmp(e->name, REAL_FNS[i].name)) {
            return check_real_fn(r, e, &REAL_FNS[i]);
        }
    }
    if (!s) {
        for (size_t i = 0; i < sizeof builtins / sizeof *builtins; i++) {
            if (!strcmp(builtins[i].name, e->name)) {
                return check_builtin(r, e, builtins[i].id);
            }
        }
        z51_err_at(r, e->line, e->col, "%s is not defined", e->name);
        return false;
    }
    if (s->kind != Z51_S_FN) {
        z51_err_at(r, e->line, e->col, "%s is not a function", e->name);
        return false;
    }
    Z51Fn *f = s->f;
    int least = f->nparams;
    while (least > 0 && f->params[least - 1].def) {
        least--;
    }
    if (e->nargs < least || e->nargs > f->nparams) {
        if (least == f->nparams) {
            z51_err_at(r, e->line, e->col, "%s takes %d value%s, not %d", e->name, f->nparams,
                       f->nparams == 1 ? "" : "s", e->nargs);
        } else {
            z51_err_at(r, e->line, e->col, "%s takes %d to %d values, not %d", e->name, least,
                       f->nparams, e->nargs);
        }
        return false;
    }
    if (e->nargs < f->nparams) { /* the rest: their values (= ...) */
        Z51Node **args = z51_alloc(r, sizeof(Z51Node *) * (size_t)f->nparams);
        if (e->nargs) {
            memcpy(args, e->args, sizeof(Z51Node *) * (size_t)e->nargs);
        }
        for (int i = e->nargs; i < f->nparams; i++) {
            Z51Node *n = z51_new_node(r, Z51_N_NUM, &(Z51Token){ 0 });
            n->line = e->line, n->col = e->col;
            n->value = f->params[i].def->value, n->type = f->params[i].def->type;
            args[i] = n;
        }
        e->args = args, e->nargs = f->nparams;
    }
    bool ok = true;
    for (int i = 0; i < e->nargs; i++) {
        char what[160];
        snprintf(what, sizeof what, "%s's %s", e->name, f->params[i].name);
        if (!z51_check_to(r, e->args[i], f->params[i].type, what) ||
            !z51_coerce(r, e->args[i], f->params[i].type, what)) {
            ok = false;
        }
    }
    e->sym = s, e->type = f->rtype;
    if (!f->no_code) { /* (a call to it is none) */
        z51_add_call(r->cur, f);
    }
    if (f->is_inline && r->cur) {
        Z51Fn *c = r->cur;
        c->inl_calls = z51_grow(c->inl_calls, &c->capinl_calls, c->ninl_calls + 1,
                                sizeof *c->inl_calls);
        c->inl_calls[c->ninl_calls++] = e;
    }
    for (int i = 0; ok && i < e->nargs; i++) { /* every call the same number: in the code */
        Z51Param *p = &f->params[i];
        bool known = e->args[i]->kind == Z51_N_NUM && e->args[i]->type != Z51_T_REAL;
        if (p->imm) {
            p->imm_same =
                known && (!p->imm_seen || (p->imm_same && e->args[i]->value == p->imm_value));
            p->imm_value = known ? e->args[i]->value : 0;
            p->imm_seen = true;
        }
    }
    if (z51_far_call(r, f, r->ctx_bank)) {
        f->far |= z51_fn_bank(f) >= 0;
        for (int i = 0; i < e->nargs; i++) {
            z51_far_args(r, e->args[i], f, false);
        }
    }
    return ok;
}

/* Name { field: value }: a struct's, or a bits' (a number) */
static bool check_literal(Z51 *r, Z51Node *e)
{
    int type = e->to;
    if (type < 0) {
        z51_err_at(r, e->line, e->col,
                   "{ field: value } needs its type here: write it (Enemy { x: 1 })");
        return false;
    }
    z51_layout(r, type);
    Z51TypeInfo *t = z51_ty(r, type);
    e->type = type;
    bool ok = true, all = true;
    const Z51Field *fs[64];
    for (int i = 0; i < e->nargs; i++) {
        fs[i] = NULL;
        for (int k = 0; k < t->nfields; k++) {
            if (!strcmp(t->fields[k].name, e->names[i])) {
                fs[i] = &t->fields[k];
            }
        }
        for (int k = 0; k < i; k++) {
            if (!strcmp(e->names[k], e->names[i])) {
                z51_err_at(r, e->args[i]->line, e->args[i]->col, "%s given twice", e->names[i]);
                ok = false;
            }
        }
        if (!fs[i]) {
            z51_err_at(r, e->args[i]->line, e->args[i]->col, "%s has no field %s", t->name,
                       e->names[i]);
            ok = false;
            continue;
        }
        char what[120];
        snprintf(what, sizeof what, "%s.%s", t->name, e->names[i]);
        if (!z51_check_to(r, e->args[i], fs[i]->type, what) ||
            !z51_coerce(r, e->args[i], fs[i]->type, what)) {
            ok = false;
        } else if (!z51_init_ok(r, e->args[i])) {
            all = false;
        }
    }
    if (!ok) {
        return false;
    }
    if (t->kind == Z51_TY_STRUCT) {
        e->constant = all;
        return true;
    }
    /* bits: the fields shifted into one number; computed ones ORed in at run time */
    int32_t v = 0;
    int base = t->size == 2 ? Z51_T_WORD : Z51_T_BYTE;
    Z51Node *acc = NULL;
    for (int i = 0; i < e->nargs; i++) {
        const Z51Field *f = fs[i];
        int32_t mask = (int32_t)((1u << f->width) - 1);
        Z51Node *x = e->args[i];
        if (x->kind == Z51_N_NUM) {
            if (x->value & ~mask && f->width > 1) {
                z51_err_at(r, x->line, x->col, "%d does not fit in %d bits", (int)x->value,
                           f->width);
            }
            v |= (x->value & mask) << f->off;
            continue;
        }
        /* ((x & mask) << off) */
        if (x->type == Z51_T_BOOL) { /* its 0 or 1 as a byte; the bool itself (a comparison) kept */
            wrap_node(r, x, Z51_N_CAST, Z51_T_BYTE)->to = Z51_T_BYTE;
        }
        if (base == Z51_T_WORD && x->type == Z51_T_BYTE) {
            widen(r, x, false);
        }
        Z51Node *m = z51_alloc(r, sizeof *m);
        m->kind = Z51_N_NUM, m->type = base, m->value = mask, m->checked = true;
        Z51Node *and_ = z51_alloc(r, sizeof *and_);
        and_->kind = Z51_N_BIN, and_->op = '&', and_->a = x, and_->b = m, and_->type = base,
        and_->checked = true;
        Z51Node *sh = and_;
        if (f->off) {
            Z51Node *k = z51_alloc(r, sizeof *k);
            k->kind = Z51_N_NUM, k->type = Z51_T_BYTE, k->value = f->off, k->checked = true;
            sh = z51_alloc(r, sizeof *sh);
            sh->kind = Z51_N_BIN, sh->op = Z51_OP_SHL, sh->a = and_, sh->b = k, sh->type = base,
            sh->checked = true;
        }
        if (!acc) {
            acc = sh;
        } else {
            Z51Node *o = z51_alloc(r, sizeof *o);
            o->kind = Z51_N_BIN, o->op = '|', o->a = acc, o->b = sh, o->type = base,
            o->checked = true;
            acc = o;
        }
    }
    if (!acc) {
        make_num(r, e, v, type);
        return true;
    }
    if (v) {
        Z51Node *k = z51_alloc(r, sizeof *k);
        k->kind = Z51_N_NUM, k->type = base, k->value = v, k->checked = true;
        Z51Node *o = z51_alloc(r, sizeof *o);
        o->kind = Z51_N_BIN, o->op = '|', o->a = acc, o->b = k, o->type = base, o->checked = true;
        acc = o;
    }
    int line = e->line, col = e->col;
    memset(e, 0, sizeof *e);
    e->kind = Z51_N_CAST, e->to = type, e->type = type, e->a = acc, e->checked = true,
    e->line = line, e->col = col;
    return true;
}

static bool check_cast(Z51 *r, Z51Node *e)
{
    if (!z51_check_expr(r, e->a)) {
        return false;
    }
    Z51Node *x = e->a;
    int to = e->to, k = z51_kind_of(r, to), have = x->type;
    bool ok = false;
    if (k == Z51_TY_ENUM) {
        ok = have == Z51_T_BYTE || have == Z51_T_INT || z51_same_type(r, have, to);
    } else if (k == Z51_TY_BITS) {
        ok = have == Z51_T_BYTE || have == Z51_T_INT || z51_same_type(r, have, to) ||
             (z51_ty(r, to)->size == 2 && have == Z51_T_WORD);
    } else if (k == Z51_TY_PTR) {
        ok = have == Z51_T_WORD || have == Z51_T_INT || z51_is_ptr(r, have);
    }
    if (!ok) {
        z51_err_at(r, e->line, e->col, "%s does not become %s", z51_atn(r, have), z51_atn(r, to));
        return false;
    }
    if (have == Z51_T_INT) {
        int32_t hi = z51_size_of(r, to) == 1 ? 255 : 65535;
        if (x->value < 0 || x->value > hi) {
            z51_err_at(r, x->line, x->col, "%d does not fit in %s", (int)x->value, z51_atn(r, to));
            return false;
        }
    }
    if (x->kind == Z51_N_NUM) {
        make_num(r, e, x->value, to);
        return true;
    }
    if (z51_size_of(r, to) == 2 && z51_byte_like(r, have)) {
        widen(r, x, false);
    }
    e->type = to;
    return true;
}

/* x in [...]'s items in order, those that touch or overlap made one range: [3, 4, 5, 6] is 3..6,
 * one compare */
static int by_low(const void *a, const void *b)
{
    const int32_t *x = a, *y = b;
    return (x[0] > y[0]) - (x[0] < y[0]);
}

static void in_merge(Z51 *r, Z51Node *e)
{
    int32_t(*it)[2] = core_alloc(sizeof *it * (size_t)e->nargs);
    for (int i = 0; i < e->nargs; i++) {
        it[i][0] = e->args[i]->value, it[i][1] = e->his[i] ? e->his[i]->value : it[i][0];
    }
    qsort(it, (size_t)e->nargs, sizeof *it, by_low);
    int n = 0;
    for (int i = 0; i < e->nargs; i++) {
        if (n && it[i][0] <= it[n - 1][1] + 1) {
            if (it[i][1] > it[n - 1][1]) {
                it[n - 1][1] = it[i][1];
            }
        } else {
            it[n][0] = it[i][0], it[n][1] = it[i][1], n++;
        }
    }
    int t = e->a->type;
    for (int i = 0; i < n; i++) {
        e->args[i] = z51_num(r, it[i][0], t);
        e->his[i] = it[i][1] != it[i][0] ? z51_num(r, it[i][1], t) : NULL;
    }
    e->nargs = n;
    core_free(it);
}

bool z51_check_expr(Z51 *r, Z51Node *e)
{
    if (e->checked) {
        return true;
    }
    e->checked = true;
    switch (e->kind) {
    case Z51_N_NUM: return true;
    case Z51_N_NAME: return check_name(r, e);
    case Z51_N_CALL: return check_call(r, e);
    case Z51_N_WIDEN:
    case Z51_N_DECAY:
    case Z51_N_IMM: return true;
    case Z51_N_BIN: return check_binary(r, e);
    case Z51_N_CAST: return check_cast(r, e);
    case Z51_N_LIT: return check_literal(r, e);
    case Z51_N_ARRAY: e->checked = false; return z51_check_to(r, e, -1, NULL);
    case Z51_N_STR:
        if (!z51_string_bytes(r, e)) {
            return false;
        }
        e->type = z51_array_of(r, Z51_T_BYTE, e->nbytes);
        return true;
    case Z51_N_SLICE:
        z51_err_at(r, e->line, e->col, "a slice p[a..<b] goes only after for ... in");
        return false;
    case Z51_N_IN: { /* D-17: a when's case as a condition */
        if (!z51_check_expr(r, e->a) || !z51_case_type_ok(r, e->a, "in")) {
            return false;
        }
        bool ok = true;
        for (int i = 0; i < e->nargs; i++) {
            ok = z51_check_case_item(r, e->args[i], e->his[i], e->a->type) && ok;
        }
        e->type = Z51_T_BOOL;
        if (ok) {
            in_merge(r, e);
        }
        return ok;
    }
    case Z51_N_UN: {
        if (!z51_check_expr(r, e->a)) {
            return false;
        }
        Z51Node *a = e->a;
        if (e->op == '!') {
            if (!z51_coerce(r, a, Z51_T_BOOL, NULL)) {
                return false;
            }
            e->type = Z51_T_BOOL;
            if (a->kind == Z51_N_NUM) {
                fold_unary(r, e);
            }
            return true;
        }
        bool num = z51_is_number(a->type) || a->type == Z51_T_INT || a->type == Z51_T_REAL;
        if (!num || (e->op == '~' && (z51_is_fixed(a->type) || a->type == Z51_T_REAL))) {
            z51_err_at(r, e->line, e->col, "%c on %s", e->op, z51_atn(r, a->type));
            return false;
        }
        e->type = a->type;
        if (a->kind == Z51_N_NUM) {
            fold_unary(r, e);
        }
        return true;
    }
    case Z51_N_INDEX: {
        if (!z51_check_expr(r, e->a) || !z51_check_expr(r, e->b)) {
            return false;
        }
        Z51Node *a = e->a, *i = e->b;
        int k = z51_kind_of(r, a->type);
        if (k == Z51_TY_ARRAY) {
            if (!z51_is_place(r, a)) {
                z51_err_at(r, a->line, a->col, "this array has no address to index");
                return false;
            }
            e->type = z51_ty(r, a->type)->elem;
        } else if (k == Z51_TY_PTR && !z51_is_fnptr(r, a->type)) {
            e->type = z51_ty(r, a->type)->elem;
        } else {
            z51_err_at(r, e->line, e->col, "%s is not indexed", z51_atn(r, a->type));
            return false;
        }
        if (i->type == Z51_T_INT) {
            if (i->value < 0 || i->value > 0xFFFF) {
                z51_err_at(r, i->line, i->col, "index %d", (int)i->value);
                return false;
            }
            i->type = i->value <= 255 ? Z51_T_BYTE : Z51_T_WORD;
        }
        if (i->type != Z51_T_BYTE && i->type != Z51_T_WORD) {
            z51_err_at(r, i->line, i->col, "an index is a byte or a word, not %s",
                       z51_atn(r, i->type));
            return false;
        }
        if (k == Z51_TY_ARRAY && i->kind == Z51_N_NUM && i->value >= z51_ty(r, a->type)->n) {
            z51_err_at(r, i->line, i->col, "index %d of an array of %d", (int)i->value,
                       z51_ty(r, a->type)->n);
            return false;
        }
        return true;
    }
    case Z51_N_FIELD: {
        if (!z51_check_expr(r, e->a)) {
            return false;
        }
        bool to_struct = z51_kind_of(r, e->a->type) == Z51_TY_PTR &&
                         z51_kind_of(r, z51_ty(r, e->a->type)->elem) == Z51_TY_STRUCT;
        if (e->arrow != to_struct) { /* B-3: a pointer is seen where it is used */
            z51_err_at(r, e->line, e->col,
                       e->arrow ? "-> takes a pointer to a struct, not %s: a field is s.f"
                                : "%s: a field through a pointer is p->f",
                       z51_atn(r, e->a->type));
            return false;
        }
        if (to_struct) {
            Z51Node *p = z51_copy_node(r, e->a); /* p->field: through the pointer */
            Z51Node *d = e->a;
            memset(d, 0, sizeof *d);
            d->kind = Z51_N_DEREF, d->a = p, d->type = z51_ty(r, p->type)->elem, d->checked = true,
            d->line = p->line, d->col = p->col;
        }
        Z51TypeInfo *t = z51_ty(r, e->a->type);
        if (t->kind != Z51_TY_STRUCT && t->kind != Z51_TY_BITS) {
            z51_err_at(r, e->line, e->col, "%s has no fields", z51_atn(r, e->a->type));
            return false;
        }
        z51_layout(r, e->a->type);
        for (int i = 0; i < t->nfields; i++) {
            if (!strcmp(t->fields[i].name, e->name)) {
                e->f = &t->fields[i];
                e->type = e->f->type;
                return true;
            }
        }
        z51_err_at(r, e->line, e->col, "%s has no field %s", t->name, e->name);
        return false;
    }
    case Z51_N_DEREF:
        if (!z51_check_expr(r, e->a)) {
            return false;
        }
        if (z51_kind_of(r, e->a->type) != Z51_TY_PTR || z51_is_fnptr(r, e->a->type)) {
            z51_err_at(r, e->line, e->col,
                       z51_is_fnptr(r, e->a->type)
                           ? "a pointer to a function is called: p(...), not *p"
                           : "* on %s, not a pointer",
                       z51_atn(r, e->a->type));
            return false;
        }
        e->type = z51_ty(r, e->a->type)->elem;
        return true;
    case Z51_N_ADDR:
        if (!z51_check_expr(r, e->a)) {
            return false;
        }
        if (!z51_is_place(r, e->a) || e->a->kind == Z51_N_STR) {
            z51_err_at(r, e->line, e->col,
                       e->a->kind == Z51_N_IMM      ? "an imm parameter is in the code: no address"
                       : z51_is_bitfield(r, e->a) ? "a bits field has no address"
                                                  : "& takes a variable's address");
            return false;
        }
        if (e->a->kind == Z51_N_NAME && e->a->sym) {
            e->a->sym->addressed = true;
        }
        e->type = z51_ptr_to(r, e->a->type);
        return true;
    }
    return false;
}

int32_t z51_const_value(Z51 *r, Z51Sym *s, bool *ok)
{
    *ok = true;
    if (s->state == 2) {
        return s->value;
    }
    if (s->state == 1) {
        int saved = r->unit;
        r->unit = s->unit;
        z51_err_at(r, s->line, s->col, "%s is defined by itself", s->name);
        r->unit = saved;
        *ok = false;
        return 0;
    }
    s->state = 1;
    Z51Fn *saved = r->cur;
    int nscope = r->nscope, unit_ = r->unit;
    r->cur = NULL, r->nscope = 0, r->unit = s->unit; /* a constant sees its file's globals only */
    if (s->typed) {
        z51_layout(r, s->type);
    }
    bool good = z51_check_to(r, s->e, s->typed ? s->type : -1, s->name);
    if (good && s->typed) {
        good = z51_coerce(r, s->e, s->type, s->name);
    }
    if (good && !s->typed) {
        s->type = s->e->type;
    }
    if (good && z51_is_agg(r, s->type)) { /* constant data */
        if (s->e->kind != Z51_N_STR && !s->e->constant) {
            z51_err_at(r, s->e->line, s->e->col, "%s needs values the compiler knows", s->name);
            good = false;
        }
        s->readonly = true;
        s->label = z51_global_label(r, s);
    } else if (good && s->e->kind != Z51_N_NUM) {
        z51_err_at(r, s->e->line, s->e->col, "%s needs a value the compiler can compute", s->name);
        good = false;
    }
    r->cur = saved, r->nscope = nscope, r->unit = unit_;
    s->state = 2;
    if (!good) {
        *ok = false;
        s->value = 0;
        if (s->type == Z51_T_INT || s->type < 0) {
            s->type = Z51_T_BYTE;
        }
        return 0;
    }
    s->value = s->e->kind == Z51_N_NUM ? s->e->value : 0;
    return s->value;
}
