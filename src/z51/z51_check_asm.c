/*
 * z51/z51_check_asm.c - Checking: asm blocks, the program's names made labels.
 */
#include "z51/z51_internal.h"
#include "z51/z51_asm_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- asm text */

/* one line of an asm block with the program's names made labels: locals and
 * parameters, globals, constants (#define numbers as their value); .labels
 * local to the block; registers and the instruction itself as they are */
static void asm_ref(Z51 *r, Z51Sym *s)
{
    Z51Fn *f = r->cur;
    if (!f || s->local) {
        return;
    }
    f->asm_refs = z51_grow(f->asm_refs, &f->capasm_refs, f->nasm_refs + 1, sizeof *f->asm_refs);
    f->asm_refs[f->nasm_refs++] = s;
}

/* a label of a function's asm, NULL none */
const Z51AsmLabel *z51_fn_label(const Z51Fn *f, const char *name)
{
    for (int i = 0; f && i < f->nlabels; i++) {
        if (!strcmp(f->labels[i].name, name)) {
            return &f->labels[i];
        }
    }
    return NULL;
}


/* An inline fn that only hands its parameters on, as they are and in their order, to a function
 * (a machine's name for a shared one: inline fn zx_ay_stop(ch: byte) { _ay_stop(ch) }), or to
 * another such inline fn: that function, which asm calls in its place (the inline fn has no
 * code); else `s` itself. */
static Z51Sym *forwarded_from(Z51 *r, Z51Sym *s, int depth)
{
    const Z51Fn *f = s && s->kind == Z51_S_FN ? s->f : NULL;
    const Z51Stmt *b = f && f->is_inline && f->body && f->body->kind == Z51_ST_BLOCK
                           ? f->body->first
                           : NULL;
    const Z51Node *e = b && !b->next && (b->kind == Z51_ST_EXPR || b->kind == Z51_ST_RETURN)
                           ? b->e
                           : NULL;
    if (!e || e->kind != Z51_N_CALL || e->a || e->builtin || e->nargs != f->nparams) {
        return s;
    }
    for (int i = 0; i < e->nargs; i++) {
        const Z51Node *a = e->args[i];
        if (a->kind != Z51_N_NAME || strcmp(a->name, f->params[i].name)) {
            return s;
        }
    }
    int unit = r->unit;
    r->unit = f->unit;
    Z51Sym *t = e->sym ? e->sym : z51_lookup(r, e->name);
    r->unit = unit;
    if (t && t->kind == Z51_S_FN && t->f->is_inline && depth < 8) {
        t = forwarded_from(r, t, depth + 1);   /* (inline fns calling each other: no end) */
    }
    return t && t->kind == Z51_S_FN && !t->f->is_inline ? t : s;
}

static Z51Sym *forwarded(Z51 *r, Z51Sym *s)
{
    return forwarded_from(r, s, 0);
}

/* a label of the function: fn.name */
static void put_label(char *out, size_t *k, size_t cap, const Z51Fn *f, const char *name, size_t n)
{
    if (name[0] == '.') {
        name++, n--; /* (an error: no dot) */
    }
    int w = snprintf(out + *k, cap - *k, "%s.%.*s", f->s->label, (int)n, name);
    if (w > 0) {
        *k = *k + (size_t)w < cap ? *k + (size_t)w : cap - 1;
    }
}

static char *rewrite_asm_line(Z51 *r, const char *s, size_t n, int line)
{
    char out[1024];
    size_t k = 0;
#define PUT(c)                                                                                     \
    do {                                                                                           \
        if (k + 1 < sizeof out)                                                                    \
            out[k++] = (c);                                                                        \
    } while (0)
#define PUTS(str_)                                                                                 \
    do {                                                                                           \
        for (const char *q_ = (str_); *q_; q_++)                                                   \
            PUT(*q_);                                                                              \
    } while (0)
    size_t i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) {
        i++;
    }
    if (i >= n) {
        return NULL;
    }
    size_t j = i;
    if (z51_asm_ident_start(s[j])) { /* a label: name: at the start */
        while (j < n && z51_asm_ident_char(s[j])) {
            j++;
        }
        if (j < n && s[j] == ':') {
            put_label(out, &k, sizeof out, r->cur, s + i, j - i);
            PUT(':');
            i = j + 1;
            while (i < n && (s[i] == ' ' || s[i] == '\t')) {
                i++;
            }
        }
    }
    if (i < n && s[i] != ';') {
        PUT('\t');
    }
    bool mnemonic = true;
    char prev[16] = "";
    while (i < n) {
        char c = s[i];
        if (c == '\r') {
            i++;
            continue;
        }
        if (c == ';') {
            while (i < n && s[i] != '\r') {
                PUT(s[i++]);
            }
            break;
        }
        if (c == '"' || (c == '\'' && !z51_eq_nocase(prev, "af"))) {
            PUT(s[i++]);
            while (i < n && s[i] != c) {
                PUT(s[i++]);
            }
            if (i < n) {
                PUT(s[i++]);
            }
            prev[0] = 0;
            continue;
        }
        if (isdigit((unsigned char)c) ||
            ((c == '$' || c == '#') && i + 1 < n && isxdigit((unsigned char)s[i + 1]))) {
            PUT(s[i++]);
            while (i < n && isalnum((unsigned char)s[i])) {
                PUT(s[i++]);
            }
            prev[0] = 0;
            continue;
        }
        if (z51_asm_ident_start(c)) {
            size_t a = i;
            while (i < n && z51_asm_ident_char(s[i])) {
                i++;
            }
            size_t len = i - a;
            char name[128];
            snprintf(name, sizeof name, "%.*s", (int)(len < 127 ? len : 127), s + a);
            snprintf(prev, sizeof prev, "%.15s", name);
            if (mnemonic) {
                mnemonic = false;
                PUTS(name);
                continue;
            }
            if (name[0] == '.' || z51_fn_label(r->cur, name)) {
                put_label(out, &k, sizeof out, r->cur, name, strlen(name));
                continue;
            }
            const Z51Param *ip = z51_imm_param(r->cur, name);
            if (ip) { /* its place in this instruction (z51_imm_expand) */
                PUTS(z51_imm_token(r, r->cur, ip));
                continue;
            }
            if (!z51_reserved_by_asm(name)) {
                Z51Sym *sy = forwarded(r, z51_lookup(r, name));
                if (sy && sy->kind == Z51_S_FN) {
                    z51_add_call(r->cur, sy->f);
                    z51_add_asm_call(r->cur, sy->f);
                    if (z51_has_imm(sy->f)) {
                        z51_err_at(r, line, 1,
                                   "%s has imm parameters, which its calls write: call it from "
                                   "Z51, not from asm",
                                   name);
                    }
                }
                if (sy && sy->kind == Z51_S_FN && z51_far_call(r, sy->f, r->ctx_bank)) {
                    sy->f->far |= z51_sym_bank(sy) >= 0; /* from another bank: through the call
                                                            that pages it in */
                    PUTS("@far.");
                    PUTS(sy->label);
                    continue;
                }
                if (sy && sy->kind != Z51_S_FN && !z51_bank_visible(r, sy, line, 1)) {
                    PUTS(name);
                    continue;
                }
                if (sy && sy->kind == Z51_S_CONST) {
                    bool ok;
                    int32_t v = z51_const_value(r, sy, &ok);
                    if (z51_is_agg(r, sy->type)) {
                        sy->used = true;
                        asm_ref(r, sy);
                        PUTS(sy->label);
                    } else {
                        char num[16];
                        snprintf(num, sizeof num, "%d", (int)v);
                        PUTS(num);
                    }
                    continue;
                }
                if (sy && sy->label) {
                    sy->used = true;
                    if (sy->kind == Z51_S_VAR) {
                        asm_ref(r, sy);
                    }
                    PUTS(sy->label);
                    continue;
                }
                Z51Define *d = z51_find_define(r, name, len, r->unit, line);
                if (!sy && d && d->has_value) {
                    char num[16];
                    snprintf(num, sizeof num, "%d", (int)d->value);
                    PUTS(num);
                    continue;
                }
            }
            PUTS(name);
            continue;
        }
        if (c == ':') {
            mnemonic = true; /* sjasmplus' several instructions on a line */
        }
        PUT(c);
        i++;
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '\t')) {
        k--;
    }
    out[k] = 0;
#undef PUT
#undef PUTS
    return k ? z51_str(r, out) : NULL;
}

void z51_rewrite_asm(Z51 *r, const char *text, int line, char ***lines, int *n)
{
    int count = 1;
    for (const char *p = text; *p; p++) {
        if (*p == '\n') {
            count++;
        }
    }
    *lines = z51_alloc(r, sizeof(char *) * (size_t)count);
    *n = count;
    const char *p = text;
    for (int i = 0; i < count; i++) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        (*lines)[i] = rewrite_asm_line(r, p, len, line + i);
        p = e ? e + 1 : p + len;
    }
}
