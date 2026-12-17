/*
 * z51/z51_type.c - Types: the table, sizes, kinds and their text.
 */
#include "z51/z51_internal.h"

#include <stdio.h>
#include <string.h>

Z51TypeInfo *z51_ty(const Z51 *r, int t)
{
    return r->types[t];
}

int z51_new_type(Z51 *r, int kind)
{
    Z51TypeInfo *t = z51_alloc(r, sizeof *t);
    t->kind = kind;
    t->unit = r->unit;
    r->types = z51_grow(r->types, &r->captypes, r->ntypes + 1, sizeof *r->types);
    r->types[r->ntypes] = t;
    return r->ntypes++;
}

void z51_init_types(Z51 *r)
{
    static const struct {
        const char *name;
        int size;
    } base[] = { { "nothing", 0 }, { "byte", 1 }, { "word", 2 },       { "bool", 1 },
                 { "number", 0 },  { "null", 2 }, { "sbyte", 1 },      { "sword", 2 },
                 { "fix", 2 },     { "sfix", 2 }, { "real number", 0 } };
    for (int i = 0; i < Z51_T_FIRST; i++) {
        int t = z51_new_type(r, Z51_TY_SCALAR);
        z51_ty(r, t)->name = base[i].name, z51_ty(r, t)->size = base[i].size;
    }
}

bool z51_same_type(const Z51 *r, int a, int b)
{
    if (a == b) {
        return true;
    }
    const Z51TypeInfo *x = z51_ty(r, a), *y = z51_ty(r, b);
    if (x->kind != y->kind) {
        return false;
    }
    if (x->kind == Z51_TY_PTR) {
        return z51_same_type(r, x->elem, y->elem);
    }
    if (x->kind == Z51_TY_ARRAY) {
        return x->n == y->n && x->n >= 0 && z51_same_type(r, x->elem, y->elem);
    }
    if (x->kind == Z51_TY_FN) {
        if (x->nfields != y->nfields || !z51_same_type(r, x->elem, y->elem)) {
            return false;
        }
        for (int i = 0; i < x->nfields; i++) {
            if (!z51_same_type(r, x->fields[i].type, y->fields[i].type)) {
                return false;
            }
        }
        return true;
    }
    return false;
}

int z51_ptr_to(Z51 *r, int elem)
{
    for (int i = Z51_T_FIRST; i < r->ntypes; i++) {
        if (z51_ty(r, i)->kind == Z51_TY_PTR && z51_same_type(r, z51_ty(r, i)->elem, elem)) {
            return i;
        }
    }
    int t = z51_new_type(r, Z51_TY_PTR);
    z51_ty(r, t)->elem = elem, z51_ty(r, t)->size = z51_far_size(r, elem);
    return t;
}

/* a signature: one type for each (parameters' types, result) */
int z51_fn_type(Z51 *r, const Z51Field *ps, int np, int res)
{
    for (int i = Z51_T_FIRST; i < r->ntypes; i++) {
        const Z51TypeInfo *x = z51_ty(r, i);
        if (x->kind != Z51_TY_FN || x->nfields != np || !z51_same_type(r, x->elem, res)) {
            continue;
        }
        bool same = true;
        for (int k = 0; k < np && same; k++) {
            same = z51_same_type(r, x->fields[k].type, ps[k].type);
        }
        if (same) {
            return i;
        }
    }
    int t = z51_new_type(r, Z51_TY_FN);
    Z51TypeInfo *x = z51_ty(r, t);
    x->fields = z51_alloc(r, sizeof(Z51Field) * (size_t)(np ? np : 1));
    memcpy(x->fields, ps, sizeof(Z51Field) * (size_t)np);
    x->nfields = np, x->elem = res, x->size = 0;
    return t;
}

/* an array of a known count (from the check on) */
int z51_array_of(Z51 *r, int elem, int n)
{
    for (int i = Z51_T_FIRST; i < r->ntypes; i++) {
        Z51TypeInfo *t = z51_ty(r, i);
        if (t->kind == Z51_TY_ARRAY && t->n == n && z51_same_type(r, t->elem, elem)) {
            return i;
        }
    }
    int t = z51_new_type(r, Z51_TY_ARRAY);
    z51_ty(r, t)->elem = elem, z51_ty(r, t)->n = n;
    z51_ty(r, t)->size = n * z51_ty(r, elem)->size;
    return t;
}

int z51_kind_of(const Z51 *r, int t)
{
    return z51_ty(r, t)->kind;
}
bool z51_is_fnptr(const Z51 *r, int t)
{
    return z51_kind_of(r, t) == Z51_TY_PTR && z51_kind_of(r, z51_ty(r, t)->elem) == Z51_TY_FN;
}
bool z51_is_ptr(const Z51 *r, int t)
{
    return t == Z51_T_NULL || z51_kind_of(r, t) == Z51_TY_PTR;
}
/* a pointer to elem's bytes: 3 (its bank too) for data with far pointers (D-142) */
int z51_far_size(const Z51 *r, int elem)
{
    return r->far_ptrs && z51_kind_of(r, elem) != Z51_TY_FN ? 3 : 2;
}
/* a pointer of 3 bytes (D-142) */
bool z51_is_far(const Z51 *r, int t)
{
    return z51_kind_of(r, t) == Z51_TY_PTR && z51_ty(r, t)->size == 3;
}
bool z51_is_agg(const Z51 *r, int t)
{
    return z51_kind_of(r, t) == Z51_TY_ARRAY || z51_kind_of(r, t) == Z51_TY_STRUCT;
}
/* in A */
bool z51_byte_like(const Z51 *r, int t)
{
    return t == Z51_T_BYTE || t == Z51_T_SBYTE || t == Z51_T_BOOL ||
           z51_kind_of(r, t) == Z51_TY_ENUM ||
           (z51_kind_of(r, t) == Z51_TY_BITS && z51_ty(r, t)->size == 1);
}
/* in HL */
bool z51_word_like(const Z51 *r, int t)
{
    return t == Z51_T_WORD || t == Z51_T_SWORD || t == Z51_T_FIX || t == Z51_T_SFIX ||
           (z51_is_ptr(r, t) && !z51_is_far(r, t)) ||
           (z51_kind_of(r, t) == Z51_TY_BITS && z51_ty(r, t)->size == 2);
}
int z51_size_of(const Z51 *r, int t)
{
    return z51_ty(r, t)->size;
}
bool z51_is_signed(int t)
{
    return t == Z51_T_SBYTE || t == Z51_T_SWORD || t == Z51_T_SFIX;
}
bool z51_is_fixed(int t)
{
    return t == Z51_T_FIX || t == Z51_T_SFIX;
}
/* a number of the program (not a constant without a type yet) */
bool z51_is_number(int t)
{
    return t == Z51_T_BYTE || t == Z51_T_WORD || (t >= Z51_T_SBYTE && t <= Z51_T_SFIX);
}
bool z51_is_integer(int t)
{
    return t == Z51_T_BYTE || t == Z51_T_WORD || t == Z51_T_SBYTE || t == Z51_T_SWORD;
}

/* as written: byte[24][32] (24 of 32), *byte[8] (8 pointers), *(byte[8]) (a pointer to 8 bytes) */
static void type_name(const Z51 *r, int t, char *out, size_t n)
{
    const Z51TypeInfo *x = z51_ty(r, t);
    if (x->kind == Z51_TY_FN) { /* fn(byte, word): bool */
        size_t k = (size_t)snprintf(out, n, "fn(");
        for (int i = 0; i < x->nfields && k < n; i++) {
            char e[120];
            type_name(r, x->fields[i].type, e, sizeof e);
            k += (size_t)snprintf(out + k, n - k, "%s%s", i ? ", " : "", e);
        }
        if (k < n) {
            char e[120] = "";
            if (x->elem != Z51_T_VOID) {
                type_name(r, x->elem, e, sizeof e);
            }
            snprintf(out + k, n - k, ")%s%s", e[0] ? ": " : "", e);
        }
    } else if (x->kind == Z51_TY_PTR) {
        char e[120];
        type_name(r, x->elem, e, sizeof e);
        int k = z51_kind_of(r, x->elem);
        snprintf(out, n, k == Z51_TY_ARRAY || k == Z51_TY_FN ? "*(%s)" : "*%s", e);
    } else if (x->kind == Z51_TY_ARRAY) {
        char dims[80] = "", e[120];
        int t2 = t;
        while (z51_kind_of(r, t2) == Z51_TY_ARRAY) { /* the dimensions, outermost first */
            size_t k = strlen(dims);
            if (z51_ty(r, t2)->n == Z51_OPEN_COUNT) {
                snprintf(dims + k, sizeof dims - k, "[]");
            } else {
                snprintf(dims + k, sizeof dims - k, "[%d]", z51_ty(r, t2)->n);
            }
            t2 = z51_ty(r, t2)->elem;
        }
        type_name(r, t2, e, sizeof e);
        size_t k = (size_t)snprintf(out, n, "%s", e);   /* cut to `out`: a name for messages */
        if (k < n) {
            snprintf(out + k, n - k, "%s", dims);
        }
    } else {
        snprintf(out, n, "%s", x->name ? x->name : "?");
    }
}

/* a type's name for a message (a few at once) */
const char *z51_tn(const Z51 *r, int t)
{
    static char buf[4][160];
    static int k;
    k = (k + 1) % 4;
    type_name(r, t, buf[k], sizeof buf[k]);
    return buf[k];
}

/* "a byte", "an sbyte", "an array of...": a type with its article, for a message */
const char *z51_atn(const Z51 *r, int t)
{
    static char buf[4][170];
    static int k;
    k = (k + 1) % 4;
    const char *n = z51_tn(r, t);
    bool vowel = strchr("aeiou", n[0]) || !strncmp(n, "sb", 2) || !strncmp(n, "sw", 2) ||
                 !strncmp(n, "sf", 2);
    snprintf(buf[k], sizeof buf[k], "%s %s", vowel ? "an" : "a", n);
    return buf[k];
}

/* a type name seen from a unit: its own, or a public one of a unit it imports */
bool z51_visible_from(const Z51 *r, int owner, bool priv, int u)
{
    if (owner == u) {
        return true;
    }
    if (priv) {
        return false;
    }
    const Z51Unit *un = &r->units[u];
    for (int i = 0; i < un->nimports; i++) {
        if (un->imports[i] == owner) {
            return true;
        }
    }
    return false;
}

Z51TypeName *z51_find_typename(Z51 *r, const char *s, size_t n)
{
    for (int i = 0; i < r->ntnames; i++) {
        Z51TypeName *t = &r->tnames[i];
        if (strlen(t->name) == n && !strncmp(t->name, s, n) &&
            z51_visible_from(r, t->unit, t->priv, r->unit)) {
            return t;
        }
    }
    return NULL;
}
