/*
 * z51/z51_gen.c - Code generation: output lines, labels, places, bits fields.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void z51_out_line(Z51 *r, const char *s)
{
    size_t n = strlen(s);
    if (r->outlen + n + 2 > r->outcap) {
        r->outcap = (r->outlen + n + 2) * 2;
        r->out = core_realloc(r->out, r->outcap);
    }
    memcpy(r->out + r->outlen, s, n);
    r->outlen += n;
    r->out[r->outlen++] = '\n';
    r->out[r->outlen] = 0;
    r->map = z51_grow(r->map, &r->capmap, r->nmap + 1, sizeof *r->map);
    r->map[r->nmap++] = r->at;
    z51_piece_line(r, s);
}

void z51_emit(Z51 *r, const char *fmt, ...)
{
    char buf[600];
    buf[0] = '\t';
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + 1, sizeof buf - 1, fmt, ap);
    va_end(ap);
    z51_out_line(r, buf);
}

void z51_label(Z51 *r, const char *l)
{
    char buf[300];
    snprintf(buf, sizeof buf, "%s:", l);
    z51_out_line(r, buf);
}

const char *z51_new_label(Z51 *r)
{
    return z51_strf(r, "%s.@%d", r->cur->s->label, ++r->nlabels);
}

/* the source line the next code comes from (a line of the current unit), as a comment */
void z51_at_line(Z51 *r, int line)
{
    Z51SourcePos p = z51_unit_pos(r, r->unit, line);
    if (r->inl) {
        p.copy = r->inl_copy;
    }
    r->at = p;
    if (p.file == r->last_comment.file && p.line == r->last_comment.line) {
        return;
    }
    r->last_comment = p;
    char text[200], buf[260];
    z51_line_text(r, p.file, p.line, text, sizeof text);
    snprintf(buf, sizeof buf, "; %d: %s", p.line, text);
    z51_out_line(r, buf);
}

/* ---------------------------------------------------------------- places */

/* The address a pointer to f holds: its label; on the 6502 its .@via entry when a parameter is
 * in memory (a call through a pointer gives them in registers, D-129) */
const char *z51_fn_entry(Z51 *r, const Z51Fn *f)
{
    return z51_m6_via(r, f) ? z51_strf(r, "%s.@via", f->s->label) : f->s->label;
}

bool z51_bank0_const(const Z51 *r, const Z51Node *e)
{
    for (;;) {   /* (to the place: through *(*T)&x and ((*T)&x)[k] too) */
        const Z51Node *p = e->kind == Z51_N_DEREF || e->kind == Z51_N_INDEX ? e->a : NULL;
        while (p && p->kind == Z51_N_CAST) {
            p = p->a;
        }
        if (p && p->kind == Z51_N_ADDR && (e->kind == Z51_N_DEREF ||
                                           z51_kind_of(r, e->a->type) != Z51_TY_ARRAY)) {
            e = p->a;
        } else if (e->kind == Z51_N_FIELD || e->kind == Z51_N_CAST ||
                   (e->kind == Z51_N_INDEX && z51_kind_of(r, e->a->type) == Z51_TY_ARRAY)) {
            e = e->a;
        } else {
            break;
        }
    }
    const Z51Sym *s = e->kind == Z51_N_NAME ? e->sym : NULL;
    return s && z51_banks_apart(r) && r->cur && z51_fn_bank(r->cur) >= 0 &&
           s->kind != Z51_S_FN && s->readonly && !s->at && z51_sym_bank(s) < 0;
}

bool z51_bank_reaches(Z51 *r, const Z51Node *e)
{
    if (r->far_ptrs || !z51_bank0_const(r, e)) {   /* (far: the pointer has its bank) */
        return true;
    }
    if (r->told_unit != r->unit || r->told_line != e->line || r->told_col != e->col) {
        r->told_unit = r->unit, r->told_line = e->line, r->told_col = e->col;   /* (once) */
        z51_err_at(r, e->line, e->col,
                   "the code of bank %d reads bank 0's constants by name (an element by an "
                   "index), not through their address: on the SNES its pointers are "
                   "its own bank's (--pointers far: pointers of 3 bytes, their bank too)",
                   z51_fn_bank(r->cur));
    }
    return false;
}

/* ---- far pointers' banks (D-142) */

int z51_code_bank(const Z51 *r)
{
    int b = r->cur ? z51_fn_bank(r->cur) : -1;
    return b < 0 ? 0 : b;
}

int z51_number_bank(const Z51 *r, int32_t v)
{
    return (v & 0xFFFF) >= 0x8000 ? z51_code_bank(r) : 0;
}

int z51_place_bank(Z51 *r, Z51Node *e)
{
    while (e->kind == Z51_N_FIELD || e->kind == Z51_N_CAST ||
           (e->kind == Z51_N_INDEX && z51_kind_of(r, e->a->type) == Z51_TY_ARRAY)) {
        e = e->a;
    }
    switch (e->kind) {
    case Z51_N_NAME: {
        const Z51Sym *s = e->sym;
        return s && s->kind != Z51_S_FN && s->readonly && z51_sym_bank(s) > 0 ? z51_sym_bank(s)
                                                                              : 0;
    }
    case Z51_N_STR:
    case Z51_N_LIT:
    case Z51_N_ARRAY: return z51_data_bank(r, z51_data_label(r, e));
    case Z51_N_DEREF: {
        const Z51Node *a = e->a->kind == Z51_N_CAST ? e->a->a : e->a;
        return a->kind == Z51_N_NUM ? z51_number_bank(r, a->value) : 0;
    }
    }
    return 0;
}

static bool fixed_pointee(Z51 *r, Z51Node *p, const char **base, int32_t *off);

/* an address the assembler knows: label + offset */
bool z51_fixed(Z51 *r, Z51Node *e, const char **base, int32_t *off)
{
    switch (e->kind) {
    case Z51_N_NAME:
        if (e->sym && e->sym->kind == Z51_S_FN) {
            return *base = z51_fn_entry(r, e->sym->f), *off = 0, true; /* a function's address */
        }
        if (!e->sym || (e->sym->kind != Z51_S_VAR && !e->sym->readonly)) {
            return false;
        }
        *base = e->sym->label, *off = 0;
        e->sym->needed = true;
        return true;
    case Z51_N_STR: *base = z51_data_label(r, e), *off = 0; return true;
    case Z51_N_LIT:
    case Z51_N_ARRAY:
        if (!e->constant) {
            return false;
        }
        *base = z51_data_label(r, e), *off = 0;
        return true;
    case Z51_N_FIELD:
        if (z51_kind_of(r, e->a->type) != Z51_TY_STRUCT || !z51_fixed(r, e->a, base, off)) {
            return false;
        }
        *off += e->f->off;
        return true;
    case Z51_N_INDEX:
        if (e->b->kind != Z51_N_NUM ||
            (z51_kind_of(r, e->a->type) == Z51_TY_ARRAY ? !z51_fixed(r, e->a, base, off)
                                                         : !fixed_pointee(r, e->a, base, off))) {
            return false;
        }
        *off += e->b->value * z51_size_of(r, e->type);
        return true;
    case Z51_N_DEREF: return fixed_pointee(r, e->a, base, off);
    }
    return false;
}

/* where pointer p points when the assembler knows it: a number's address (mem[n], *(*T)n), a
 * place's (*(*T)&x, ((*T)&x)[k]: x's bytes) */
static bool fixed_pointee(Z51 *r, Z51Node *p, const char **base, int32_t *off)
{
    while (p->kind == Z51_N_CAST) {
        p = p->a;
    }
    if (p->kind == Z51_N_NUM) {
        *base = z51_strf(r, "%d", (int)(p->value & 0xFFFF)), *off = 0;
        return true;
    }
    return p->kind == Z51_N_ADDR && z51_fixed(r, p->a, base, off);
}

const char *z51_addr_text(Z51 *r, const char *base, int32_t off)
{
    return off ? z51_strf(r, "%s+%d", base, (int)off) : base;
}

/* a number or a variable (an element, a field) at an address the assembler knows */
bool z51_is_simple(Z51 *r, Z51Node *e)
{
    const char *b;
    int32_t o;
    if (e->kind == Z51_N_NUM) {
        return true;
    }
    return !z51_is_agg(r, e->type) && e->kind != Z51_N_STR && z51_fixed(r, e, &b, &o);
}

const char *z51_ref(Z51 *r, Z51Node *e)
{
    const char *b;
    int32_t o;
    z51_fixed(r, e, &b, &o);
    return z51_addr_text(r, b, o);
}

void z51_add_hl(Z51 *r, int32_t k)
{
    k &= 0xFFFF;
    if (!k) {
        return;
    }
    if (k <= 3 || k >= 0xFFFD) {
        for (int32_t n = k <= 3 ? k : 0x10000 - k; n > 0; n--) {
            z51_emit(r, k <= 3 ? "inc hl" : "dec hl");
        }
        return;
    }
    z51_emit(r, "ld de,%d", (int)k);
    z51_emit(r, "add hl,de");
}

/* HL = the address of a place */
void z51_gen_addr(Z51 *r, Z51Node *e)
{
    const char *b;
    int32_t o;
    if (z51_fixed(r, e, &b, &o)) {
        z51_emit(r, "ld hl,%s", z51_addr_text(r, b, o));
        return;
    }
    switch (e->kind) {
    case Z51_N_NAME: /* the element of a for ... in */
        z51_emit(r, "ld hl,(%s)", e->sym->label);
        return;
    case Z51_N_FIELD:
        z51_gen_addr(r, e->a);
        z51_add_hl(r, e->f->off);
        return;
    case Z51_N_DEREF: z51_gen_word(r, e->a); return;
    case Z51_N_INDEX: {
        Z51Node *a = e->a, *i = e->b;
        int size = z51_size_of(r, e->type);
        bool arr = z51_kind_of(r, a->type) == Z51_TY_ARRAY;
        if (i->kind == Z51_N_NUM) {
            if (arr) {
                z51_gen_addr(r, a);
            } else {
                z51_gen_word(r, a);
            }
            z51_add_hl(r, i->value * size);
            return;
        }
        bool bf = arr && z51_fixed(r, a, &b, &o);
        /* a page-aligned array of bytes and a byte index: H is the page, L the index */
        if (bf && !o && size == 1 && i->type == Z51_T_BYTE && a->kind == Z51_N_NAME &&
            a->sym->align >= 256 && z51_size_of(r, a->type) <= 256) {
            z51_gen_byte(r, i);
            z51_emit(r, "ld l,a");
            z51_emit(r, "ld h,%s>>8", b);
            return;
        }
        /* bytes at a fixed address and a byte index: the address through A alone (no DE) */
        if (bf && size == 1 && i->type == Z51_T_BYTE) {
            const char *base = z51_addr_text(r, b, o);
            z51_gen_byte(r, i);
            z51_emit(r, "add a,(%s)&255", base);
            z51_emit(r, "ld l,a");
            z51_emit(r, "adc a,(%s)>>8", base);
            z51_emit(r, "sub l");
            z51_emit(r, "ld h,a");
            return;
        }
        /* a pointer in a variable: the index first, then the pointer straight into DE (no stack) */
        bool pv = !arr && !bf && z51_is_simple(r, a) && a->kind != Z51_N_NUM;
        if (!bf && !pv) {
            if (arr) {
                z51_gen_addr(r, a);
            } else {
                z51_gen_word(r, a);
            }
            z51_emit(r, "push hl");
        }
        if (i->type == Z51_T_BYTE) {
            z51_gen_byte(r, i);
            z51_emit(r, "ld l,a");
            z51_emit(r, "ld h,0");
        } else {
            z51_gen_word(r, i);
        }
        z51_word_mul_const(r, size);
        if (bf) {
            z51_emit(r, "ld de,%s", z51_addr_text(r, b, o));
        } else if (pv) {
            z51_emit(r, "ld de,(%s)", z51_ref(r, a));
        } else {
            z51_emit(r, "pop de");
        }
        z51_emit(r, "add hl,de");
        return;
    }
    }
}

/* an address made without A (and without DE when *de comes back false): ld hl,(p), inc hl... */
bool z51_addr_cheap(Z51 *r, Z51Node *e, bool *de)
{
    const char *b;
    int32_t o;
    if (z51_fixed(r, e, &b, &o)) {
        return true;
    }
    switch (e->kind) {
    case Z51_N_DEREF: return z51_is_simple(r, e->a);
    case Z51_N_FIELD:
        if (!z51_addr_cheap(r, e->a, de)) {
            return false;
        }
        if (e->f->off > 3) {
            *de = true;
        }
        return true;
    case Z51_N_INDEX:
        if (e->b->kind != Z51_N_NUM) {
            return false;
        }
        if (z51_kind_of(r, e->a->type) == Z51_TY_ARRAY ? !z51_addr_cheap(r, e->a, de)
                                                       : !z51_is_simple(r, e->a)) {
            return false;
        }
        if (e->b->value * z51_size_of(r, e->type) > 3) {
            *de = true;
        }
        return true;
    }
    return false;
}

void z51_load_byte(Z51 *r, Z51Node *e)
{
    if (z51_is_simple(r, e)) {
        z51_emit(r, "ld a,(%s)", z51_ref(r, e));
    } else {
        z51_gen_addr(r, e), z51_emit(r, "ld a,(hl)");
    }
}

void z51_load_word(Z51 *r, Z51Node *e)
{
    if (z51_is_simple(r, e)) {
        z51_emit(r, "ld hl,(%s)", z51_ref(r, e));
    } else {
        z51_gen_addr(r, e), z51_emit(r, "ld a,(hl)"), z51_emit(r, "inc hl"),
            z51_emit(r, "ld h,(hl)"), z51_emit(r, "ld l,a");
    }
}

bool z51_is_place_kind(const Z51Node *e)
{
    return e->kind == Z51_N_NAME || e->kind == Z51_N_INDEX || e->kind == Z51_N_DEREF ||
           (e->kind == Z51_N_FIELD && e->f && e->f->width == 0);
}

/* ---------------------------------------------------------------- bits fields */

/* a bits field in A, its first bit at bit 0 (a field inside one byte of the container) */
bool z51_bits_in_byte(Z51 *r, Z51Node *e, int *off)
{
    const Z51Field *f = e->f;
    Z51Node *c = e->a;
    bool word = z51_size_of(r, c->type) == 2;
    int o = f->off;
    if (word && !(o + f->width <= 8 || o >= 8)) {
        return false;
    }
    int half = word && o >= 8;
    if (half) {
        o -= 8;
    }
    if (z51_is_simple(r, c)) {
        z51_emit(r, "ld a,(%s%s)", z51_ref(r, c), half ? "+1" : "");
    } else if (word) {
        z51_gen_word(r, c), z51_emit(r, half ? "ld a,h" : "ld a,l");
    } else {
        z51_gen_byte(r, c);
    }
    *off = o;
    return true;
}

void z51_gen_bits_field(Z51 *r, Z51Node *e)
{
    const Z51Field *f = e->f;
    int off;
    int32_t mask = (int32_t)((1u << f->width) - 1);
    if (!z51_bits_in_byte(r, e, &off)) { /* across the two bytes of a word */
        z51_gen_word(r, e->a);
        for (int i = 0; i < f->off; i++) {
            z51_emit(r, "srl h"), z51_emit(r, "rr l");
        }
        z51_emit(r, "ld a,h"), z51_emit(r, "and %d", (int)(mask >> 8)), z51_emit(r, "ld h,a");
        z51_emit(r, "ld a,l"), z51_emit(r, "and %d", (int)(mask & 0xFF)), z51_emit(r, "ld l,a");
        if (e->type != Z51_T_WORD) {
            z51_emit(r, "ld a,l");
        }
        return;
    }
    if (off <= 4) {
        for (int i = 0; i < off; i++) {
            z51_emit(r, "rrca");
        }
    } else {
        for (int i = off; i < 8; i++) {
            z51_emit(r, "rlca");
        }
    }
    if (off + f->width < 8 || off) {
        z51_emit(r, "and %d", (int)(mask & 0xFF));
    }
    if (e->type == Z51_T_WORD) {
        z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
    }
}
