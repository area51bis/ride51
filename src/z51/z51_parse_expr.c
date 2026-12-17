/*
 * z51/z51_parse_expr.c - The parser: types and expressions.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

int z51_resolve_alias(Z51 *r, Z51TypeName *t)
{
    if (!t->alias || t->type >= 0) {
        return t->type < 0 ? Z51_T_BYTE : t->type;
    }
    if (t->resolving) {
        z51_err_at(r, t->line, t->col, "%s is defined by itself", t->name);
        t->type = Z51_T_BYTE;
        return t->type;
    }
    t->resolving = true;
    Z51LexState saved = r->lx;
    Z51Token tok = r->tok;
    int unit_saved = r->unit;
    z51_start_lexer(r, t->unit);
    r->lx.pos = t->pos, r->lx.line = t->pos_line;
    z51_next(r);
    int ty_ = z51_parse_type(r);
    r->lx = saved, r->tok = tok, r->unit = unit_saved;
    if (ty_ >= 0 && z51_kind_of(r, ty_) == Z51_TY_ARRAY && z51_ty(r, ty_)->n == Z51_OPEN_COUNT) {
        z51_err_at(r, t->line, t->col,
                   "%s needs its count: [] is only for a variable or a constant with a first value",
                   t->name);
        z51_ty(r, ty_)->n = 1;
    }
    t->type = ty_ < 0 ? Z51_T_BYTE : ty_;
    t->resolving = false;
    return t->type;
}

/* a type name here: the type; -1 when the token is not one */
int z51_named_type(Z51 *r, const Z51Token *t)
{
    if (t->kind != Z51_TK_ID) {
        return -1;
    }
    Z51TypeName *tn_ = z51_find_typename(r, t->s, (size_t)t->n);
    if (!tn_) {
        return -1;
    }
    return tn_->alias ? z51_resolve_alias(r, tn_) : tn_->type;
}

static bool starts_type(Z51 *r, const Z51Token *t)
{
    return z51_is_word(t, "byte") || z51_is_word(t, "word") || z51_is_word(t, "bool") ||
           z51_is_word(t, "sbyte") || z51_is_word(t, "sword") || z51_is_word(t, "fix") ||
           z51_is_word(t, "sfix") || z51_is_op(t, '*') || z51_named_type(r, t) >= 0;
}

static int parse_type_base(Z51 *r);

/* a type: a base (byte, a name, *T, (T)) and its arrays' counts after it, C's way: byte[768],
 * byte[24][32] (24 rows of 32), *byte[8] (8 pointers to bytes), *(byte[8]) (a pointer to 8 bytes)
 */
int z51_parse_type(Z51 *r)
{
    int base = parse_type_base(r);
    if (base < 0) {
        return -1;
    }
    Z51Node *counts[8];
    Z51Token at[8];
    int nc = 0;
    while (z51_is_op(&r->tok, '[')) {
        Z51Token bt = r->tok;
        z51_next(r);
        Z51Node *n = NULL;
        if (z51_accept(r, ']')) { /* []: the count of its first value */
            if (nc) {
                z51_err_at(r, bt.line, bt.col, "only the first count can be left out (byte[][8])");
                return -1;
            }
        } else {
            n = z51_expr(r);
            if (!n || !z51_expect(r, ']')) {
                return -1;
            }
        }
        if (nc == 8) {
            z51_err_at(r, bt.line, bt.col, "an array of more than 8 dimensions");
            return -1;
        }
        counts[nc] = n, at[nc++] = bt;
    }
    for (int i = nc - 1; i >= 0; i--) { /* the last count is the innermost */
        int a = z51_new_type(r, Z51_TY_ARRAY);
        z51_ty(r, a)->elem = base, z51_ty(r, a)->n = counts[i] ? -1 : Z51_OPEN_COUNT;
        z51_ty(r, a)->count = counts[i]; /* computed in the check */
        z51_ty(r, a)->line = at[i].line, z51_ty(r, a)->col = at[i].col;
        base = a;
    }
    return base;
}

/* fn(byte, word): bool, a function's signature (its type, what a pointer to a function points to;
 * written in parentheses, D-2) */
static int parse_fn_type(Z51 *r)
{
    z51_next(r);
    if (!z51_expect(r, '(')) {
        return -1;
    }
    Z51Field ps[Z51_MAX_PARAMS];
    int np = 0;
    if (!z51_is_op(&r->tok, ')')) {
        do {
            Z51Token pt = r->tok;
            int pty = z51_parse_type(r);
            if (pty < 0) {
                return -1;
            }
            if (np == Z51_MAX_PARAMS) {
                z51_err_at(r, pt.line, pt.col, "more than %d parameters", Z51_MAX_PARAMS);
                return -1;
            }
            ps[np++] = (Z51Field){ NULL, pty, 0, 0, pt.line, pt.col };
        } while (z51_accept(r, ','));
    }
    if (!z51_expect(r, ')')) {
        return -1;
    }
    int res = Z51_T_VOID;
    if (z51_accept(r, ':') && (res = parse_type_base(r)) < 0) {
        return -1;
    }
    return z51_fn_type(r, ps, np, res);
}

static int parse_type_base(Z51 *r)
{
    Z51Token t = r->tok;
    if (z51_is_word(&t, "byte")) {
        return z51_next(r), Z51_T_BYTE;
    }
    if (z51_is_word(&t, "word")) {
        return z51_next(r), Z51_T_WORD;
    }
    if (z51_is_word(&t, "bool")) {
        return z51_next(r), Z51_T_BOOL;
    }
    if (z51_is_word(&t, "sbyte")) {
        return z51_next(r), Z51_T_SBYTE;
    }
    if (z51_is_word(&t, "sword")) {
        return z51_next(r), Z51_T_SWORD;
    }
    if (z51_is_word(&t, "fix")) {
        return z51_next(r), Z51_T_FIX;
    }
    if (z51_is_word(&t, "sfix")) {
        return z51_next(r), Z51_T_SFIX;
    }
    if (z51_is_op(&t, '*')) {
        z51_next(r);
        if (z51_is_word(&r->tok, "fn")) { /* *fn(byte): bool, without the parentheses */
            z51_err_at(r, r->tok.line, r->tok.col,
                       "a pointer to a function is written *(fn(...): T)");
            return -1;
        }
        Z51Token after = z51_peek(r);
        if (z51_is_op(&r->tok, '(') && z51_is_word(&after, "fn")) { /* *(fn(byte, word): bool) */
            z51_next(r);
            int f = parse_fn_type(r);
            if (f < 0 || !z51_expect(r, ')')) {
                return -1;
            }
            return z51_ptr_to(r, f);
        }
        int e = parse_type_base(r); /* *byte[8]: the counts are the array's, of pointers */
        return e < 0 ? -1 : z51_ptr_to(r, e);
    }
    if (z51_is_op(&t, '(')) { /* (T): *(byte[8]), a pointer to an array */
        z51_next(r);
        if (z51_is_word(&r->tok, "fn")) {
            z51_err_at(r, r->tok.line, r->tok.col,
                       "a function is reached through a pointer: *(fn(...): T)");
            return -1;
        }
        int e = z51_parse_type(r);
        if (e < 0 || !z51_expect(r, ')')) {
            return -1;
        }
        return e;
    }
    int n = z51_named_type(r, &t);
    if (n >= 0) {
        return z51_next(r), n;
    }
    z51_expected(r, "a type");
    return -1;
}

/* each CPU's registers and flags (Z51Cpu's order), a bit each */
static const struct {
    unsigned regs;
    const char *names;
} REG_CPUS[] = {
    { 0x0FFEu, "A, B... HL, DE, BC, IX" },
    { 1u << Z51_R_A | 1u << Z51_R_X | 1u << Z51_R_Y | 1u << Z51_R_AX, "A, X, Y, AX" },
    { 1u << Z51_R_A | 1u << Z51_R_X | 1u << Z51_R_Y | 1u << Z51_R_AX | 1u << Z51_R_AXY,
      "A, X, Y, AX, AXY" },
    { 0x0FFEu & ~(1u << Z51_R_IX), "A, B... HL, DE, BC" },
};
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(REG_CPUS) == Z51_CPU_COUNT, regs_by_cpu);

int z51_parse_reg(Z51 *r, bool flags)
{
    const unsigned FLAGS = 1u << Z51_F_CARRY | 1u << Z51_F_ZERO;
    Z51Token t = r->tok;
    unsigned ok = REG_CPUS[r->profile->cpu].regs | (flags ? FLAGS : 0u);
    if (t.kind == Z51_TK_ID) {
        for (int i = Z51_R_A; i < Z51_R_COUNT; i++) {
            if ((size_t)t.n == strlen(z51_reg_names[i]) &&
                !z51_nocase_n(t.s, z51_reg_names[i], (size_t)t.n) && (ok >> i & 1u)) {
                z51_next(r);
                return i;
            }
        }
    }
    z51_expected(r, z51_strf(r, "a register%s (%s%s)", flags ? " or flag" : "",
                             REG_CPUS[r->profile->cpu].names, flags ? ", carry, zero" : ""));
    return -1;
}

/* ================================================================ the parser: expressions */

Z51Node *z51_new_node(Z51 *r, int kind, const Z51Token *at)
{
    Z51Node *n = z51_alloc(r, sizeof *n);
    n->kind = kind;
    n->line = at->line, n->col = at->col;
    return n;
}

/* One constant of a string's \{...}: a number, a character or a constant's name (its value comes
 * with the check); false (told) when it is none of them. */
static bool constant_item(Z51 *r, const Z51Token *t, const char *s, size_t len, Z51Node **out)
{
    Z51Token at = *t;
    size_t used = 0;
    int32_t v;
    bool fixed;
    if (len > 0 && z51_ident_start((unsigned char)s[0])) {
        size_t n = 1;
        while (n < len && z51_ident_char((unsigned char)s[n])) {
            n++;
        }
        if (n == len) {
            char *name = z51_alloc(r, len + 1);
            memcpy(name, s, len), name[len] = 0;
            *out = z51_new_node(r, Z51_N_NAME, &at);
            (*out)->name = name;
            return true;
        }
    } else if (len == 3 && s[0] == '\'' && s[2] == '\'') {
        *out = z51_new_node(r, Z51_N_NUM, &at);
        (*out)->type = Z51_T_INT, (*out)->value = (unsigned char)s[1];
        return true;
    } else if (len > 0 && z51_parse_number(s, &used, &v, &fixed) && used == len && !fixed) {
        *out = z51_new_node(r, Z51_N_NUM, &at);
        (*out)->type = Z51_T_INT, (*out)->value = v;
        return true;
    }
    z51_err_at(r, t->line, t->col, "\\{%.*s}: a string takes constants, numbers and characters",
               (int)len, s);
    return false;
}

/* a string's bytes, in the Spectrum's set: its characters, nothing added */
static Z51Node *string_node(Z51 *r, const Z51Token *t)
{
    Z51Node *n = z51_new_node(r, Z51_N_STR, t);
    n->bytes = z51_alloc(r, (size_t)t->n + 1);
    const char *p = t->s + 1, *end = t->s + t->n - 1;
    int k = 0;
    Z51Node *items[64];
    int at[64], nitems = 0;
    while (p < end) {
        if (p[0] == '\\' && p + 1 < end && p[1] == '{') { /* \{INK, 2}: constants, here */
            const char *close = memchr(p, '}', (size_t)(end - p));
            if (!close) {
                z51_err_at(r, t->line, t->col, "\\{ without its } in this string");
                break;
            }
            for (p += 2; p < close;) {
                const char *q = memchr(p, ',', (size_t)(close - p));
                const char *stop = q ? q : close, *a = p, *b = stop;
                while (a < b && (*a == ' ' || *a == '\t')) {
                    a++;
                }
                while (b > a && (b[-1] == ' ' || b[-1] == '\t')) {
                    b--;
                }
                if (nitems == 64 || !constant_item(r, t, a, (size_t)(b - a), &items[nitems])) {
                    if (nitems == 64) {
                        z51_err_at(r, t->line, t->col, "more than 64 constants in a string");
                    }
                    break;
                }
                at[nitems++] = k;
                p = stop + (q != NULL);
            }
            p = close + 1;
            continue;
        }
        int c = z51_str_char(&p);
        if (c < 0) {
            z51_err_at(r, t->line, t->col, "a character outside the Spectrum's set in this string");
            c = '?';
        }
        n->bytes[k++] = (uint8_t)c;
    }
    if (!k && !nitems) {
        z51_err_at(r, t->line, t->col, "an empty string has no bytes (\"\\0\" is a 0 alone)");
    }
    n->nbytes = k;
    if (nitems) {
        n->args = z51_node_list(r, items, nitems), n->nargs = nitems;
        n->at = z51_alloc(r, sizeof(int) * (size_t)nitems);
        memcpy(n->at, at, sizeof(int) * (size_t)nitems);
    }
    return n;
}

Z51Node **z51_node_list(Z51 *r, Z51Node **items, int n)
{
    Z51Node **l = z51_alloc(r, sizeof(Z51Node *) * (size_t)(n ? n : 1));
    if (n) {
        memcpy(l, items, sizeof(Z51Node *) * (size_t)n);
    }
    return l;
}

/* Name { field: value, ... } */
/* { field: value, ... } from after its '{'; the type -1 when the context gives it */
static Z51Node *literal(Z51 *r, const Z51Token *at, int type)
{
    Z51Node *n = z51_new_node(r, Z51_N_LIT, at);
    n->to = type;
    Z51Node *vals[64];
    const char *names[64];
    int k = 0;
    z51_skip_nl(r);
    while (!z51_is_op(&r->tok, '}')) {
        const char *f = z51_ident(r, "a field's name");
        if (!f || !z51_expect(r, ':')) {
            return NULL;
        }
        Z51Node *v = z51_expr(r);
        if (!v) {
            return NULL;
        }
        if (k < 64) {
            vals[k] = v, names[k] = f, k++;
        }
        z51_skip_nl(r);
        if (!z51_accept(r, ',') && !z51_is_op(&r->tok, '}')) {
            z51_expected(r, "',' or '}'");
            return NULL;
        }
        z51_skip_nl(r);
    }
    z51_next(r);
    n->args = z51_node_list(r, vals, k), n->nargs = k;
    n->names = z51_alloc(r, sizeof(char *) * (size_t)(k ? k : 1));
    memcpy(n->names, names, sizeof(char *) * (size_t)k);
    return n;
}

/* after `embed`: a file's name, or `output` (D-133) */
static bool embed_follows(Z51 *r)
{
    Z51Token after = z51_peek(r);
    return after.kind == Z51_TK_STR || z51_is_word(&after, "output");
}

static Z51Node *primary(Z51 *r)
{
    Z51Token t = r->tok;
    if (t.kind == Z51_TK_NUM) {
        Z51Node *n = z51_new_node(r, Z51_N_NUM, &t);
        n->value = t.num;
        n->type = t.n == -1 ? Z51_T_BYTE : Z51_T_INT;
        if (t.n == -2) {
            n->type = Z51_T_REAL, n->real = t.real, n->value = (int32_t)t.real;
        }
        z51_next(r);
        return n;
    }
    if (z51_is_word(&t, "true") || z51_is_word(&t, "false")) {
        Z51Node *n = z51_new_node(r, Z51_N_NUM, &t);
        n->value = z51_is_word(&t, "true");
        n->type = Z51_T_BOOL;
        z51_next(r);
        return n;
    }
    if (z51_is_word(&t, "null")) {
        Z51Node *n = z51_new_node(r, Z51_N_NUM, &t);
        n->type = Z51_T_NULL;
        z51_next(r);
        return n;
    }
    if (t.kind == Z51_TK_STR) {
        Z51Node *n = string_node(r, &t);
        z51_next(r);
        return n;
    }
    if (z51_is_word(&t, "sizeof")) {
        z51_next(r);
        Z51Node *n = z51_new_node(r, Z51_N_CALL, &t);
        n->name = "sizeof";
        if (!z51_expect(r, '(')) {
            return NULL;
        }
        if (starts_type(r, &r->tok) && !z51_is_op(&r->tok, '*')) {
            n->to = z51_parse_type(r);
            if (n->to < 0) {
                return NULL;
            }
        } else {
            n->to = -1;
            Z51Node *a = z51_expr(r);
            if (!a) {
                return NULL;
            }
            n->args = z51_node_list(r, &a, 1), n->nargs = 1;
        }
        if (!z51_expect(r, ')')) {
            return NULL;
        }
        return n;
    }
    if (z51_is_word(&t, "embed") && embed_follows(r)) {   /* a file's or a command's bytes */
        z51_next(r);
        bool output = z51_is_word(&r->tok, "output");
        if (output) {
            z51_next(r);
        }
        if (r->tok.kind != Z51_TK_STR) {
            z51_expected(r, output ? "the command in quotes" : "the file's name in quotes");
            return NULL;
        }
        Z51Token ft = r->tok;
        Z51Node *n = z51_new_node(r, Z51_N_STR, &t);
        char name[400], cmd[Z51_MAX_COMMANDS][400];
        const char *cmds[Z51_MAX_COMMANDS];
        int ncmds = 0;
        snprintf(name, sizeof name, "%.*s", ft.n - 2, ft.s + 1);
        for (bool more = output; more;) {   /* output "cmd" | "cmd" ... */
            if (ncmds < Z51_MAX_COMMANDS) {
                snprintf(cmd[ncmds], sizeof cmd[0], "%.*s", r->tok.n - 2, r->tok.s + 1);
                cmds[ncmds] = cmd[ncmds];
            }
            ncmds++;
            z51_next(r);
            more = z51_is_op(&r->tok, '|') && z51_peek(r).kind == Z51_TK_STR;
            if (more) {
                z51_next(r);
            }
        }
        if (!output) {
            z51_next(r);
            if (z51_is_op(&r->tok, '|') && z51_peek(r).kind == Z51_TK_STR) {
                z51_err_at(r, r->tok.line, r->tok.col,
                           "a command's output: embed output \"command\"");
                return NULL;
            }
        }
        int from = z51_unit_pos(r, r->unit, t.line).file;
        int f = ncmds ? z51_command_output(r, from, cmds, ncmds, r->unit, ft.line, ft.col)
                      : z51_find_file(r, from, name);
        if (f < 0) {
            if (!ncmds) {
                z51_err_at(r, ft.line, ft.col, "cannot read %s", name);
            }
            return NULL;
        }
        Z51SourcePos at = z51_unit_pos(r, r->unit, t.line);
        z51_note_insert(r, at.file, at.line, ft.col, f, true);
        n->nbytes = (int)r->files[f].len;
        n->bytes = z51_alloc(r, (size_t)n->nbytes + 1);
        memcpy(n->bytes, r->files[f].text, (size_t)n->nbytes);
        return n;
    }
    if (z51_is_word(&t, "mem") ||
        z51_is_word(&t, "memw")) { /* B-11: the byte or word at an address */
        Z51Node *c = z51_new_node(r, Z51_N_CAST, &t), *d = z51_new_node(r, Z51_N_DEREF, &t);
        z51_next(r);
        if (!z51_expect(r, '[')) {
            return NULL;
        }
        c->to = z51_ptr_to(r, t.n == 4 ? Z51_T_WORD : Z51_T_BYTE);
        c->a = z51_expr(r);
        if (!c->a || !z51_expect(r, ']')) {
            return NULL;
        }
        d->a = c;
        return d;
    }
    if (t.kind == Z51_TK_ID &&
        (!z51_is_keyword(t.s, t.n) || z51_is_word(&t, "in"))) { /* in(port) */
        int type = z51_named_type(r, &t);
        if (type >= 0) {
            Z51Token n2 = z51_peek(r);
            if (z51_is_op(&n2, '{')) {
                int k = z51_kind_of(r, type);
                if (k != Z51_TY_STRUCT && k != Z51_TY_BITS && k != Z51_TY_PENDING) {
                    z51_err_at(r, t.line, t.col, "%.*s { } is for structs and bits", t.n, t.s);
                    return NULL;
                }
                z51_next(r), z51_next(r); /* the name, { */
                return literal(r, &t, type);
            }
            if (z51_is_op(&n2, '(')) { /* a conversion written as a call: Kind(b) */
                z51_next(r);
                Z51Node *value = primary(r); /* (b): what the cast would take */
                z51_err_at(r, t.line, t.col, "a conversion is a cast: %s",
                           z51_cast_text(r, z51_str_n(r, t.s, (size_t)t.n), value));
                return NULL;
            }
            if (z51_is_op(&n2, '.')) { /* an enum's value: Kind.bat */
                z51_next(r), z51_next(r);
                Z51Token vt = r->tok;
                const char *v = z51_ident(r, "a value's name");
                if (!v) {
                    return NULL;
                }
                Z51Node *n = z51_new_node(r, Z51_N_NAME, &vt);
                n->name = v, n->to = type;
                return n;
            }
        }
        z51_next(r);
        Z51Node *n = z51_new_node(r, Z51_N_NAME, &t);
        n->name = z51_str_n(r, t.s, (size_t)t.n);
        if (z51_is_op(&r->tok, '(') && !r->tok.nl) {
            n->kind = Z51_N_CALL;
            z51_next(r);
            if (!strcmp(n->name, "offset")) { /* offset(Type, field) */
                n->to = z51_parse_type(r);
                if (n->to < 0 || !z51_expect(r, ',')) {
                    return NULL;
                }
                n->names = z51_alloc(r, sizeof(char *));
                n->names[0] = z51_ident(r, "a field's name");
                if (!n->names[0] || !z51_expect(r, ')')) {
                    return NULL;
                }
                return n;
            }
            Z51Node **args = NULL; /* grown on the heap, kept in the arena: no limit */
            int na = 0, cap = 0;
            bool ok = true;
            if (!z51_is_op(&r->tok, ')')) {
                do {
                    Z51Node *a = z51_expr(r);
                    if (!a) {
                        ok = false;
                        break;
                    }
                    args = z51_grow(args, &cap, na + 1, sizeof *args);
                    args[na++] = a;
                } while (z51_accept(r, ','));
            }
            n->nargs = na;
            n->args = z51_node_list(r, args, na);
            core_free(args);
            if (!ok || !z51_expect(r, ')')) {
                return NULL;
            }
        }
        return n;
    }
    if (z51_is_op(&t, '(')) {
        z51_next(r);
        Z51Node *n = z51_expr(r);
        if (!n || !z51_expect(r, ')')) {
            return NULL;
        }
        return n;
    }
    if (z51_is_op(&t, '{')) { /* D-8: { v } every element v; { i => value } each one computed */
        z51_next(r);
        z51_skip_nl(r);
        Z51Token after = z51_peek(r);
        if (z51_is_name(&r->tok) && z51_is_op(&after, ':')) { /* { x: 1 }: the type the context's */
            return literal(r, &t, -1);
        }
        Z51Node *n = z51_new_node(r, Z51_N_ARRAY, &t);
        if (z51_is_name(&r->tok) && z51_is_op(&after, Z51_OP_ARROW)) {
            n->names = z51_alloc(r, sizeof(char *));
            n->names[0] = z51_str_n(r, r->tok.s, (size_t)r->tok.n);
            z51_next(r), z51_next(r);
        }
        n->a = z51_expr(r);
        if (!n->a) {
            return NULL;
        }
        z51_skip_nl(r);
        if (z51_is_op(&r->tok, ',')) {
            z51_err_at(r, r->tok.line, r->tok.col,
                       "{ } gives every element one value: a list of elements is [a, b, c]");
            return NULL;
        }
        if (!z51_expect(r, '}')) {
            return NULL;
        }
        return n;
    }
    if (z51_is_op(&t, '[')) { /* [a, b, c] */
        z51_next(r);
        Z51Node *n = z51_new_node(r, Z51_N_ARRAY, &t);
        Z51Node **items = NULL; /* grown on the heap, kept in the arena: no limit */
        int k = 0, cap = 0;
        bool ok = true;
        z51_skip_nl(r);
        while (ok && !z51_is_op(&r->tok, ']')) {
            Z51Node *x = z51_expr(r);
            if (!x) {
                ok = false;
                break;
            }
            items = z51_grow(items, &cap, k + 1, sizeof *items);
            items[k++] = x;
            z51_skip_nl(r);
            if (!z51_accept(r, ',')) {
                break;
            }
            z51_skip_nl(r);
        }
        if (ok) {
            n->args = z51_node_list(r, items, k), n->nargs = k;
        }
        core_free(items);
        if (!ok || !z51_expect(r, ']')) {
            return NULL;
        }
        return n;
    }
    z51_expected(r, "a value");
    return NULL;
}

static Z51Node *postfix(Z51 *r)
{
    Z51Node *n = primary(r);
    while (n && !r->tok.nl) { /* [ . -> ( on a new line: another statement's */
        Z51Token t = r->tok;
        if (z51_accept(r, '[')) {
            Z51Node *i = z51_new_node(r, Z51_N_INDEX, &t);
            i->a = n;
            i->b = z51_expr(r);
            if (i->b && !r->slice_ok &&
                (z51_is_op(&r->tok, Z51_OP_RANGE) || z51_is_op(&r->tok, Z51_OP_UPTO))) {
                z51_err_at(r, t.line, t.col, "a slice p[a..<b] goes only after for ... in");
                return NULL;
            }
            if (i->b && r->slice_ok &&
                (z51_is_op(&r->tok, Z51_OP_RANGE) || z51_is_op(&r->tok, Z51_OP_UPTO))) {
                i->kind = Z51_N_SLICE, i->op = r->tok.op; /* for e in p[a..<b] */
                z51_next(r);
                i->args = z51_alloc(r, sizeof *i->args), i->nargs = 1;
                i->args[0] = z51_expr(r);
                if (!i->args[0]) {
                    return NULL;
                }
            }
            if (!i->b || !z51_expect(r, ']')) {
                return NULL;
            }
            n = i;
        } else if (z51_accept(r, '.') || z51_accept(r, Z51_OP_PTR)) {
            Z51Node *f = z51_new_node(r, Z51_N_FIELD, &t);
            f->a = n, f->arrow = t.op == Z51_OP_PTR;
            f->name = z51_ident(r, "a field's name");
            if (!f->name) {
                return NULL;
            }
            n = f;
        } else if (z51_accept(r, '(')) { /* a call through a pointer: handlers[i](x), s.on_hit(x) */
            Z51Node *c = z51_new_node(r, Z51_N_CALL, &t);
            c->name = "(*)", c->a = n;
            Z51Node *args[32];
            int na = 0;
            if (!z51_is_op(&r->tok, ')')) {
                do {
                    Z51Node *a = z51_expr(r);
                    if (!a) {
                        return NULL;
                    }
                    if (na < 32) {
                        args[na++] = a;
                    }
                } while (z51_accept(r, ','));
            }
            if (!z51_expect(r, ')')) {
                return NULL;
            }
            c->args = z51_node_list(r, args, na), c->nargs = na;
            n = c;
        } else {
            break;
        }
    }
    return n;
}

/* (T): a cast's type, the tokens taken; -1 (nothing taken) when what follows ( is not a type and
 * a ) (D-7) */
static int cast_type(Z51 *r)
{
    Z51LexState lx = r->lx;
    Z51Token tok = r->tok;
    bool quiet = r->quiet;
    int type = -1;
    z51_next(r);
    if (starts_type(r, &r->tok)) {
        Z51Token after = z51_peek(r);
        if (!z51_is_op(&r->tok, '*') || starts_type(r, &after) || z51_is_op(&after, '(')) {
            r->quiet = true;
            type = z51_parse_type(r);
            r->quiet = quiet;
            if (type >= 0 && z51_is_op(&r->tok, ')')) {
                z51_next(r);
                return type;
            }
        }
    }
    r->lx = lx, r->tok = tok;
    return -1;
}

/* the conversions that are built-in functions of a value: written as casts, (byte)x */
static const char *const CAST_BUILTINS[] = {
    "byte", "word", "sbyte", "sword", "fix", "sfix", NULL
};

static Z51Node *unary(Z51 *r)
{
    Z51Token t = r->tok;
    if (z51_is_op(&t, '(')) {
        int type = cast_type(r);
        if (type >= 0) {
            Z51Node *a = unary(r);
            Z51Node *n;
            const char *name = type < Z51_T_FIRST ? z51_tn(r, type) : NULL;
            if (!a) {
                return NULL;
            }
            for (int i = 0; name && CAST_BUILTINS[i]; i++) {
                if (!strcmp(name, CAST_BUILTINS[i])) {
                    n = z51_new_node(r, Z51_N_CALL, &t);
                    n->name = CAST_BUILTINS[i], n->cast = true;
                    n->args = z51_node_list(r, &a, 1), n->nargs = 1;
                    return n;
                }
            }
            n = z51_new_node(r, Z51_N_CAST, &t);
            n->to = type, n->a = a;
            return n;
        }
    }
    if (z51_is_op(&t, '-') || z51_is_op(&t, '~') || z51_is_op(&t, '!')) {
        z51_next(r);
        Z51Node *a = unary(r);
        if (!a) {
            return NULL;
        }
        Z51Node *n = z51_new_node(r, Z51_N_UN, &t);
        n->op = t.op, n->a = a;
        return n;
    }
    if (z51_is_op(&t, '&')) {
        z51_next(r);
        Z51Node *a = unary(r);
        if (!a) {
            return NULL;
        }
        Z51Node *n = z51_new_node(r, Z51_N_ADDR, &t);
        n->a = a;
        return n;
    }
    if (z51_is_op(&t, '*')) {
        z51_next(r);
        /* *Ship(addr): a conversion to a pointer */
        int type = z51_named_type(r, &r->tok);
        static const struct {
            const char *name;
            int type;
        } base[] = { { "byte", Z51_T_BYTE },   { "word", Z51_T_WORD },   { "bool", Z51_T_BOOL },
                     { "sbyte", Z51_T_SBYTE }, { "sword", Z51_T_SWORD }, { "fix", Z51_T_FIX },
                     { "sfix", Z51_T_SFIX } };
        for (size_t i = 0; type < 0 && i < sizeof base / sizeof *base; i++) {
            if (z51_is_word(&r->tok, base[i].name)) {
                type = base[i].type;
            }
        }
        if (type >= 0) {
            Z51Token n2 = z51_peek(r);
            if (z51_is_op(&n2, '(')) { /* a conversion to a pointer as a call: *Ship(a) */
                const char *name = z51_strf(r, "*%.*s", r->tok.n, r->tok.s);
                z51_next(r);
                Z51Node *value = primary(r); /* (a): what the cast would take */
                z51_err_at(r, t.line, t.col, "a conversion is a cast: %s",
                           z51_cast_text(r, name, value));
                return NULL;
            }
        }
        Z51Node *a = unary(r);
        if (!a) {
            return NULL;
        }
        Z51Node *n = z51_new_node(r, Z51_N_DEREF, &t);
        n->a = a;
        return n;
    }
    return postfix(r);
}

int z51_binary_level(int op)
{
    switch (op) {
    case '*':
    case '/':
    case '%': return 3;
    case '+':
    case '-': return 4;
    case Z51_OP_SHL:
    case Z51_OP_SHR: return 5;
    case '&': return 6;
    case '^': return 7;
    case '|': return 8;
    case Z51_OP_EQ:
    case Z51_OP_NE:
    case '<':
    case Z51_OP_LE:
    case '>':
    case Z51_OP_GE: return 9;
    case Z51_OP_ANDAND: return 10;
    case Z51_OP_OROR: return 11;
    default: return 0;
    }
}

static int bin_level(const Z51Token *t)
{
    /* on a new line: another statement's */
    return t->kind != Z51_TK_OP || t->nl ? 0 : z51_binary_level(t->op);
}

static Z51Node *binary(Z51 *r, int level);

/* x in [v, a..b, ...] or x in a..b (D-17): what a when's case takes */
static Z51Node *in_items(Z51 *r, Z51Node *x, const Z51Token *t)
{
    Z51Node *n = z51_new_node(r, Z51_N_IN, t), **los = NULL, **his = NULL;
    n->a = x;
    int ncap = 0, hcap = 0, k = 0;
    bool list = z51_accept(r, '['), ok = true;
    do {
        Z51Node *lo = binary(r, 8), *hi = NULL;
        ok = lo != NULL;
        if (ok && z51_accept(r, Z51_OP_RANGE)) {
            hi = binary(r, 8);
            ok = hi != NULL;
        } else if (ok && !list) {
            z51_err_at(r, lo->line, lo->col, "in takes a range or a list: x in a..b, x in [a, b]");
            ok = false;
        }
        if (ok) {
            los = z51_grow(los, &ncap, k + 1, sizeof *los);
            his = z51_grow(his, &hcap, k + 1, sizeof *his);
            los[k] = lo, his[k] = hi, k++;
        }
    } while (ok && list && z51_accept(r, ','));
    ok = ok && (!list || z51_expect(r, ']'));
    if (ok) {
        n->args = z51_node_list(r, los, k), n->his = z51_node_list(r, his, k), n->nargs = k;
    }
    core_free(los), core_free(his);
    return ok ? n : NULL;
}

static Z51Node *binary(Z51 *r, int level)
{
    if (level < 3) {
        return unary(r);
    }
    Z51Node *a = binary(r, level - 1);
    /* in: a comparison's place (D-17) */
    if (a && level == 9 && z51_is_word(&r->tok, "in") && !r->tok.nl) {
        Z51Token t = r->tok;
        z51_next(r);
        a = in_items(r, a, &t);
        if (a && bin_level(&r->tok) == 9) {
            z51_err_at(r, r->tok.line, r->tok.col,
                       "comparisons are not chained: use && between them");
            return NULL;
        }
        return a;
    }
    while (a && bin_level(&r->tok) == level) {
        Z51Token t = r->tok;
        z51_next(r);
        Z51Node *b = binary(r, level - 1);
        if (!b) {
            return NULL;
        }
        Z51Node *n = z51_new_node(r, Z51_N_BIN, &t);
        n->op = t.op, n->a = a, n->b = b;
        a = n;
        if (level == 9 && bin_level(&r->tok) == 9) {
            z51_err_at(r, r->tok.line, r->tok.col,
                       "comparisons are not chained: use && between them");
            return NULL;
        }
    }
    return a;
}

Z51Node *z51_expr(Z51 *r)
{
    return binary(r, Z51_LEVELS);
}
