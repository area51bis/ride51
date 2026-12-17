/*
 * z51/z51_m6502_expr.c - The 6502's code (D-129): operands and places, values, conditions,
 * calls and the built-in functions.
 *
 * A byte is worked out in A, a word straight into a place of two bytes (its low byte first):
 * each of its operations a byte at a time, the carry going from the low to the high one. What
 * an instruction can read without code first is an operand (a number, an address, a variable,
 * a fixed element or field; an element of bytes by X; *p through a pointer in the zero page by
 * Y). Values that wait while another is worked out go in the zero page's temporaries (@t, the
 * interrupt's @it: an expression's take the next bytes, given back after it), or on the stack
 * when a call comes between (a call may use any temporary). A function's result is in A, a
 * word's high byte in X.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <stdio.h>
#include <string.h>

static void word_to(Z51 *r, Z51Node *e, const Z51M6Op *dst);
static void bits_read(Z51 *r, Z51Node *e, const Z51M6Op *dst);
static bool bits_in_byte(Z51 *r, const Z51Node *e, int *k, int *off);
static void container_byte(Z51 *r, Z51Node *e, int k);
static void call(Z51 *r, Z51Node *e);
static void builtin(Z51 *r, Z51Node *e, const Z51M6Op *dst);
static void far_to(Z51 *r, Z51Node *e, const Z51M6Op *dst);
static void far_axy(Z51 *r, Z51Node *e);
static int imm_bank(Z51 *r, Z51Node *e);
static Z51Node *far_under(const Z51 *r, Z51Node *e);
static void ptr_to(Z51 *r, Z51Node *e, const Z51M6Op *dst);

/* ---------------------------------------------------------------- the code's lines */

#define EMIT z51_emit

static Z51M6Op mem(const char *base, int32_t off)
{
    return (Z51M6Op){ Z51_M6_MEM, base, off, false, NULL };
}

static Z51M6Op imm(int32_t value)
{
    return (Z51M6Op){ Z51_M6_IMM, NULL, value, false, NULL };
}

/* The temporaries of the code being made: the interrupt's own (it comes in the middle of any
 * other code) */
static bool in_interrupt(const Z51 *r)
{
    return r->cur && r->cur->reach == 2;
}

const char *z51_m6_far_label(Z51 *r, Z51Fn *f)
{
    int i = in_interrupt(r), bank = z51_fn_bank(f);
    if (!z51_banks_apart(r)) {
        f->m6_far |= 1 << i;
        return z51_strf(r, "@%sfar.%s", i ? "i" : "", f->s->label);
    }
    if (bank >= 0) {   /* (the stub's only the stack's: one for both) */
        f->m6_far |= 1;
        return z51_strf(r, "0x%02X0000+@far.%s", bank, f->s->label);
    }
    f->m6_far |= 4;
    return z51_strf(r, "@near.%s", f->s->label);
}

void z51_m6_far_call(Z51 *r, Z51Fn *f)
{
    EMIT(r, "%s %s", z51_banks_apart(r) ? "jsl" : "jsr", z51_m6_far_label(r, f));
}

Z51M6Op z51_m6_temp(Z51 *r, int n)
{
    int i = in_interrupt(r);
    Z51M6Op t = mem(i ? "@it" : "@t", r->m6_tmp);
    r->m6_tmp += n;
    if (r->m6_tmp > r->m6_tmax[i]) {
        r->m6_tmax[i] = r->m6_tmp;
    }
    return t;
}

void z51_m6_free(Z51 *r, int n)
{
    r->m6_tmp -= n;
}

/* The pointer the code reaches memory through, the interrupt's own. */
static Z51M6Op pointer(const Z51 *r)
{
    return mem(in_interrupt(r) ? "@ip" : "@ptr", 0);
}

/* Byte k of an operand as an instruction writes it. */
const char *z51_m6_text(Z51 *r, const Z51M6Op *o, int k)
{
    if (o->narrow && k > 0) {
        return "#0";
    }
    switch (o->kind) {
    case Z51_M6_IMM:
        if (!o->base) {
            return z51_strf(r, "#%d", (int)((o->value >> (8 * k)) & 0xFF));
        }
        return z51_strf(r, "#%s(%s)", k ? ">" : "<", z51_addr_text(r, o->base, o->value));
    case Z51_M6_MEM: return z51_strf(r, "%s%s", o->far ? "f:" : "",
                                     z51_addr_text(r, o->base, o->value + k));
    case Z51_M6_MEMX:
        return z51_strf(r, "%s%s,x", o->far ? "f:" : "", z51_addr_text(r, o->base, o->value + k));
    case Z51_M6_PTR: return z51_strf(r, r->far_ptrs ? "[%s],y" : "(%s),y", o->base);
    }
    return "";
}

/* `mn` on byte k of o: X loaded at its first byte (on the 65816 a word's index: X of 16 bits
 * loaded at each byte, 8 bits again after it), Y at each (the pointer's offset). LDX of a long
 * operand (it has no such form) through A, A kept (the flags A's). */
void z51_m6_use(Z51 *r, const char *mn, const Z51M6Op *o, int k)
{
    if (o->kind == Z51_M6_MEMX && o->xw) {   /* (X of 16 bits for this instruction only) */
        EMIT(r, "rep #0x10"), EMIT(r, "ldx %s", o->xw);
        EMIT(r, "%s %s", mn, z51_m6_text(r, o, k)), EMIT(r, "sep #0x10");
        return;
    }
    if (o->kind == Z51_M6_MEMX && o->x && k == 0) {
        EMIT(r, "ldx %s", o->x);
    }
    if (o->kind == Z51_M6_PTR && !(o->narrow && k > 0)) {
        EMIT(r, "ldy #%d", (int)(o->value + k));
    }
    if (o->far && !strcmp(mn, "ldx") && !(o->narrow && k > 0)) {
        EMIT(r, "pha"), EMIT(r, "lda %s", z51_m6_text(r, o, k)), EMIT(r, "tax"), EMIT(r, "pla");
        return;
    }
    EMIT(r, "%s %s", mn, z51_m6_text(r, o, k));
}

/* Whether e makes a call (a function's, not the runtime's: the runtime keeps the
 * temporaries). */
bool z51_m6_has_call(const Z51Node *e)
{
    if (!e) {
        return false;
    }
    if (e->kind == Z51_N_CALL && !e->builtin) {
        return true;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (z51_m6_has_call(e->args[i])) {
            return true;
        }
    }
    return z51_m6_has_call(e->a) || z51_m6_has_call(e->b);
}

static bool is_zero_page(const Z51 *r, const Z51Sym *s)
{
    return s && s->local && !s->at && r->fast_locals;
}

/* ---------------------------------------------------------------- operands */

/* What an instruction reads of e without code before it: false when e needs some. */
bool z51_m6_operand(Z51 *r, Z51Node *e, Z51M6Op *o)
{
    const char *b;
    int32_t off;
    switch (e->kind) {
    case Z51_N_NUM: *o = imm(e->value); return true;
    case Z51_N_STR: *o = (Z51M6Op){ Z51_M6_IMM, z51_data_label(r, e), 0, false, NULL }; return true;
    case Z51_N_ADDR:
    case Z51_N_DECAY:
        if (!z51_fixed(r, e->a, &b, &off)) {
            return false;
        }
        *o = (Z51M6Op){ Z51_M6_IMM, z51_bank_reaches(r, e->a) ? b : "0", off, false, NULL };
        return true;
    case Z51_N_NAME:
        if (e->sym && e->sym->kind == Z51_S_FN) {
            *o = (Z51M6Op){ Z51_M6_IMM, z51_fn_entry(r, e->sym->f), 0, false, NULL };
            return true;
        }
        break;
    case Z51_N_CAST: return z51_m6_operand(r, e->a, o);
    case Z51_N_WIDEN:
        if (e->op || e->a->type == Z51_T_SBYTE || !z51_m6_operand(r, e->a, o)) {
            return false;
        }
        if (o->kind == Z51_M6_IMM && !o->base) {
            o->value &= 0xFF;
        } else {
            o->narrow = true;
        }
        return true;
    case Z51_N_FIELD:
        if (e->f->width) {
            return false;
        }
        break;
    }
    if (z51_is_agg(r, e->type) || !z51_fixed(r, e, &b, &off)) {
        return false;
    }
    *o = mem(b, off);
    o->far = z51_bank0_const(r, e);
    return true;
}

/* an index that is a byte: the byte, or a word's made of a byte (zero-extended) and a number
 * of 0-255 ((word)i + k, k + (word)i): the byte, the number in *k; NULL otherwise */
static Z51Node *byte_index(Z51Node *i, int32_t *k)
{
    *k = 0;
    if (i->type == Z51_T_BYTE) {
        return i;
    }
    Z51Node *n = NULL, *x = i;
    if (i->kind == Z51_N_BIN && i->op == '+' && i->type == Z51_T_WORD) {
        n = i->b->kind == Z51_N_NUM ? i->b : i->a->kind == Z51_N_NUM ? i->a : NULL;
        x = n == i->b ? i->a : i->b;
        if (!n || n->value < 0 || n->value > 255) {
            return NULL;
        }
    }
    if (x->kind != Z51_N_WIDEN || x->op || x->a->type != Z51_T_BYTE) {
        return NULL;
    }
    *k = n ? n->value : 0;
    return x->a;
}

/* a word's index: the word, a number of 0-32767 added to it in *plus (i + k, k + i); NULL when
 * it is no word (a byte's: by X of 8 bits) */
static Z51Node *word_index(Z51Node *i, int32_t *plus)
{
    *plus = 0;
    if (i->type != Z51_T_WORD) {
        return NULL;
    }
    if (i->kind == Z51_N_BIN && i->op == '+') {
        Z51Node *n = i->b->kind == Z51_N_NUM ? i->b : i->a->kind == Z51_N_NUM ? i->a : NULL;
        if (n && n->value >= 0 && n->value < 0x8000) {
            *plus = n->value;
            return n == i->b ? i->a : i->b;
        }
    }
    return i;
}

/* A place's operand, the code that reaches it made first (it may change A: `keep_a` keeps A
 * on the stack meanwhile). Elements of bytes at a fixed address by X; through a pointer by Y,
 * the pointer the variable's own in the zero page, else copied to @ptr. */
void z51_m6_place(Z51 *r, Z51Node *e, Z51M6Op *o, bool keep_a)
{
    const char *b;
    int32_t off;
    if (z51_m6_operand(r, e, o)) {
        return;
    }
    switch (e->kind) {
    case Z51_N_FIELD:   /* (p->f: the check made it (*p).f) */
        z51_m6_place(r, e->a, o, keep_a);
        o->value += e->f->off;
        return;
    case Z51_N_DEREF: {
        Z51M6Op p;
        if (z51_m6_operand(r, e->a, &p) && p.kind == Z51_M6_MEM && e->a->kind == Z51_N_NAME &&
            is_zero_page(r, e->a->sym)) {
            *o = (Z51M6Op){ Z51_M6_PTR, z51_m6_text(r, &p, 0), 0, false, NULL };
            return;
        }
        Z51M6Op ptr = pointer(r);
        if (keep_a) {
            EMIT(r, "pha");
        }
        ptr_to(r, e->a, &ptr);
        if (keep_a) {
            EMIT(r, "pla");
        }
        *o = (Z51M6Op){ Z51_M6_PTR, ptr.base, 0, false, NULL };
        return;
    }
    case Z51_N_INDEX: {
        Z51Node *a = e->a, *i = e->b;
        int size = z51_size_of(r, e->type);
        bool arr = z51_kind_of(r, a->type) == Z51_TY_ARRAY;
        if (i->kind == Z51_N_NUM) {
            if (arr) {
                z51_m6_place(r, a, o, keep_a);
            } else {
                z51_m6_place(r, z51_synth(r, Z51_N_DEREF, a, e->type), o, keep_a);
            }
            o->value += i->value * size;
            return;
        }
        /* bytes at a fixed address: by X; elements of a power of two's bytes too in an array of
         * 256 bytes or fewer (its index times the size a byte: a struct's fields by X). A word's
         * index made of a byte and a number ((word)i + k) is the byte's, the number's elements
         * in the address (never past 255: no byte wraps) */
        Z51M6Op io;
        int places = 0;
        while (places < 7 && (1 << places) < size) {
            places++;
        }
        int32_t add = 0;
        Z51Node *bi = byte_index(i, &add);
        if (arr && z51_fixed(r, a, &b, &off) && bi && size == 1 << places &&
            (size == 1 || z51_size_of(r, a->type) <= 256)) {
            i = bi, off += add * size;
            *o = (Z51M6Op){ Z51_M6_MEMX, b, off, false, NULL, z51_bank0_const(r, a) };
            if (size == 1 && z51_m6_operand(r, i, &io) && io.kind != Z51_M6_MEMX && !io.far) {
                o->x = z51_m6_text(r, &io, 0);
                return;
            }
            if (keep_a) {
                EMIT(r, "pha");
            }
            z51_m6_byte(r, i);
            for (int k = 0; k < places; k++) {
                EMIT(r, "asl a");
            }
            EMIT(r, "tax");
            if (keep_a) {
                EMIT(r, "pla");
            }
            return;
        }
        /* on the 65816 an index of 16 bits by X of 16 bits, at a fixed address: the index's
         * word (times the size, in the pointer's place, as the address would be; a number
         * added to it in the address) */
        int32_t plus = 0;
        Z51Node *wi = word_index(i, &plus);
        if (r->profile->cpu == Z51_CPU_65816 && arr && wi && size == 1 << places &&
            z51_fixed(r, a, &b, &off)) {
            Z51M6Op xo;
            if (size > 1 || !z51_m6_operand(r, wi, &xo) || xo.kind != Z51_M6_MEM || xo.far) {
                Z51Node *scaled = wi;
                if (size > 1) {
                    scaled = z51_synth(r, Z51_N_BIN, wi, Z51_T_WORD);
                    scaled->op = Z51_OP_SHL, scaled->b = z51_num(r, places, Z51_T_BYTE);
                }
                xo = mem(pointer(r).base, 0);
                if (keep_a) {
                    EMIT(r, "pha");
                }
                word_to(r, scaled, &xo);
                if (keep_a) {
                    EMIT(r, "pla");
                }
            }
            *o = (Z51M6Op){ Z51_M6_MEMX, b, off + plus * size, false, NULL, z51_bank0_const(r, a),
                            z51_strf(r, "%s", z51_m6_text(r, &xo, 0)) };
            return;
        }
        /* else its address: the pointer (or the array's), plus the index times the size */
        Z51M6Op ptr = pointer(r);
        Z51Node *base = arr ? z51_synth(r, Z51_N_ADDR, a, z51_ptr_to(r, e->type)) : a;
        Z51Node *scaled = i;
        if (z51_byte_like(r, i->type)) {
            scaled = z51_synth(r, Z51_N_WIDEN, i, Z51_T_WORD);
            scaled->op = i->type == Z51_T_SBYTE ? 's' : 0;
        }
        if (size > 1) {
            Z51Node *n = z51_synth(r, Z51_N_BIN, scaled, Z51_T_WORD);
            n->op = '*', n->b = z51_num(r, size, Z51_T_WORD);
            scaled = n;
        }
        Z51Node *sum = z51_synth(r, Z51_N_BIN, base, r->far_ptrs ? base->type : Z51_T_WORD);
        sum->op = '+', sum->b = scaled;
        if (keep_a) {
            EMIT(r, "pha");
        }
        ptr_to(r, sum, &ptr);
        if (keep_a) {
            EMIT(r, "pla");
        }
        *o = (Z51M6Op){ Z51_M6_PTR, ptr.base, 0, false, NULL };
        return;
    }
    default: break;
    }
    /* a value that is no place (a call's): worked out into a temporary */
    Z51M6Op t = z51_m6_temp(r, 3);
    if (keep_a) {
        EMIT(r, "pha");
    }
    if (z51_is_far(r, e->type)) {
        far_to(r, e, &t);
    } else if (z51_word_like(r, e->type)) {
        word_to(r, e, &t);
    } else {
        z51_m6_byte(r, e);
        EMIT(r, "sta %s", z51_m6_text(r, &t, 0));
    }
    if (keep_a) {
        EMIT(r, "pla");
    }
    z51_m6_free(r, 3);   /* (read right after) */
    *o = t;
}

/* ---------------------------------------------------------------- bytes */

static const struct {
    int op;
    const char *mn;
    bool carry_in;     /* clc (adc) or sec (sbc) first */
    bool commutes;
} BYTE_OPS[] = {
    { '+', "adc", true, true },  { '-', "sbc", true, false }, { '&', "and", false, true },
    { '|', "ora", false, true }, { '^', "eor", false, true },
};

static int byte_op(int op)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(BYTE_OPS); i++) {
        if (BYTE_OPS[i].op == op) {
            return (int)i;
        }
    }
    return -1;
}

/* A = L, `ro` what R is read through (an operand, or a temporary of `*taken` bytes): R worked
 * out first when it needs code, kept in a temporary (or on the stack round a call in L). */
static void byte_pair(Z51 *r, Z51Node *L, Z51Node *R, Z51M6Op *ro, int *taken)
{
    *taken = 0;
    if (z51_m6_operand(r, R, ro)) {
        z51_m6_byte(r, L);
        return;
    }
    if (!z51_m6_has_call(L)) {
        z51_m6_byte(r, R);
        *ro = z51_m6_temp(r, 1), *taken = 1;
        EMIT(r, "sta %s", z51_m6_text(r, ro, 0));
        z51_m6_byte(r, L);
        return;
    }
    z51_m6_byte(r, R);
    EMIT(r, "pha");
    z51_m6_byte(r, L);
    *ro = z51_m6_temp(r, 1), *taken = 1;
    EMIT(r, "tax"), EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, ro, 0)), EMIT(r, "txa");
}

/* A = 0 or FFh by A's sign bit (a signed byte's high byte) */
static void sign_of_a(Z51 *r)
{
    EMIT(r, "cmp #128"), EMIT(r, "lda #0"), EMIT(r, "sbc #0"), EMIT(r, "eor #255");
}

/* A shifted n places (A's sign kept for a signed byte to the right) */
static void shift_a(Z51 *r, int op, int n, bool sgn)
{
    if (n >= 8 && !(op == Z51_OP_SHR && sgn)) {
        EMIT(r, "lda #0");
        return;
    }
    for (int i = 0; i < n && i < 8; i++) {
        if (op == Z51_OP_SHL) {
            EMIT(r, "asl a");
        } else if (sgn) {
            EMIT(r, "cmp #128"), EMIT(r, "ror a");
        } else {
            EMIT(r, "lsr a");
        }
    }
}

/* A constant's bits: the highest one's place, how many */
/* x * c as Horner's way: from the highest digit (x), each lower one a shift and then x added
 * (1), taken away (-1) or nothing (0). The digits the binary ones or the non-adjacent form
 * (7 = 8 - 1: three shifts and one sbc, not two adds), whichever costs less by a shift's and
 * an add's bytes. */
typedef struct Digits {
    int top;          /* the highest digit's place */
    signed char d[18];
    int cost;         /* the shifts' and the adds' bytes */
} Digits;

static void digits_of(int c, int shift, int add, Digits *out)
{
    Digits forms[2];
    memset(forms, 0, sizeof forms);
    for (int f = 0; f < 2; f++) {   /* 0: binary; 1: non-adjacent */
        Digits *g = &forms[f];
        int v = c, ops = -1;
        g->top = -1;
        for (int b = 0; v && b < 18; b++, v >>= 1) {
            int d = !(v & 1) ? 0 : f == 0 ? 1 : 2 - (v & 3);
            v -= d, g->d[b] = (signed char)d;
            if (d) {
                g->top = b, ops++;
            }
        }
        g->cost = g->top * shift + ops * add;
    }
    *out = forms[1].cost < forms[0].cost ? forms[1] : forms[0];
}

/* Whether x * c is made inline rather than by the runtime's: its bytes against the call's
 * (ldx, jsr: 5), by B-10's mode (the inline way is always faster) */
static bool times_inline(const Z51 *r, int c)
{
    static const int MOST[] = { 16, 255, 5 };   /* by Z51Optimize */
    Digits g;
    digits_of(c, 1, 3, &g);
    return 2 + g.cost <= MOST[r->optimize];
}

/* The same for a word (a word's shift 4 bytes, its add 13; the call's arguments and jsr about
 * 20) */
static bool times_word_inline(const Z51 *r, int c)
{
    static const int MOST[] = { 32, 255, 0 };   /* by Z51Optimize */
    Digits g;
    digits_of(c, 4, 13, &g);
    return 8 + g.cost <= MOST[r->optimize];
}

/* A = L * c (x kept in a temporary) */
static void times_byte(Z51 *r, Z51Node *L, int c)
{
    Digits g;
    Z51M6Op t = z51_m6_temp(r, 1);
    digits_of(c, 1, 3, &g);
    z51_m6_byte(r, L);
    EMIT(r, "sta %s", z51_m6_text(r, &t, 0));
    for (int b = g.top - 1; b >= 0; b--) {
        EMIT(r, "asl a");
        if (g.d[b]) {
            EMIT(r, g.d[b] > 0 ? "clc" : "sec");
            EMIT(r, "%s %s", g.d[b] > 0 ? "adc" : "sbc", z51_m6_text(r, &t, 0));
        }
    }
    z51_m6_free(r, 1);
}

static void byte_binary(Z51 *r, Z51Node *e)
{
    Z51Node *L = e->a, *R = e->b;
    bool sgn = z51_is_signed(e->type);
    int k = byte_op(e->op), taken;
    Z51M6Op ro, lo;
    if (k >= 0) {
        if (BYTE_OPS[k].commutes && !z51_m6_operand(r, R, &ro) && z51_m6_operand(r, L, &lo)) {
            Z51Node *t = L;
            L = R, R = t;
        }
        byte_pair(r, L, R, &ro, &taken);
        if (BYTE_OPS[k].carry_in) {
            EMIT(r, e->op == '+' ? "clc" : "sec");
        }
        z51_m6_use(r, BYTE_OPS[k].mn, &ro, 0);
        z51_m6_free(r, taken);
        return;
    }
    switch (e->op) {
    case Z51_OP_SHL:
    case Z51_OP_SHR:
        if (R->kind == Z51_N_NUM) {
            z51_m6_byte(r, L);
            shift_a(r, e->op, (int)(R->value & 0xFF), sgn);
            return;
        } else {
            const char *loop = z51_new_label(r), *done = z51_new_label(r);
            byte_pair(r, L, R, &ro, &taken);
            z51_m6_use(r, "ldx", &ro, 0);
            if (ro.far) {   /* (X's Z) */
                EMIT(r, "cpx #0");
            }
            z51_m6_free(r, taken);
            EMIT(r, "beq %s", done);
            z51_label(r, loop);
            shift_a(r, e->op, 1, sgn);
            EMIT(r, "dex"), EMIT(r, "bne %s", loop);
            z51_label(r, done);
        }
        return;
    case '*': {
        if (L->kind == Z51_N_NUM) {
            Z51Node *t = L;
            L = R, R = t;
        }
        int n = R->kind == Z51_N_NUM ? z51_log2_exact(R->value & 0xFF) : -1;
        if (n >= 0) {
            z51_m6_byte(r, L);
            shift_a(r, Z51_OP_SHL, n, false);
            return;
        }
        if (R->kind == Z51_N_NUM && times_inline(r, (int)(R->value & 0xFF))) {
            times_byte(r, L, (int)(R->value & 0xFF));
            return;
        }
        byte_pair(r, L, R, &ro, &taken);
        z51_m6_use(r, "ldx", &ro, 0);
        z51_m6_free(r, taken);
        z51_m6_call_rt(r, "@mul8");
        return;
    }
    case '/':
    case '%': {
        int n = R->kind == Z51_N_NUM && !sgn ? z51_log2_exact(R->value & 0xFF) : -1;
        if (n >= 0) {
            z51_m6_byte(r, L);
            if (e->op == '/') {
                shift_a(r, Z51_OP_SHR, n, false);
            } else {
                EMIT(r, "and #%d", (int)((R->value - 1) & 0xFF));
            }
            return;
        }
        byte_pair(r, L, R, &ro, &taken);
        z51_m6_use(r, "ldx", &ro, 0);
        z51_m6_free(r, taken);
        z51_m6_call_rt(r, sgn ? "@div8s" : "@div8");
        if (e->op == '%') {
            EMIT(r, "txa");   /* (the remainder) */
        }
        return;
    }
    }
    CORE_ASSERT(false);   /* (the check leaves no other operation) */
}

/* A = a byte value (a bool 0 or 1) */
void z51_m6_byte(Z51 *r, Z51Node *e)
{
    Z51M6Op o;
    if (e->type == Z51_T_BOOL && e->kind != Z51_N_CALL) {
        z51_m6_bool(r, e);
        return;
    }
    if (z51_m6_operand(r, e, &o)) {
        z51_m6_use(r, "lda", &o, 0);
        return;
    }
    switch (e->kind) {
    case Z51_N_NAME:
    case Z51_N_INDEX:
    case Z51_N_DEREF:
    case Z51_N_FIELD:
        if (e->kind == Z51_N_FIELD && e->f->width) {
            bits_read(r, e, NULL);
            return;
        }
        z51_m6_place(r, e, &o, false);
        z51_m6_use(r, "lda", &o, 0);
        return;
    case Z51_N_CAST: z51_m6_byte(r, e->a); return;
    case Z51_N_UN:
        z51_m6_byte(r, e->a);
        if (e->op == '-') {
            EMIT(r, "eor #255"), EMIT(r, "clc"), EMIT(r, "adc #1");
        } else {
            EMIT(r, "eor #255");
        }
        return;
    case Z51_N_BIN: byte_binary(r, e); return;
    case Z51_N_CALL:
        if (e->builtin) {
            builtin(r, e, NULL);
            return;
        }
        call(r, e);
        switch (e->sym->f->is_inline ? Z51_R_A : e->sym->f->rreg) {   /* the result into A */
        case Z51_R_X: EMIT(r, "txa"); break;
        case Z51_R_Y: EMIT(r, "tya"); break;
        case Z51_F_CARRY: EMIT(r, "lda #0"), EMIT(r, "rol a"); break;
        case Z51_F_ZERO: EMIT(r, "php"), EMIT(r, "pla"), EMIT(r, "lsr a"), EMIT(r, "and #1"); break;
        default: break;
        }
        return;
    }
    CORE_ASSERT(false);   /* (the check leaves no other kind) */
}

/* ---------------------------------------------------------------- words */

static const char *const WORD_MN[] = { "adc", "sbc", "and", "ora", "eor" };

/* Whether writing dst may change what o reads (the same variable, or memory through a
 * pointer). */
static bool overlaps(const Z51M6Op *o, const Z51M6Op *dst)
{
    if (o->kind == Z51_M6_IMM) {
        return false;
    }
    return o->kind != Z51_M6_MEM || dst->kind != Z51_M6_MEM ||
           (!strcmp(o->base, dst->base) && o->value - dst->value < 2 &&
            dst->value - o->value < 2);
}

/* Whether byte k of o is byte k of dst (the same memory) */
static bool same_byte(const Z51M6Op *o, const Z51M6Op *dst, int k)
{
    return o->kind == Z51_M6_MEM && dst->kind == Z51_M6_MEM && !(o->narrow && k) &&
           !strcmp(o->base, dst->base) && o->value == dst->value;
}

/* Byte k of o when it is a known number, else -1 */
static int known_byte(const Z51M6Op *o, int k)
{
    if (o->narrow && k) {
        return 0;
    }
    return o->kind == Z51_M6_IMM && !o->base ? (int)((o->value >> (8 * k)) & 0xFF) : -1;
}

/* What x op v makes of byte b of a word x for a known v: -1 x itself, 0-255 that number, -2
 * neither (a low byte's + 0 and - 0 leave the carry as it was set) */
static int byte_with(int op, int v, int b)
{
    static const struct {
        int op, v, result;
        bool low;
    } RULES[] = {
        { '&', 0, 0, false },    { '&', 255, -1, false }, { '|', 0, -1, false },
        { '|', 255, 255, false }, { '^', 0, -1, false },  { '+', 0, -1, true },
        { '-', 0, -1, true },
    };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(RULES); i++) {
        if (RULES[i].op == op && RULES[i].v == v && (!RULES[i].low || b == 0)) {
            return RULES[i].result;
        }
    }
    return -2;
}

/* dst = o (two bytes); dst NULL: A and X */
static void copy_word(Z51 *r, const Z51M6Op *o, const Z51M6Op *dst)
{
    if (!dst) {   /* (X the index of MEMX: the low byte kept in Y meanwhile) */
        if (o->kind == Z51_M6_PTR) {
            z51_m6_use(r, "lda", o, 1), EMIT(r, "tax"), z51_m6_use(r, "lda", o, 0);
        } else if (o->kind == Z51_M6_MEMX || o->far) {   /* (no LDX long) */
            z51_m6_use(r, "lda", o, 0), EMIT(r, "tay");
            z51_m6_use(r, "lda", o, 1), EMIT(r, "tax"), EMIT(r, "tya");
        } else {
            EMIT(r, "ldx %s", z51_m6_text(r, o, 1)), EMIT(r, "lda %s", z51_m6_text(r, o, 0));
        }
        return;
    }
    for (int k = 0; k < 2; k++) {
        if (same_byte(o, dst, k)) {
            continue;   /* (already there) */
        }
        if (k == 1 && o->kind == Z51_M6_IMM && !o->base && !o->narrow &&
            ((o->value >> 8) & 0xFF) == (o->value & 0xFF)) {
            EMIT(r, "sta %s", z51_m6_text(r, dst, 1));   /* (both bytes the same) */
            continue;
        }
        z51_m6_use(r, "lda", o, k);
        EMIT(r, "sta %s", z51_m6_text(r, dst, k));
    }
}

/* dst shifted n places (in place; a signed word's sign kept to the right) */
static void shift_word(Z51 *r, const Z51M6Op *dst, int op, int n, bool sgn)
{
    const char *lo = z51_m6_text(r, dst, 0), *hi = z51_m6_text(r, dst, 1);
    if (n >= 8 && !(op == Z51_OP_SHR && sgn)) {
        if (op == Z51_OP_SHL) {
            EMIT(r, "lda %s", lo), EMIT(r, "sta %s", hi), EMIT(r, "lda #0"), EMIT(r, "sta %s", lo);
            for (int i = 8; i < n && i < 16; i++) {
                EMIT(r, "asl %s", hi);
            }
        } else {
            EMIT(r, "lda %s", hi), EMIT(r, "sta %s", lo), EMIT(r, "lda #0"), EMIT(r, "sta %s", hi);
            for (int i = 8; i < n && i < 16; i++) {
                EMIT(r, "lsr %s", lo);
            }
        }
        return;
    }
    for (int i = 0; i < n && i < 16; i++) {
        if (op == Z51_OP_SHL) {
            EMIT(r, "asl %s", lo), EMIT(r, "rol %s", hi);
        } else {
            if (sgn) {
                EMIT(r, "lda %s", hi), EMIT(r, "cmp #128"), EMIT(r, "ror %s", hi);
            } else {
                EMIT(r, "lsr %s", hi);
            }
            EMIT(r, "ror %s", lo);
        }
    }
}

/* The runtime's words: @r0 (two bytes) = L, @r2 = R */
static void word_args(Z51 *r, Z51Node *L, Z51Node *R)
{
    Z51M6Op r0 = mem("@r0", 0), r2 = mem("@r2", 0);
    if (z51_m6_has_call(L) && z51_m6_has_call(R)) {
        Z51M6Op t = z51_m6_temp(r, 2);
        word_to(r, R, &t);
        EMIT(r, "lda %s", z51_m6_text(r, &t, 0)), EMIT(r, "pha");
        EMIT(r, "lda %s", z51_m6_text(r, &t, 1)), EMIT(r, "pha");
        z51_m6_free(r, 2);
        word_to(r, L, &r0);
        EMIT(r, "pla"), EMIT(r, "sta @r3"), EMIT(r, "pla"), EMIT(r, "sta @r2");
        return;
    }
    if (z51_m6_has_call(R)) {
        word_to(r, R, &r2);
        word_to(r, L, &r0);
    } else {
        word_to(r, L, &r0);
        word_to(r, R, &r2);
    }
}

/* Whether a word's * / % is the runtime's (by a power of two unsigned: shifts and masks); its
 * power when not */
/* Whether e is 8.8 times or divided by 8.8 (not by a whole number) */
static bool fix_op(const Z51Node *e)
{
    return z51_is_fixed(e->type) && !e->value;
}

static int by_power(const Z51Node *e)
{
    bool sgn = z51_is_signed(e->type);
    if (fix_op(e) || e->b->kind != Z51_N_NUM || (sgn && e->op != '*')) {
        return -1;
    }
    return z51_log2_exact(e->b->value & 0xFFFF);
}

static bool by_runtime(const Z51 *r, const Z51Node *e)
{
    return e->kind == Z51_N_BIN && (e->op == '*' || e->op == '/' || e->op == '%') &&
           by_power(e) < 0 &&
           !(e->op == '*' && !fix_op(e) && e->b->kind == Z51_N_NUM &&
             times_word_inline(r, (int)(e->b->value & 0xFFFF)));
}

/* dst = L * c (the low 16 bits: signed or not): Horner's way, L read where it is or from a
 * temporary */
static void times_word(Z51 *r, Z51Node *L, int c, const Z51M6Op *dst)
{
    int taken = 0;
    Z51M6Op x;
    Digits g;
    digits_of(c, 4, 13, &g);
    if (!z51_m6_operand(r, L, &x) || overlaps(&x, dst)) {
        word_to(r, L, dst);
        x = z51_m6_temp(r, 2), taken = 2;
        copy_word(r, dst, &x);
    } else {
        copy_word(r, &x, dst);
    }
    for (int b = g.top - 1; b >= 0; b--) {
        shift_word(r, dst, Z51_OP_SHL, 1, false);
        if (g.d[b]) {
            EMIT(r, g.d[b] > 0 ? "clc" : "sec");
            for (int k = 0; k < 2; k++) {
                EMIT(r, "lda %s", z51_m6_text(r, dst, k));
                z51_m6_use(r, g.d[b] > 0 ? "adc" : "sbc", &x, k);
                EMIT(r, "sta %s", z51_m6_text(r, dst, k));
            }
        }
    }
    z51_m6_free(r, taken);
}

/* dst = L op R; dst NULL (the runtime's operations alone): A and X */
/* The runtime's arguments; R a number under 256 (`by`): L in @r0 and R in A, for the
 * routine's entry for a byte (true) */
static bool word_args_by(Z51 *r, Z51Node *L, Z51Node *R, bool by)
{
    if (!by || R->kind != Z51_N_NUM || (R->value & 0xFFFF) > 255) {
        word_args(r, L, R);
        return false;
    }
    Z51M6Op r0 = mem("@r0", 0);
    word_to(r, L, &r0);
    EMIT(r, "lda #%d", (int)(R->value & 0xFF));
    return true;
}

/* Whether e is a byte made a word, its high byte 0 (not a signed byte's) */
static bool byte_widened(const Z51Node *e)
{
    return e->kind == Z51_N_WIDEN && !e->op && e->a->type != Z51_T_SBYTE;
}

/* L * R, L / R or L % R by the runtime: where it leaves the result (@r4 the product and the
 * remainder, @r0 the quotient) */
static void runtime_word(Z51 *r, Z51Node *e, Z51M6Op *res)
{
    Z51Node *L = e->a, *R = e->b;
    Z51M6Op xo;
    if (fix_op(e)) {   /* 8.8 by 8.8 */
        static const char *const NAMES[2][2] = { { "@mulfix", "@mulsfix" },
                                                 { "@divfix", "@divsfix" } };
        bool sgn = z51_is_signed(e->type), div = e->op == '/';
        word_args(r, L, R);
        z51_m6_call_rt(r, NAMES[div][sgn]);
        *res = mem(div ? "@r0" : "@r4", 0);
        return;
    }
    if (e->op == '*' && byte_widened(L) && R->kind == Z51_N_NUM && (R->value & 0xFFFF) <= 255) {
        Z51Node *t = L;   /* (a byte times a byte's number: the number in X) */
        L = R, R = t;
    }
    if (e->op == '*' && byte_widened(R) &&
        (byte_widened(L) || (L->kind == Z51_N_NUM && (L->value & 0xFFFF) <= 255))) {
        if (z51_m6_operand(r, R->a, &xo) && xo.kind != Z51_M6_MEMX) {   /* a byte by a byte */
            z51_m6_byte(r, L->kind == Z51_N_NUM ? L : L->a);
            z51_m6_use(r, "ldx", &xo, 0);
            z51_m6_call_rt(r, "@mul8w");
            *res = mem("@r4", 0);
            return;
        }
    }
    if (e->op == '*') {
        z51_m6_call_rt(r, word_args_by(r, L, R, true) ? "@mul16.by" : "@mul16");
    } else if (z51_is_signed(e->type)) {
        word_args(r, L, R);
        z51_m6_call_rt(r, "@div16s");
    } else {
        z51_m6_call_rt(r, word_args_by(r, L, R, true) ? "@div16.by" : "@div16");
    }
    *res = mem(e->op == '/' ? "@r0" : "@r4", 0);
    /* (a remainder by a byte's number is a byte) */
    res->narrow = e->op == '%' && !z51_is_signed(e->type) && R->kind == Z51_N_NUM &&
                  (R->value & 0xFFFF) <= 255;
}

static void word_binary(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51Node *L = e->a, *R = e->b;
    bool sgn = z51_is_signed(e->type);
    int k = byte_op(e->op);
    Z51M6Op lo, ro;
    if (k >= 0) {
        bool lop = z51_m6_operand(r, L, &lo), rop = z51_m6_operand(r, R, &ro);
        if (BYTE_OPS[k].commutes && !rop && lop) {
            Z51Node *t = L;
            Z51M6Op to = lo;
            L = R, R = t, lo = ro, ro = to, lop = false, rop = true;
        }
        if (rop && e->op != '&' && known_byte(&ro, 0) == 0 && known_byte(&ro, 1) == 0) {
            word_to(r, L, dst);   /* x + 0, x - 0, x | 0, x ^ 0 */
            return;
        }
        int taken = 0;
        Z51M6Op res;
        if (!rop && by_runtime(r, R) && !z51_m6_has_call(L)) {   /* the runtime's result kept */
            runtime_word(r, R, &res);
            taken = res.narrow ? 1 : 2;
            ro = z51_m6_temp(r, taken), ro.narrow = res.narrow, rop = true;
            for (int b = 0; b < taken; b++) {
                EMIT(r, "lda %s", z51_m6_text(r, &res, b));
                EMIT(r, "sta %s", z51_m6_text(r, &ro, b));
            }
        }
        if (!rop) {   /* R into a temporary (on the stack round a call in L: from A and X) */
            ro = z51_m6_temp(r, 2), taken = 2;
            if (!lop && z51_m6_has_call(L)) {
                z51_m6_word_ax(r, R);
                EMIT(r, "pha"), EMIT(r, "txa"), EMIT(r, "pha");
                word_to(r, L, dst);
                EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &ro, 1));
                EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &ro, 0));
                lo = *dst, lop = true;
            } else {
                word_to(r, R, &ro);
            }
        }
        if (!lop && by_runtime(r, L)) {   /* (read where the runtime leaves it) */
            runtime_word(r, L, &lo);
            lop = true;
        }
        if (!lop) {   /* L into dst, unless R reads dst: then a temporary */
            Z51M6Op into = *dst;
            int more = 0;
            if (overlaps(&ro, dst)) {
                into = z51_m6_temp(r, 2), more = 2;
            }
            word_to(r, L, &into);
            lo = into;
            taken += more;
        }
        if (BYTE_OPS[k].carry_in) {
            EMIT(r, e->op == '+' ? "clc" : "sec");
        }
        for (int b = 0; b < 2; b++) {
            int v = known_byte(&ro, b), result = v < 0 ? -2 : byte_with(e->op, v, b);
            if (result == -1 && same_byte(&lo, dst, b)) {
                continue;   /* x & FFh, x | 0, x ^ 0 in place */
            }
            if (result >= 0) {
                EMIT(r, "lda #%d", result);
            } else {
                z51_m6_use(r, "lda", &lo, b);
                if (result == -2) {
                    z51_m6_use(r, WORD_MN[k], &ro, b);
                }
            }
            EMIT(r, "sta %s", z51_m6_text(r, dst, b));
        }
        z51_m6_free(r, taken);
        return;
    }
    switch (e->op) {
    case Z51_OP_SHL:
    case Z51_OP_SHR:
        if (R->kind == Z51_N_NUM && (R->value & 0xFF) >= 8 && (R->value & 0xFF) < 16 &&
            !(e->op == Z51_OP_SHR && sgn)) {   /* one byte to the other, its shift */
            bool left = e->op == Z51_OP_SHL;
            if (L->kind == Z51_N_WIDEN && L->op != 'f' && left) {
                z51_m6_byte(r, L->a);   /* (a byte widened: its low byte the byte) */
            } else if (L->kind == Z51_N_WIDEN && L->op != 'f' && !L->op &&
                       L->a->type != Z51_T_SBYTE) {
                EMIT(r, "lda #0");
            } else if (z51_m6_operand(r, L, &lo)) {
                z51_m6_use(r, "lda", &lo, left ? 0 : 1);
            } else {
                word_to(r, L, dst);
                EMIT(r, "lda %s", z51_m6_text(r, dst, left ? 0 : 1));
            }
            shift_a(r, e->op, (int)(R->value & 0xFF) - 8, false);
            EMIT(r, "sta %s", z51_m6_text(r, dst, left ? 1 : 0));
            EMIT(r, "lda #0"), EMIT(r, "sta %s", z51_m6_text(r, dst, left ? 0 : 1));
            return;
        }
        int places = (int)(R->value & 0xFF);
        if (R->kind == Z51_N_NUM && e->op == Z51_OP_SHL && places >= 3 && places < 8 &&
            L->kind == Z51_N_WIDEN && !L->op && L->a->type != Z51_T_SBYTE) {
            z51_m6_byte(r, L->a);   /* a byte's: its top bits the high byte, the rest the low */
            EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
            shift_a(r, Z51_OP_SHR, 8 - places, false);
            EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
            EMIT(r, "lda %s", z51_m6_text(r, dst, 0));
            shift_a(r, Z51_OP_SHL, places, false);
            EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
            return;
        }
        if (R->kind == Z51_N_NUM) {
            word_to(r, L, dst);
            shift_word(r, dst, e->op, places, sgn);
            return;
        } else {
            const char *loop = z51_new_label(r), *done = z51_new_label(r);
            Z51M6Op t = z51_m6_temp(r, 1);
            z51_m6_byte(r, R);
            EMIT(r, "sta %s", z51_m6_text(r, &t, 0));
            if (z51_m6_has_call(L)) {
                EMIT(r, "pha");
            }
            word_to(r, L, dst);
            if (z51_m6_has_call(L)) {
                EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &t, 0));
            }
            EMIT(r, "ldx %s", z51_m6_text(r, &t, 0));
            z51_m6_free(r, 1);
            EMIT(r, "beq %s", done);
            z51_label(r, loop);
            shift_word(r, dst, e->op, 1, sgn);
            EMIT(r, "dex"), EMIT(r, "bne %s", loop);
            z51_label(r, done);
        }
        return;
    case '*': {
        int n = by_power(e);
        if (n >= 0) {
            word_to(r, L, dst);
            shift_word(r, dst, Z51_OP_SHL, n, false);
            return;
        }
        if (dst && !fix_op(e) && R->kind == Z51_N_NUM &&
            times_word_inline(r, (int)(R->value & 0xFFFF))) {
            times_word(r, L, (int)(R->value & 0xFFFF), dst);
            return;
        }
        Z51M6Op res;
        runtime_word(r, e, &res);
        copy_word(r, &res, dst);
        return;
    }
    case '/':
    case '%': {
        int n = by_power(e);
        if (n >= 0 && e->op == '/') {
            word_to(r, L, dst);
            shift_word(r, dst, Z51_OP_SHR, n, false);
            return;
        }
        if (n >= 0) {   /* x % 2^n: x & (2^n - 1) */
            Z51Node *mask = z51_synth(r, Z51_N_BIN, L, e->type);
            mask->op = '&', mask->b = z51_num(r, (R->value - 1) & 0xFFFF, e->type);
            word_binary(r, mask, dst);
            return;
        }
        Z51M6Op res;
        runtime_word(r, e, &res);
        copy_word(r, &res, dst);
        return;
    }
    }
    CORE_ASSERT(false);   /* (the check leaves no other operation) */
}

/* dst (a place of two bytes, MEM) = a word value */
static void word_to(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51M6Op o;
    if (z51_m6_operand(r, e, &o)) {
        copy_word(r, &o, dst);
        return;
    }
    switch (e->kind) {
    case Z51_N_NAME:
    case Z51_N_INDEX:
    case Z51_N_DEREF:
    case Z51_N_FIELD:
        if (e->kind == Z51_N_FIELD && e->f->width) {
            bits_read(r, e, dst);
            return;
        }
        z51_m6_place(r, e, &o, false);
        copy_word(r, &o, dst);
        return;
    case Z51_N_ADDR:
    case Z51_N_DECAY: {   /* the address of a place reached through a pointer, or by X */
        z51_bank_reaches(r, e->a);
        z51_m6_place(r, e->a, &o, false);
        if (o.kind == Z51_M6_MEMX) {   /* the address plus X (or what X takes) */
            if (o.x) {
                EMIT(r, "lda %s", o.x);
            } else {
                EMIT(r, "txa");
            }
            EMIT(r, "clc"), EMIT(r, "adc #<(%s+%d)", o.base, (int)o.value);
            EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
            EMIT(r, "lda #>(%s+%d)", o.base, (int)o.value), EMIT(r, "adc #0");
            EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
            return;
        }
        if (o.kind != Z51_M6_PTR) {
            break;
        }
        if (o.value == 0) {   /* the pointer itself */
            copy_word(r, &(Z51M6Op){ Z51_M6_MEM, o.base, 0, false, NULL }, dst);
            return;
        }
        EMIT(r, "clc");
        EMIT(r, "lda %s", o.base), EMIT(r, "adc #%d", (int)(o.value & 0xFF));
        EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
        EMIT(r, "lda %s+1", o.base), EMIT(r, "adc #%d", (int)((o.value >> 8) & 0xFF));
        EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
        return;
    }
    case Z51_N_CAST: word_to(r, e->a, dst); return;
    case Z51_N_WIDEN:
        if (e->op == 'f') {   /* a whole number as 8.8's integer part */
            z51_m6_byte(r, e->a);
            EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
            EMIT(r, "lda #0"), EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
            return;
        }
        z51_m6_byte(r, e->a);
        EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
        if (e->op == 's' || e->a->type == Z51_T_SBYTE) {   /* its sign: 0 or FFh */
            sign_of_a(r);
        } else {
            EMIT(r, "lda #0");
        }
        EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
        return;
    case Z51_N_UN:
        word_to(r, e->a, dst);
        if (e->op == '-') {
            EMIT(r, "sec");
        }
        for (int k = 0; k < 2; k++) {
            if (e->op == '-') {
                EMIT(r, "lda #0"), EMIT(r, "sbc %s", z51_m6_text(r, dst, k));
            } else {
                EMIT(r, "lda %s", z51_m6_text(r, dst, k)), EMIT(r, "eor #255");
            }
            EMIT(r, "sta %s", z51_m6_text(r, dst, k));
        }
        return;
    case Z51_N_BIN: word_binary(r, e, dst); return;
    case Z51_N_CALL:
        if (e->builtin) {
            builtin(r, e, dst);
            return;
        }
        call(r, e);
        EMIT(r, "sta %s", z51_m6_text(r, dst, 0)), EMIT(r, "stx %s", z51_m6_text(r, dst, 1));
        return;
    }
    CORE_ASSERT(false);   /* (the check leaves no other kind) */
}

void z51_m6_word_to(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    word_to(r, e, dst);
}

/* A = the low byte, X = the high one (a function's result) */
void z51_m6_word_ax(Z51 *r, Z51Node *e)
{
    Z51M6Op o;
    if (e->kind == Z51_N_CALL && !e->builtin) {
        call(r, e);
        return;
    }
    Z51M6Op lo, ro;
    int k = e->kind == Z51_N_BIN ? byte_op(e->op) : -1;
    if (by_runtime(r, e)) {   /* its result straight from the runtime's */
        word_binary(r, e, NULL);
        return;
    }
    if (k >= 0 && z51_m6_operand(r, e->a, &lo) && z51_m6_operand(r, e->b, &ro) &&
        lo.kind != Z51_M6_PTR && ro.kind != Z51_M6_PTR) {   /* the low byte kept in Y */
        if (BYTE_OPS[k].carry_in) {
            EMIT(r, e->op == '+' ? "clc" : "sec");
        }
        for (int b = 0; b < 2; b++) {
            z51_m6_use(r, "lda", &lo, b), z51_m6_use(r, WORD_MN[k], &ro, b);
            EMIT(r, b ? "tax" : "tay");
        }
        EMIT(r, "tya");
        return;
    }
    if (z51_m6_operand(r, e, &o)) {
        copy_word(r, &o, NULL);
        return;
    }
    if (e->kind == Z51_N_INDEX || e->kind == Z51_N_DEREF ||
        (e->kind == Z51_N_FIELD && !e->f->width)) {   /* a place: read from there */
        z51_m6_place(r, e, &o, false);
        copy_word(r, &o, NULL);
        return;
    }
    Z51M6Op t = z51_m6_temp(r, 2);
    word_to(r, e, &t);
    z51_m6_free(r, 2);
    copy_word(r, &t, NULL);
}

/* A (a byte) or A and X (a word) = a value */
void z51_m6_value(Z51 *r, Z51Node *e)
{
    if (z51_is_far(r, e->type) && e->kind == Z51_N_CALL && !e->builtin) {   /* (A, X, Y) */
        call(r, e);
    } else if (z51_is_far(r, e->type)) {
        far_axy(r, e);
    } else if (z51_word_like(r, e->type)) {
        z51_m6_word_ax(r, e);
    } else {
        z51_m6_byte(r, e);
    }
}

/* A, X and Y = a far pointer: an operand's bytes straight; p + n, p - n with both operands the
 * low byte kept on the stack; else through a temporary */
static void far_axy(Z51 *r, Z51Node *e)
{
    Z51M6Op o, n;
    Z51Node *p = e->kind == Z51_N_BIN ? far_under(r, e->a) : NULL;
    if (z51_m6_operand(r, e, &o) && (o.kind == Z51_M6_IMM || !o.far) &&
        !(e->kind == Z51_N_CAST && !z51_is_far(r, e->a->type))) {
        z51_m6_use(r, "lda", &o, 0), z51_m6_use(r, "ldx", &o, 1);
        if (o.kind == Z51_M6_IMM) {
            EMIT(r, "ldy #%d", imm_bank(r, e));
        } else {
            EMIT(r, "ldy %s", z51_m6_text(r, &o, 2));
        }
        return;
    }
    if (p && z51_m6_operand(r, p, &o) && o.kind == Z51_M6_MEM && !o.far &&
        z51_m6_operand(r, e->b, &n)) {
        bool sub = e->op == '-';
        EMIT(r, "ldy %s", z51_m6_text(r, &o, 2)), EMIT(r, sub ? "sec" : "clc");
        z51_m6_use(r, "lda", &o, 0), z51_m6_use(r, sub ? "sbc" : "adc", &n, 0), EMIT(r, "pha");
        z51_m6_use(r, "lda", &o, 1), z51_m6_use(r, sub ? "sbc" : "adc", &n, 1);
        EMIT(r, "tax"), EMIT(r, "pla");
        return;
    }
    Z51M6Op t = z51_m6_temp(r, 3);
    far_to(r, e, &t);
    z51_m6_free(r, 3);
    EMIT(r, "lda %s", z51_m6_text(r, &t, 0)), EMIT(r, "ldx %s", z51_m6_text(r, &t, 1));
    EMIT(r, "ldy %s", z51_m6_text(r, &t, 2));
}

/* ---------------------------------------------------------------- far pointers (D-142) */

/* A far pointer is its address (a word: its arithmetic, its order) and its bank, a byte after
 * it: an address the compiler knows has the bank of what it is (z51_place_bank), a number made a
 * pointer the code's (the RAM and the registers are in every bank). Reached by [dp],y. */

/* the bank of an operand's value the compiler knows (an immediate's) */
static int imm_bank(Z51 *r, Z51Node *e)
{
    while (e->kind == Z51_N_CAST) {
        e = e->a;
    }
    if (e->kind == Z51_N_NUM) {
        return e->value ? z51_number_bank(r, e->value) : 0;
    }
    return z51_place_bank(r, e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY ? e->a : e);
}

/* e's far pointer under the check's cast to a word (the arithmetic's, copy()'s); NULL if none */
static Z51Node *far_under(const Z51 *r, Z51Node *e)
{
    if (z51_is_far(r, e->type)) {
        return e;
    }
    return e->kind == Z51_N_CAST && z51_is_far(r, e->a->type) ? e->a : NULL;
}

static void bank_to(Z51 *r, int bank, const Z51M6Op *dst)
{
    EMIT(r, "lda #%d", bank), EMIT(r, "sta %s", z51_m6_text(r, dst, 2));
}

/* o's 3 bytes into dst; through the pointer that dst is (p = p->next): the last first, kept in
 * X and on the stack until the three are read */
static void copy_far(Z51 *r, const Z51M6Op *o, const Z51M6Op *dst)
{
    if (o->kind == Z51_M6_PTR && !strcmp(o->base, z51_m6_text(r, dst, 0))) {
        z51_m6_use(r, "lda", o, 2), EMIT(r, "pha");
        z51_m6_use(r, "lda", o, 1), EMIT(r, "tax");
        z51_m6_use(r, "lda", o, 0), EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
        EMIT(r, "stx %s", z51_m6_text(r, dst, 1)), EMIT(r, "pla");
        EMIT(r, "sta %s", z51_m6_text(r, dst, 2));
        return;
    }
    if (o->kind == Z51_M6_MEM && !o->far && !strcmp(z51_m6_text(r, o, 0), z51_m6_text(r, dst, 0))) {
        return;   /* (itself) */
    }
    for (int k = 0; k < 3; k++) {
        z51_m6_use(r, "lda", o, k), EMIT(r, "sta %s", z51_m6_text(r, dst, k));
    }
}

/* &place, a place reached by code: through a pointer (its bank the pointer's) or by X (the
 * array's) */
static void far_addr(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51M6Op o;
    z51_m6_place(r, e->a, &o, false);
    if (o.kind == Z51_M6_MEMX) {
        EMIT(r, o.x ? "lda %s" : "txa", o.x);
        EMIT(r, "clc"), EMIT(r, "adc #<(%s+%d)", o.base, (int)o.value);
        EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
        EMIT(r, "lda #>(%s+%d)", o.base, (int)o.value), EMIT(r, "adc #0");
        EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
        bank_to(r, z51_place_bank(r, e->a), dst);
        return;
    }
    CORE_ASSERT(o.kind == Z51_M6_PTR);   /* (a place of a known address: an operand's) */
    Z51M6Op p = mem(o.base, 0);
    if (o.value == 0) {   /* the pointer itself */
        copy_far(r, &p, dst);
        return;
    }
    EMIT(r, "clc");
    for (int k = 0; k < 3; k++) {
        EMIT(r, "lda %s", z51_m6_text(r, &p, k));
        if (k < 2) {
            EMIT(r, "adc #%d", (int)(o.value >> (8 * k) & 0xFF));
        }
        EMIT(r, "sta %s", z51_m6_text(r, dst, k));
    }
}

/* dst (3 bytes in memory) = the far pointer e */
static void far_to(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51M6Op o;
    if (e->kind == Z51_N_CAST && !z51_is_far(r, e->a->type)) {   /* a word made a pointer */
        word_to(r, e->a, dst);
        bank_to(r, e->a->kind == Z51_N_NUM ? imm_bank(r, e->a) : z51_code_bank(r), dst);
        return;
    }
    if (z51_m6_operand(r, e, &o)) {
        if (o.kind == Z51_M6_IMM) {
            copy_word(r, &o, dst);
            bank_to(r, imm_bank(r, e), dst);
        } else {
            copy_far(r, &o, dst);
        }
        return;
    }
    switch (e->kind) {
    case Z51_N_CAST: far_to(r, e->a, dst); return;
    case Z51_N_NAME:
    case Z51_N_INDEX:
    case Z51_N_DEREF:
    case Z51_N_FIELD:
        z51_m6_place(r, e, &o, false);
        copy_far(r, &o, dst);
        return;
    case Z51_N_ADDR:
    case Z51_N_DECAY: far_addr(r, e, dst); return;
    case Z51_N_BIN: {   /* p + n, n + p, p - n: the address's word, the bank kept */
        Z51Node *p = e->a, *n = e->b;
        Z51M6Op no;
        int taken = 0;
        bool pushed = false;
        if (!far_under(r, p)) {
            p = e->b, n = e->a;
        }
        p = far_under(r, p);
        if (!z51_m6_operand(r, n, &no)) {   /* n first: p is written into dst */
            no = z51_m6_temp(r, 2), taken = 2;
            word_to(r, n, &no);
            if (z51_m6_has_call(p)) {
                for (int k = 0; k < 2; k++) {
                    EMIT(r, "lda %s", z51_m6_text(r, &no, k)), EMIT(r, "pha");
                }
                pushed = true;
            }
        }
        Z51M6Op po;   /* p an operand: its bytes read as they are added (its bank after) */
        bool direct = z51_m6_operand(r, p, &po) && (po.kind == Z51_M6_IMM || !po.far);
        if (!direct) {
            far_to(r, p, dst);
            po = *dst;
        }
        for (int k = 1; pushed && k >= 0; k--) {
            EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &no, k));
        }
        EMIT(r, e->op == '-' ? "sec" : "clc");
        for (int k = 0; k < 2; k++) {
            z51_m6_use(r, "lda", &po, k);
            z51_m6_use(r, e->op == '-' ? "sbc" : "adc", &no, k);
            EMIT(r, "sta %s", z51_m6_text(r, dst, k));
        }
        if (direct && po.kind == Z51_M6_IMM) {
            bank_to(r, imm_bank(r, p), dst);
        } else if (direct) {
            z51_m6_use(r, "lda", &po, 2), EMIT(r, "sta %s", z51_m6_text(r, dst, 2));
        }
        z51_m6_free(r, taken);
        return;
    }
    case Z51_N_CALL:
        if (!e->builtin) {
            call(r, e);
            EMIT(r, "sta %s", z51_m6_text(r, dst, 0)), EMIT(r, "stx %s", z51_m6_text(r, dst, 1));
            EMIT(r, "sty %s", z51_m6_text(r, dst, 2));
            return;
        }
        break;
    }
    CORE_ASSERT(false);   /* (the check leaves no other kind) */
}

void z51_m6_far_to(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    far_to(r, e, dst);
}

/* dst = the address e, a pointer's as the code reaches memory: with far pointers its bank too
 * (a word's the code's) */
static void ptr_to(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51Node *f = far_under(r, e);
    if (f || (r->far_ptrs && (e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY ||
                              e->kind == Z51_N_STR))) {   /* (an address: its place's bank) */
        far_to(r, f ? f : e, dst);
        return;
    }
    word_to(r, e, dst);
    if (r->far_ptrs) {
        bank_to(r, z51_code_bank(r), dst);
    }
}

void z51_m6_ptr_to(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    ptr_to(r, e, dst);
}

/* ---------------------------------------------------------------- conditions */

#define branch z51_m6_branch

/* After cmp (unsigned) or sbc with the sign fixed (signed: N the borrow): jump to `to` when
 * L op R is `when`. */
static void compare_jump(Z51 *r, int op, bool sgn, const char *to, bool when)
{
    bool lt = op == '<' || op == Z51_OP_GE;   /* (>= is !<) */
    bool yes = (op == '<' || op == Z51_OP_LE || op == Z51_OP_EQ) ? when : !when;
    if (op == Z51_OP_EQ || op == Z51_OP_NE) {
        branch(r, yes ? "eq" : "ne", to);
        return;
    }
    if (lt) {   /* L < R: yes; L >= R: !yes */
        branch(r, sgn ? (yes ? "mi" : "pl") : (yes ? "cc" : "cs"), to);
        return;
    }
    /* L <= R (op <= and yes, or op > and !yes): L < R or equal */
    if (yes) {
        branch(r, sgn ? "mi" : "cc", to), branch(r, "eq", to);
    } else {   /* L > R */
        const char *skip = z51_new_label(r);
        branch(r, "eq", skip), branch(r, sgn ? "pl" : "cs", to);
        z51_label(r, skip);
    }
}

/* A = the byte e, its N and Z flags set by it: a call's result tested (a function ends with
 * whatever it last did: CMP, LDX) */
static void byte_nz(Z51 *r, Z51Node *e)
{
    z51_m6_byte(r, e);
    if (e->kind == Z51_N_CALL && !e->builtin) {
        EMIT(r, "cmp #0");
    }
}

/* A's signed compare's sign: N set when L < R (after sec and sbc) */
static void fix_sign(Z51 *r)
{
    const char *ok = z51_new_label(r);
    branch(r, "vc", ok), EMIT(r, "eor #128");
    z51_label(r, ok);
}

/* (x & mask) == 0 or != 0 with x in memory and the mask a number: each byte the mask has
 * tested on its own (bit 7 or 6 alone by BIT); false when e is not that */
static bool masked_zero(Z51 *r, Z51Node *e, const char *to, bool when)
{
    Z51Node *L = e->a, *R = e->b;
    Z51M6Op x;
    if ((e->op != Z51_OP_EQ && e->op != Z51_OP_NE) || R->kind != Z51_N_NUM || R->value ||
        L->kind != Z51_N_BIN || L->op != '&' || L->b->kind != Z51_N_NUM ||
        !z51_m6_operand(r, L->a, &x) || x.kind != Z51_M6_MEM || x.narrow || x.far) {
        return false;
    }
    bool jump_nz = (e->op == Z51_OP_NE) == when;   /* to when some bit is set */
    int n = z51_size_of(r, L->type), last = -1;
    for (int k = 0; k < n; k++) {
        if (L->b->value >> (8 * k) & 0xFF) {
            last = k;
        }
    }
    if (last < 0) {   /* (nothing tested: 0) */
        if (!jump_nz) {
            EMIT(r, "jmp %s", to);
        }
        return true;
    }
    const char *skip = jump_nz ? to : z51_new_label(r);
    for (int k = 0; k <= last; k++) {
        int m = (int)(L->b->value >> (8 * k) & 0xFF);
        const char *set = "ne", *clear = "eq";
        if (!m) {
            continue;
        }
        if (m == 0x80 || m == 0x40) {
            EMIT(r, "bit %s", z51_m6_text(r, &x, k));
            set = m == 0x80 ? "mi" : "vs", clear = m == 0x80 ? "pl" : "vc";
        } else {
            EMIT(r, "lda %s", z51_m6_text(r, &x, k)), EMIT(r, "and #%d", m);
        }
        if (k < last) {
            branch(r, set, skip);
        } else {
            branch(r, jump_nz ? set : clear, to);
        }
    }
    if (!jump_nz) {
        z51_label(r, skip);
    }
    return true;
}

/* a far pointer's operand for a comparison (a temporary where it needs code), its bank's text */
static int far_side(Z51 *r, Z51Node *e, Z51M6Op *o, const char **bank)
{
    if (z51_m6_operand(r, e, o) && !(e->kind == Z51_N_CAST && !z51_is_far(r, e->a->type))) {
        *bank = o->kind == Z51_M6_IMM ? z51_strf(r, "#%d", imm_bank(r, e)) : NULL;
        return 0;
    }
    *o = z51_m6_temp(r, 3), *bank = NULL;
    far_to(r, e, o);
    return 3;
}

/* far pointers equal or not: their 3 bytes (L's worked out after R's, R's kept on the stack
 * round a call in L) */
static void far_equal(Z51 *r, Z51Node *L, Z51Node *R, int op, const char *to, bool when)
{
    Z51M6Op lo, ro;
    const char *lb, *rb;
    int more = far_side(r, R, &ro, &rb);
    bool saved = more && z51_m6_has_call(L);
    for (int k = 0; saved && k < 3; k++) {
        EMIT(r, "lda %s", z51_m6_text(r, &ro, k)), EMIT(r, "pha");
    }
    more += far_side(r, L, &lo, &lb);
    for (int k = 2; saved && k >= 0; k--) {
        EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &ro, k));
    }
    z51_m6_free(r, more);
    bool jump_ne = (op == Z51_OP_NE) == when;   /* to when they differ */
    const char *skip = jump_ne ? to : z51_new_label(r);
    for (int k = 0; k < 3; k++) {
        if (k == 2 && lb) {
            EMIT(r, "lda %s", lb);
        } else {
            z51_m6_use(r, "lda", &lo, k);
        }
        if (k == 2 && rb) {
            EMIT(r, "cmp %s", rb);
        } else {
            z51_m6_use(r, "cmp", &ro, k);
        }
        branch(r, k < 2 ? "ne" : jump_ne ? "ne" : "eq", k < 2 ? skip : to);
    }
    if (!jump_ne) {
        z51_label(r, skip);
    }
}

static void compare(Z51 *r, Z51Node *e, const char *to, bool when)
{
    Z51Node *L = e->a, *R = e->b;
    int op = e->op, taken;
    if (masked_zero(r, e, to, when)) {
        return;
    }
    bool sgn = z51_is_signed(L->type) || z51_is_signed(R->type);
    bool wide = z51_word_like(r, L->type) || z51_is_far(r, L->type) || z51_is_far(r, R->type);
    Z51M6Op lo, ro;
    /* > and <= with R a number: >= and < with R + 1 (not past the top) */
    if (R->kind == Z51_N_NUM && (op == '>' || op == Z51_OP_LE) && !sgn) {
        int32_t top = wide ? 0xFFFF : 0xFF;
        if ((R->value & top) < top) {
            R = z51_num(r, (R->value & top) + 1, R->type);
            op = op == '>' ? Z51_OP_GE : '<';
        }
    }
    if (op == '>' || op == Z51_OP_LE) {   /* R < L, R >= L */
        Z51Node *t = L;
        L = R, R = t;
        op = op == '>' ? '<' : Z51_OP_GE;
    }
    if (!wide) {
        if (R->kind == Z51_N_NUM && !(R->value & 0xFF) &&
            (op == Z51_OP_EQ || op == Z51_OP_NE || (sgn && (op == '<' || op == Z51_OP_GE)))) {
            byte_nz(r, L);
            if (op == Z51_OP_EQ || op == Z51_OP_NE) {
                compare_jump(r, op, false, to, when);
            } else {
                branch(r, (op == '<') == when ? "mi" : "pl", to);
            }
            return;
        }
        byte_pair(r, L, R, &ro, &taken);
        if (sgn && op != Z51_OP_EQ && op != Z51_OP_NE) {
            EMIT(r, "sec"), z51_m6_use(r, "sbc", &ro, 0), fix_sign(r);
        } else {
            z51_m6_use(r, "cmp", &ro, 0);
        }
        z51_m6_free(r, taken);
        compare_jump(r, op, sgn, to, when);
        return;
    }
    if ((op == Z51_OP_EQ || op == Z51_OP_NE) &&
        (z51_is_far(r, L->type) || z51_is_far(r, R->type)) &&
        !(R->kind == Z51_N_NUM && !R->value) && !(L->kind == Z51_N_NUM && !L->value)) {
        far_equal(r, L, R, op, to, when);
        return;
    }
    /* words (a far pointer's address: null is its address 0): both as operands (temporaries
     * where they need code) */
    int more = 0;
    bool lop = z51_m6_operand(r, L, &lo), rop = z51_m6_operand(r, R, &ro);
    if (!rop) {
        ro = z51_m6_temp(r, 2), more += 2;
        word_to(r, R, &ro);
    }
    if (!lop) {
        lo = z51_m6_temp(r, 2), more += 2;
        if (z51_m6_has_call(L) && !rop) {
            EMIT(r, "lda %s", z51_m6_text(r, &ro, 0)), EMIT(r, "pha");
            EMIT(r, "lda %s", z51_m6_text(r, &ro, 1)), EMIT(r, "pha");
        }
        word_to(r, L, &lo);
        if (z51_m6_has_call(L) && !rop) {
            EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &ro, 1));
            EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &ro, 0));
        }
    }
    z51_m6_free(r, more);
    if (op == Z51_OP_EQ || op == Z51_OP_NE) {
        bool jump_ne = (op == Z51_OP_NE) == when;   /* to when they differ */
        if (R->kind == Z51_N_NUM && !(R->value & 0xFFFF)) {
            z51_m6_use(r, "lda", &lo, 0), z51_m6_use(r, "ora", &lo, 1);
            branch(r, jump_ne ? "ne" : "eq", to);
            return;
        }
        const char *skip = jump_ne ? to : z51_new_label(r);
        z51_m6_use(r, "lda", &lo, 0), z51_m6_use(r, "cmp", &ro, 0), branch(r, "ne", skip);
        z51_m6_use(r, "lda", &lo, 1), z51_m6_use(r, "cmp", &ro, 1);
        branch(r, jump_ne ? "ne" : "eq", to);
        if (!jump_ne) {
            z51_label(r, skip);
        }
        return;
    }
    z51_m6_use(r, "lda", &lo, 0), z51_m6_use(r, "cmp", &ro, 0);
    z51_m6_use(r, "lda", &lo, 1), z51_m6_use(r, "sbc", &ro, 1);
    if (sgn) {
        fix_sign(r);
    }
    compare_jump(r, op, sgn, to, when);
}

/* A jump to `to` when the bool e is `when`; on otherwise */
void z51_m6_cond(Z51 *r, Z51Node *e, const char *to, bool when)
{
    if (e->kind == Z51_N_NUM) {
        if ((e->value != 0) == when) {
            EMIT(r, "jmp %s", to);
        }
        return;
    }
    if (e->kind == Z51_N_UN && e->op == '!') {
        z51_m6_cond(r, e->a, to, !when);
        return;
    }
    if (e->kind == Z51_N_BIN && (e->op == Z51_OP_ANDAND || e->op == Z51_OP_OROR)) {
        bool both = e->op == Z51_OP_ANDAND;   /* &&: both true; ||: either */
        if (both == when) {
            const char *skip = z51_new_label(r);
            z51_m6_cond(r, e->a, skip, !when);
            z51_m6_cond(r, e->b, to, when);
            z51_label(r, skip);
        } else {
            z51_m6_cond(r, e->a, to, when);
            z51_m6_cond(r, e->b, to, when);
        }
        return;
    }
    if (e->kind == Z51_N_BIN && z51_is_compare(e->op)) {
        compare(r, e, to, when);
        return;
    }
    if (e->kind == Z51_N_IN) {   /* x in [v, a..b]: as a when's case */
        const char *in = when ? to : z51_new_label(r);
        Z51Node *v = z51_m6_hold(r, e->a);
        z51_m6_match(r, v, e->args, e->his, e->nargs, in);
        z51_m6_free(r, 2);
        if (!when) {
            EMIT(r, "jmp %s", to);
            z51_label(r, in);
        }
        return;
    }
    if (e->kind == Z51_N_CALL && !e->builtin && !e->sym->f->is_inline &&
        e->sym->f->rreg >= Z51_F_CARRY && e->sym->f->rreg <= Z51_F_ZERO) {   /* its flag */
        bool carry = e->sym->f->rreg == Z51_F_CARRY;
        call(r, e);
        branch(r, carry ? (when ? "cs" : "cc") : (when ? "eq" : "ne"), to);
        return;
    }
    int k, off;
    if (e->kind == Z51_N_FIELD && e->f->width == 1 && bits_in_byte(r, e, &k, &off)) {
        container_byte(r, e, k);   /* a 1-bit field: its bit masked */
        EMIT(r, "and #%d", 1 << off);
        branch(r, when ? "ne" : "eq", to);
        return;
    }
    byte_nz(r, e);   /* a bool's byte: 0 false */
    branch(r, when ? "ne" : "eq", to);
}

/* A = the bool e, 0 or 1 */
void z51_m6_bool(Z51 *r, Z51Node *e)
{
    Z51M6Op o;
    if (z51_m6_operand(r, e, &o)) {
        z51_m6_use(r, "lda", &o, 0);
        return;
    }
    if (e->kind == Z51_N_CALL && !e->builtin) {
        z51_m6_byte(r, e);
        return;
    }
    if ((e->kind == Z51_N_INDEX || e->kind == Z51_N_DEREF || e->kind == Z51_N_NAME ||
         e->kind == Z51_N_FIELD) &&
        !(e->kind == Z51_N_FIELD && e->f->width)) {   /* a bool's byte in memory */
        z51_m6_place(r, e, &o, false);
        z51_m6_use(r, "lda", &o, 0);
        return;
    }
    if (e->kind == Z51_N_UN && e->op == '!' && e->a->type == Z51_T_BOOL &&
        z51_m6_operand(r, e->a, &o)) {
        z51_m6_use(r, "lda", &o, 0), EMIT(r, "eor #1");
        return;
    }
    const char *yes = z51_new_label(r), *done = z51_new_label(r);
    z51_m6_cond(r, e, yes, true);
    EMIT(r, "lda #0"), branch(r, "eq", done);
    z51_label(r, yes);
    EMIT(r, "lda #1");
    z51_label(r, done);
}

/* ---------------------------------------------------------------- calls */

/* The arguments into the parameters (their static copies; asm fns' registers A, X and Y), the
 * call, its result in A (and X). Arguments with a call in them first, on the stack: a call may
 * use the memory of the parameters (the frames of functions never active together share it). */
/* The registers a parameter goes in (its low byte's first), by Z51Reg: "" none */
static const char *reg_letters(int reg)
{
    return reg == Z51_R_A ? "a" : reg == Z51_R_X ? "x" : reg == Z51_R_Y ? "y"
                                : reg == Z51_R_AX ? "ax" : reg == Z51_R_AXY ? "axy" : "";
}

/* A call's arguments: those with a call first, on the stack (a call may use any temporary),
 * then taken off into their parameters (the registers' into temporaries); the memory's; the
 * registers' that need code into temporaries, except A's, worked out last-but-loaded first;
 * then X and Y loaded (no code between: A, X and Y kept). */
/* A call's arguments and its JSR. Through a pointer (fp): the pointer, kept on the stack
 * (stacked) or an operand, into @r6 after the arguments in memory, before the registers', and
 * the call through @icall (JMP (@r6)) */
static void call_inner(Z51 *r, Z51Node *e, const Z51M6Op *fp, bool stacked)
{
    Z51Fn *f = e->sym->f;
    bool far = !fp && !f->is_inline && z51_far_call(r, f, z51_fn_bank(r->cur));
    r->far_args += far;   /* its literals where every bank sees them */
    int pushed[Z51_MAX_PARAMS], npushed = 0, taken = 0, direct = -1;
    Z51M6Op from[Z51_MAX_PARAMS];
    uint32_t bound = 0;   /* (an inline fn's parameters put in its body as numbers) */
    Z51Stmt *body = !f->is_inline ? NULL
                    : e->inl_body ? (bound = e->inl_bound, e->inl_body)
                                  : z51_inline_body(r, f, e->args, &bound);
    for (int i = 0; i < f->nparams; i++) {
        if (z51_m6_has_call(e->args[i])) {
            pushed[npushed++] = i;
        }
    }
    for (int k = 0; k < npushed; k++) {   /* (the last not pushed: stored at once) */
        z51_m6_value(r, e->args[pushed[k]]);   /* (a far pointer: A, X and Y) */
        bool far_arg = z51_is_far(r, f->params[pushed[k]].type);
        if (k == npushed - 1) {
            break;
        }
        if (far_arg) {
            EMIT(r, "phy");
        }
        if (far_arg || z51_word_like(r, f->params[pushed[k]].type)) {
            EMIT(r, "pha"), EMIT(r, "txa");
        }
        EMIT(r, "pha");
    }
    for (int k = npushed - 1; k >= 0; k--) {   /* (the last pushed first) */
        Z51Param *p = &f->params[pushed[k]];
        bool far_arg = z51_is_far(r, p->type), w = far_arg || z51_word_like(r, p->type);
        Z51M6Op to = mem(p->var ? p->var->label : "", 0);
        int size = far_arg ? 3 : w ? 2 : 1;
        if (p->reg) {
            to = from[pushed[k]] = z51_m6_temp(r, size), taken += size;
        }
        if (k == npushed - 1) {   /* in A and X (and Y) */
            EMIT(r, "sta %s", z51_m6_text(r, &to, 0));
            if (w) {
                EMIT(r, "stx %s", z51_m6_text(r, &to, 1));
            }
            if (far_arg) {
                EMIT(r, "sty %s", z51_m6_text(r, &to, 2));
            }
            continue;
        }
        EMIT(r, "pla");
        if (far_arg) {
            EMIT(r, "sta %s", z51_m6_text(r, &to, 1)), EMIT(r, "pla");
            EMIT(r, "sta %s", z51_m6_text(r, &to, 0)), EMIT(r, "pla");
            EMIT(r, "sta %s", z51_m6_text(r, &to, 2));
            continue;
        }
        if (w) {
            EMIT(r, "sta %s", z51_m6_text(r, &to, 1)), EMIT(r, "pla");
        }
        EMIT(r, "sta %s", z51_m6_text(r, &to, 0));
    }
    /* the memory's: those that need code, then the operands */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < f->nparams; i++) {
            Z51Param *p = &f->params[i];
            Z51M6Op o;
            bool simple = z51_m6_operand(r, e->args[i], &o);
            if (p->reg || z51_m6_has_call(e->args[i]) || simple != (pass == 1) ||
                bound >> i & 1) {
                continue;
            }
            Z51M6Op dst = mem(p->var->label, 0);
            if (z51_is_far(r, p->type)) {
                far_to(r, e->args[i], &dst);
            } else if (z51_word_like(r, p->type)) {
                word_to(r, e->args[i], &dst);
            } else {
                z51_m6_byte(r, e->args[i]);
                EMIT(r, "sta %s", p->var->label);
            }
        }
    }
    if (fp && stacked) {
        EMIT(r, "pla"), EMIT(r, "sta @r7"), EMIT(r, "pla"), EMIT(r, "sta @r6");
    } else if (fp) {
        for (int k = 0; k < 2; k++) {
            z51_m6_use(r, "lda", fp, k), EMIT(r, "sta @r%d", 6 + k);
        }
    }
    /* the registers' */
    for (int i = 0; i < f->nparams; i++) {
        Z51Param *p = &f->params[i];
        bool w = z51_word_like(r, p->type);
        if (!p->reg || z51_m6_has_call(e->args[i]) ||
            (p->reg != Z51_R_AXY && z51_m6_operand(r, e->args[i], &from[i]))) {
            continue;   /* (AXY: a far pointer, A first) */
        }
        if (reg_letters(p->reg)[0] == 'a') {
            direct = i;
            continue;
        }
        from[i] = z51_m6_temp(r, w ? 2 : 1), taken += w ? 2 : 1;
        if (w) {
            word_to(r, e->args[i], &from[i]);
        } else {
            z51_m6_byte(r, e->args[i]), EMIT(r, "sta %s", z51_m6_text(r, &from[i], 0));
        }
    }
    if (direct >= 0) {
        z51_m6_value(r, e->args[direct]);
    }
    for (int i = 0; i < f->nparams; i++) {
        const char *regs = reg_letters(f->params[i].reg);
        if (!*regs || i == direct) {
            continue;
        }
        for (int k = (int)strlen(regs) - 1; k >= 0; k--) {   /* (A last) */
            EMIT(r, "ld%c %s", regs[k], z51_m6_text(r, &from[i], k));
        }
    }
    z51_m6_free(r, taken);
    if (f->is_inline) {   /* its body here; its returns jump to the end (the result in A, X) */
        Z51Fn *outer = r->inl;
        const char *outer_end = r->inl_end;
        int unit = r->unit, copy = r->inl_copy, base = r->m6_tmp_base, tmp = r->m6_tmp;
        Z51SourcePos at = r->at;
        r->inl = f, r->inl_end = z51_new_label(r), r->unit = f->unit, r->inl_copy = ++r->ncopies;
        r->m6_tmp_base = tmp;   /* (the temporaries its caller's expression holds kept) */
        const char *end = r->inl_end;
        z51_m6_block(r, body);
        z51_label(r, end);
        r->inl = outer, r->inl_end = outer_end, r->unit = unit, r->at = at, r->inl_copy = copy;
        r->m6_tmp_base = base, r->m6_tmp = tmp;
        return;
    }
    if (fp) {
        z51_m6_call_rt(r, "@icall");
        return;
    }
    if (far) {
        z51_m6_far_call(r, f);
    } else {
        EMIT(r, "jsr %s", f->s->label);
    }
    r->far_args -= far;
}

static void call(Z51 *r, Z51Node *e)
{
    Z51Fn *cur = r->cur, *f = e->sym->f;
    if (f->no_code) {   /* no call: only what its arguments do */
        for (int i = 0; i < e->nargs; i++) {
            if (z51_m6_has_call(e->args[i])) {
                z51_m6_value(r, e->args[i]);
            }
        }
        return;
    }

    if (f->is_inline && z51_gen_handed_on(r, e)) {
        return;
    }
    if (f->is_inline) {
        const char **saved = z51_inline_enter(r, f);
        call_inner(r, e, NULL, false);
        z51_inline_leave(f, saved);
        return;
    }
    /* a recursive fn calling what can come back to it: its frame on the stack meanwhile, its
     * result kept round the restoring (in Y; a Z flag's as P) */
    int n = z51_saved_frame(r, f);
    for (int k = 0; k < n; k++) {
        EMIT(r, "lda %s.@frame+%d", cur->s->label, k), EMIT(r, "pha");
    }
    Z51M6Op fp;
    bool stacked = false;
    if (f->is_sig && !z51_m6_operand(r, e->a, &fp)) {   /* the pointer worked out first */
        z51_m6_value(r, e->a);
        EMIT(r, "pha"), EMIT(r, "txa"), EMIT(r, "pha");
        stacked = true;
    }
    call_inner(r, e, f->is_sig ? &fp : NULL, stacked);
    if (!n) {
        return;
    }
    bool in_a = f->rreg == Z51_R_A || f->rreg == Z51_R_AX, zero = f->rreg == Z51_F_ZERO;
    bool far = z51_is_far(r, f->rtype);   /* (Y its bank: A kept in a temporary) */
    Z51M6Op keep = far ? z51_m6_temp(r, 1) : mem("", 0);
    if (zero) {
        EMIT(r, "php"), EMIT(r, "pla");
    }
    if (far) {
        EMIT(r, "sta %s", z51_m6_text(r, &keep, 0));
    } else if (in_a || zero) {
        EMIT(r, "tay");
    }
    for (int k = n - 1; k >= 0; k--) {
        EMIT(r, "pla"), EMIT(r, "sta %s.@frame+%d", cur->s->label, k);
    }
    if (far) {
        EMIT(r, "lda %s", z51_m6_text(r, &keep, 0));
        z51_m6_free(r, 1);
    } else if (in_a || zero) {
        EMIT(r, "tya");
    }
    if (zero) {
        EMIT(r, "pha"), EMIT(r, "plp");
    }
}

void z51_m6_call(Z51 *r, Z51Node *e)
{
    if (e->builtin) {
        builtin(r, e, NULL);
    } else {
        call(r, e);
    }
}

/* ---------------------------------------------------------------- built-in functions */

/* A byte result in A, a word one in dst (NULL: A and X) */
static void word_result(Z51 *r, const Z51M6Op *dst, const Z51M6Op *from)
{
    copy_word(r, from, dst);
}

/* The address `a` into the pointer, unless it is a number (then *o reads it as it is). */
static void address(Z51 *r, Z51Node *a, Z51M6Op *o, bool keep_a)
{
    Z51Node *d = z51_synth(r, Z51_N_DEREF, a, Z51_T_BYTE);
    z51_m6_place(r, d, o, keep_a);
}

/* Where the word x is: its place, or a temporary it is worked out into (freed: read it at once) */
static void word_place(Z51 *r, Z51Node *x, Z51M6Op *o)
{
    if (!z51_m6_operand(r, x, o)) {
        *o = z51_m6_temp(r, 2);
        word_to(r, x, o);
        z51_m6_free(r, 2);
    }
}

/* A = the low byte of x when x is a word shifted right 1 to 7 places (its bits n to n + 7, its
 * sign none of them): on the 65816 the word in A of 16 bits, shifted there; on the 6502 the high
 * byte's bits carried in (lsr t / ror a, n times: the fewest bytes up to 2 places, 3 by size) or
 * the low byte's shifted down and the high byte's up (30 cycles at most, 18 bytes) */
static bool shifted_low(Z51 *r, Z51Node *x)
{
    if (x->kind != Z51_N_BIN || x->op != Z51_OP_SHR || x->b->kind != Z51_N_NUM ||
        x->b->value < 1 || x->b->value > 7) {
        return false;
    }
    int n = (int)x->b->value;
    Z51M6Op o;
    if (r->profile->cpu == Z51_CPU_65816) {
        word_place(r, x->a, &o);
        EMIT(r, "rep #0x20");
        z51_m6_use(r, "lda", &o, 0);
        shift_a(r, Z51_OP_SHR, n, false);
        EMIT(r, "sep #0x20");
        return true;
    }
    Z51M6Op t = z51_m6_temp(r, 1);   /* (before the word's: not its bytes) */
    const char *tt = z51_m6_text(r, &t, 0);
    word_place(r, x->a, &o);
    if (n <= 2 || (n == 3 && r->optimize == Z51_OPTIMIZE_SIZE)) {
        z51_m6_use(r, "lda", &o, 1), EMIT(r, "sta %s", tt);
        z51_m6_use(r, "lda", &o, 0);
        for (int i = 0; i < n; i++) {
            EMIT(r, "lsr %s", tt), EMIT(r, "ror a");
        }
    } else {
        z51_m6_use(r, "lda", &o, 0);
        shift_a(r, Z51_OP_SHR, n, false);
        EMIT(r, "sta %s", tt);
        z51_m6_use(r, "lda", &o, 1);
        shift_a(r, Z51_OP_SHL, 8 - n, false);
        EMIT(r, "ora %s", tt);
    }
    z51_m6_free(r, 1);
    return true;
}

/* A byte in A made a word in dst (NULL: A and X): its high byte its sign for a signed one */
static void widen_a(Z51 *r, bool sgn, const Z51M6Op *dst)
{
    Z51M6Op w = dst ? *dst : z51_m6_temp(r, 2);
    EMIT(r, "sta %s", z51_m6_text(r, &w, 0));
    if (sgn) {
        sign_of_a(r);
    } else {
        EMIT(r, "lda #0");
    }
    EMIT(r, "sta %s", z51_m6_text(r, &w, 1));
    if (!dst) {
        z51_m6_free(r, 2);
        word_result(r, NULL, &w);
    }
}

/* The three arguments of a runtime's routine into @r0, @r2 and @r4 (`byte` the one that is a
 * byte, or -1): those that need code first (a call or the runtime in one would undo the others),
 * each but the last of them on the stack meanwhile; the operands last */
static void runtime_args(Z51 *r, Z51Node **args, int byte)
{
    Z51M6Op slots[3];
    int order[3], size[3], nh = 0, n = 0;
    Z51M6Op o;
    z51_m6_rt_slots(r, slots);
    for (int k = 0; k < 3; k++) {   /* (the addresses 3 bytes with far pointers) */
        size[k] = k == byte ? 1 : k < 2 ? z51_far_size(r, Z51_T_BYTE) : 2;
    }
    for (int k = 0; k < 3; k++) {   /* those with code, then the operands */
        if (!z51_m6_operand(r, args[k], &o)) {
            order[n++] = k, nh++;
        }
    }
    for (int k = 0; k < 3; k++) {
        if (z51_m6_operand(r, args[k], &o)) {
            order[n++] = k;
        }
    }
    for (int i = 0; i < 3; i++) {
        int k = order[i];
        if (k == byte) {
            z51_m6_byte(r, args[k]), EMIT(r, "sta %s", z51_m6_text(r, &slots[k], 0));
        } else if (size[k] == 3) {
            ptr_to(r, args[k], &slots[k]);
        } else {
            word_to(r, args[k], &slots[k]);
        }
        for (int b = 0; i < nh - 1 && b < size[k]; b++) {
            EMIT(r, "lda %s", z51_m6_text(r, &slots[k], b)), EMIT(r, "pha");
        }
    }
    for (int i = nh - 2; i >= 0; i--) {
        for (int b = size[order[i]] - 1; b >= 0; b--) {
            EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &slots[order[i]], b));
        }
    }
}

void z51_m6_rt_slots(const Z51 *r, Z51M6Op slots[3])
{
    slots[0] = mem("@r0", 0);
    slots[1] = mem(r->far_ptrs ? "@r3" : "@r2", 0);
    slots[2] = mem(r->far_ptrs ? "@r6" : "@r4", 0);
}

/* ---------------------------------------------------------------- bits fields */

/* A bits field's place: its container's byte (k: 1 the high one) and the field's first bit
 * there; false when it is across a word's two bytes */
static bool bits_in_byte(Z51 *r, const Z51Node *e, int *k, int *off)
{
    bool word = z51_size_of(r, e->a->type) == 2;
    int o = e->f->off;
    if (word && o < 8 && o + e->f->width > 8) {
        return false;
    }
    *k = word && o >= 8, *off = o - 8 * *k;
    return true;
}

/* A = byte k of a bits field's container */
static void container_byte(Z51 *r, Z51Node *e, int k)
{
    Z51M6Op o;
    if (z51_size_of(r, e->a->type) == 2) {
        word_place(r, e->a, &o);
        z51_m6_use(r, "lda", &o, k);
    } else {
        z51_m6_byte(r, e->a);
    }
}

/* A bits field read: shifted down and masked; a byte in A, a word in dst (NULL: A and X) */
static void bits_read(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    int32_t mask = (int32_t)((1u << e->f->width) - 1);
    int k, off;
    if (bits_in_byte(r, e, &k, &off)) {
        container_byte(r, e, k);
        for (int i = 0; i < off; i++) {
            EMIT(r, "lsr a");
        }
        if (off + e->f->width < 8) {
            EMIT(r, "and #%d", (int)mask);
        }
        if (z51_word_like(r, e->type)) {
            widen_a(r, false, dst);
        }
        return;
    }
    Z51M6Op w = dst ? *dst : z51_m6_temp(r, 2);   /* across the two bytes */
    word_to(r, e->a, &w);
    for (int i = 0; i < e->f->off; i++) {
        EMIT(r, "lsr %s", z51_m6_text(r, &w, 1)), EMIT(r, "ror %s", z51_m6_text(r, &w, 0));
    }
    for (int b = 1; b >= 0; b--) {
        EMIT(r, "lda %s", z51_m6_text(r, &w, b)), EMIT(r, "and #%d", (int)(mask >> 8 * b & 0xFF));
        if (b || z51_word_like(r, e->type)) {
            EMIT(r, "sta %s", z51_m6_text(r, &w, b));
        }
    }
    if (!dst) {
        z51_m6_free(r, 2);
        if (z51_word_like(r, e->type)) {
            word_result(r, NULL, &w);
        }
    }
}

/* A bits field written: the value masked and shifted up, the container's other bits kept (a
 * 1-bit field's constant by ora or and) */
void z51_m6_bits_assign(Z51 *r, Z51Node *target, Z51Node *value)
{
    int32_t mask = (int32_t)((1u << target->f->width) - 1);
    int k, off;
    Z51M6Op p, t;
    if (bits_in_byte(r, target, &k, &off)) {
        int keep = ~(mask << off) & 0xFF;
        if (value->kind == Z51_N_NUM && target->f->width == 1) {
            z51_m6_place(r, target->a, &p, false);
            z51_m6_use(r, "lda", &p, k);
            EMIT(r, value->value & 1 ? "ora #%d" : "and #%d", value->value & 1 ? 1 << off : keep);
            z51_m6_use(r, "sta", &p, k);
            return;
        }
        t = z51_m6_temp(r, 1);
        z51_m6_byte(r, value);
        EMIT(r, "and #%d", (int)mask);
        for (int i = 0; i < off; i++) {
            EMIT(r, "asl a");
        }
        EMIT(r, "sta %s", z51_m6_text(r, &t, 0));
        z51_m6_place(r, target->a, &p, false);
        z51_m6_use(r, "lda", &p, k);
        EMIT(r, "and #%d", keep), EMIT(r, "ora %s", z51_m6_text(r, &t, 0));
        z51_m6_use(r, "sta", &p, k);
        z51_m6_free(r, 1);
        return;
    }
    int32_t keep = ~(mask << target->f->off) & 0xFFFF;   /* across the two bytes */
    t = z51_m6_temp(r, 2);
    word_to(r, value, &t);
    for (int b = 0; b < 2; b++) {
        EMIT(r, "lda %s", z51_m6_text(r, &t, b)), EMIT(r, "and #%d", (int)(mask >> 8 * b & 0xFF));
        EMIT(r, "sta %s", z51_m6_text(r, &t, b));
    }
    for (int i = 0; i < target->f->off; i++) {
        EMIT(r, "asl %s", z51_m6_text(r, &t, 0)), EMIT(r, "rol %s", z51_m6_text(r, &t, 1));
    }
    z51_m6_place(r, target->a, &p, false);
    for (int b = 0; b < 2; b++) {
        z51_m6_use(r, "lda", &p, b), EMIT(r, "and #%d", (int)(keep >> 8 * b & 0xFF));
        EMIT(r, "ora %s", z51_m6_text(r, &t, b)), z51_m6_use(r, "sta", &p, b);
    }
    z51_m6_free(r, 2);
}

/* byte(), word(), fix(), int(), frac()...: a whole number to and from 8.8 its integer part,
 * frac() 8.8's low byte, a word to a byte its low byte */
static void convert(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51Node *x = e->args[0];
    int from = x->type, to = e->type;
    bool ffix = z51_is_fixed(from), tfix = z51_is_fixed(to);
    Z51M6Op o;
    if (from == Z51_T_BOOL) {
        z51_m6_bool(r, x);
    } else if (z51_word_like(r, from)) {
        int k = e->builtin == Z51_B_FRAC ? 0 : ffix && !tfix ? 1 : z51_byte_like(r, to) ? 0 : -1;
        if (k < 0 && (ffix || !tfix)) {   /* the same bits */
            if (dst) {
                word_to(r, x, dst);
            } else {
                z51_m6_word_ax(r, x);
            }
            return;
        }
        if (k != 0 || !shifted_low(r, x)) {
            word_place(r, x, &o);
            z51_m6_use(r, "lda", &o, k < 0 ? 0 : k);
        }
        if (k < 0) {   /* a word as 8.8's integer part: its low byte */
            from = Z51_T_BYTE;
        }
    } else {
        z51_m6_byte(r, x);
    }
    if (tfix && !ffix) {   /* the integer part */
        if (dst) {
            EMIT(r, "sta %s", z51_m6_text(r, dst, 1));
            EMIT(r, "lda #0"), EMIT(r, "sta %s", z51_m6_text(r, dst, 0));
        } else {
            EMIT(r, "tax"), EMIT(r, "lda #0");
        }
    } else if (z51_word_like(r, to)) {
        widen_a(r, from == Z51_T_SBYTE || from == Z51_T_SFIX, dst);
    }
}

/* x and y, words: x into *w (dst, unless y is read from there), y's place *p. The temporaries
 * taken given back. */
static int word_two(Z51 *r, Z51Node *x, Z51Node *y, const Z51M6Op *dst, Z51M6Op *w, Z51M6Op *p)
{
    int taken = 0;
    bool saved = false;
    if (!z51_m6_operand(r, y, p)) {   /* y into a temporary (on the stack round a call in x) */
        *p = z51_m6_temp(r, 2), taken = 2;
        word_to(r, y, p);
        if (z51_m6_has_call(x)) {
            for (int k = 0; k < 2; k++) {
                EMIT(r, "lda %s", z51_m6_text(r, p, k)), EMIT(r, "pha");
            }
            saved = true;
        }
    }
    if (dst && !overlaps(p, dst)) {
        *w = *dst;
    } else {
        *w = z51_m6_temp(r, 2), taken += 2;
    }
    word_to(r, x, w);
    if (saved) {
        for (int k = 1; k >= 0; k--) {
            EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, p, k));
        }
    }
    return taken;
}

/* min() and max(): the other one taken unless the first is less (more); signed ones compared by
 * the overflow (N after sbc and V's correction) */
static void min_max(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51Node *x = e->args[0], *y = e->args[1];
    bool sgn = z51_is_signed(e->type), min = e->builtin == Z51_B_MIN;
    const char *keep = z51_new_label(r), *flag = z51_new_label(r);
    const char *cond = sgn ? (min ? "mi" : "pl") : (min ? "cc" : "cs");
    Z51M6Op p, w;
    int taken;
    if (x->kind == Z51_N_NUM && y->kind != Z51_N_NUM) {
        Z51Node *t = x;   /* (either way round) */
        x = y, y = t;
    }
    if (z51_byte_like(r, e->type)) {
        byte_pair(r, x, y, &p, &taken);
        if (!sgn) {
            z51_m6_use(r, "cmp", &p, 0);
            branch(r, cond, keep);
            z51_m6_use(r, "lda", &p, 0);
            z51_label(r, keep);
        } else {   /* x kept in a temporary while the sign of x - y is found */
            w = z51_m6_temp(r, 1), taken++;
            EMIT(r, "sta %s", z51_m6_text(r, &w, 0));
            EMIT(r, "sec"), z51_m6_use(r, "sbc", &p, 0);
            EMIT(r, "bvc %s", flag), EMIT(r, "eor #128");
            z51_label(r, flag);
            branch(r, cond, keep);
            z51_m6_use(r, "lda", &p, 0), EMIT(r, "sta %s", z51_m6_text(r, &w, 0));
            z51_label(r, keep);
            EMIT(r, "lda %s", z51_m6_text(r, &w, 0));
        }
        z51_m6_free(r, taken);
        return;
    }
    taken = word_two(r, x, y, dst, &w, &p);
    EMIT(r, "lda %s", z51_m6_text(r, &w, 0)), z51_m6_use(r, "cmp", &p, 0);
    EMIT(r, "lda %s", z51_m6_text(r, &w, 1)), z51_m6_use(r, "sbc", &p, 1);
    if (sgn) {
        EMIT(r, "bvc %s", flag), EMIT(r, "eor #128");
        z51_label(r, flag);
    }
    branch(r, cond, keep);
    copy_word(r, &p, &w);
    z51_label(r, keep);
    word_result(r, dst, &w);
    z51_m6_free(r, taken);
}

/* abs(): negated when its sign bit is set */
static void absolute(Z51 *r, Z51Node *x, const Z51M6Op *dst)
{
    const char *keep = z51_new_label(r);
    if (z51_byte_like(r, x->type)) {   /* (cmp's carry the 1 of the two's complement) */
        z51_m6_byte(r, x);
        EMIT(r, "cmp #128"), branch(r, "cc", keep);
        EMIT(r, "eor #255"), EMIT(r, "adc #0");
        z51_label(r, keep);
        return;
    }
    Z51M6Op w = dst ? *dst : z51_m6_temp(r, 2);
    word_to(r, x, &w);
    EMIT(r, "lda %s", z51_m6_text(r, &w, 1)), branch(r, "pl", keep);
    EMIT(r, "sec");
    for (int k = 0; k < 2; k++) {
        EMIT(r, "lda #0"), EMIT(r, "sbc %s", z51_m6_text(r, &w, k));
        EMIT(r, "sta %s", z51_m6_text(r, &w, k));
    }
    z51_label(r, keep);
    if (!dst) {
        z51_m6_free(r, 2);
        word_result(r, NULL, &w);
    }
}

/* clear(a, v): every element of a v. Bytes at a fixed address by X; else by the runtime's
 * @fill, or the first element v and copied on by @copy (forwards: each from the one before) */
static void clear(Z51 *r, Z51Node *a, Z51Node *v)
{
    Z51TypeInfo *t = z51_ty(r, a->type);
    int esize = z51_size_of(r, t->elem), total = t->size;
    const char *base;
    int32_t off;
    Z51M6Op s[3];
    z51_m6_rt_slots(r, s);
    Z51Node *at = z51_synth(r, Z51_N_ADDR, a, r->far_ptrs ? z51_ptr_to(r, a->type) : Z51_T_WORD);
    if (esize == 1 && total <= 256 && z51_fixed(r, a, &base, &off)) {
        const char *loop = z51_new_label(r);
        z51_m6_byte(r, v);
        EMIT(r, "ldx #%d", total & 0xFF);
        z51_label(r, loop);
        EMIT(r, "sta %s+%d,x", base, (int)off - 1);
        EMIT(r, "dex"), branch(r, "ne", loop);
        return;
    }
    if (esize == 1) {
        z51_m6_byte(r, v), EMIT(r, "sta %s", z51_m6_text(r, &s[1], 0));
        ptr_to(r, at, &s[0]);
        for (int k = 0; k < 2; k++) {
            EMIT(r, "lda #%d", total >> 8 * k & 0xFF), EMIT(r, "sta %s", z51_m6_text(r, &s[2], k));
        }
        z51_m6_call_rt(r, "@fill");
        return;
    }
    z51_m6_assign(r, z51_element(r, a, 0), v);
    if (total <= esize) {
        return;
    }
    ptr_to(r, at, &s[1]);   /* (the second element from the first: the bank the same) */
    EMIT(r, "clc");
    for (int k = 0; k < z51_far_size(r, Z51_T_BYTE); k++) {
        EMIT(r, "lda %s", z51_m6_text(r, &s[1], k));
        if (k < 2) {
            EMIT(r, "adc #%d", k ? 0 : esize);
        }
        EMIT(r, "sta %s", z51_m6_text(r, &s[0], k));
    }
    for (int k = 0; k < 2; k++) {
        EMIT(r, "lda #%d", (total - esize) >> 8 * k & 0xFF);
        EMIT(r, "sta %s", z51_m6_text(r, &s[2], k));
    }
    z51_m6_call_rt(r, "@copy");
}

static void builtin(Z51 *r, Z51Node *e, const Z51M6Op *dst)
{
    Z51Node *x = e->nargs > 0 ? e->args[0] : NULL, *y = e->nargs > 1 ? e->args[1] : NULL;
    Z51M6Op o, t, r0 = mem("@r0", 0), r2 = mem("@r2", 0), r4 = mem("@r4", 0);
    switch (e->builtin) {
    case Z51_B_BYTE:
    case Z51_B_SBYTE:
    case Z51_B_WORD:
    case Z51_B_SWORD:
    case Z51_B_FIX:
    case Z51_B_SFIX:
    case Z51_B_INT:
    case Z51_B_FRAC: convert(r, e, dst); return;
    case Z51_B_HI:
    case Z51_B_LO:
        if (e->builtin == Z51_B_HI || !shifted_low(r, x)) {
            word_place(r, x, &o);
            z51_m6_use(r, "lda", &o, e->builtin == Z51_B_HI);
        }
        return;
    case Z51_B_WORD2: {   /* word(h, l) */
        Z51M6Op w = dst ? *dst : z51_m6_temp(r, 2);
        if (z51_m6_has_call(x)) {
            z51_m6_byte(r, x), EMIT(r, "pha");
            z51_m6_byte(r, y), EMIT(r, "sta %s", z51_m6_text(r, &w, 0));
            EMIT(r, "pla"), EMIT(r, "sta %s", z51_m6_text(r, &w, 1));
        } else {
            z51_m6_byte(r, y), EMIT(r, "sta %s", z51_m6_text(r, &w, 0));
            z51_m6_byte(r, x), EMIT(r, "sta %s", z51_m6_text(r, &w, 1));
        }
        if (!dst) {
            z51_m6_free(r, 2);
            word_result(r, NULL, &w);
        }
        return;
    }
    case Z51_B_PEEK:
        address(r, x, &o, false);
        z51_m6_use(r, "lda", &o, 0);
        return;
    case Z51_B_PEEKW:
        address(r, x, &o, false);
        if (dst) {
            copy_word(r, &o, dst);
        } else {
            z51_m6_use(r, "lda", &o, 1), EMIT(r, "tax"), z51_m6_use(r, "lda", &o, 0);
        }
        return;
    case Z51_B_POKE:
        z51_m6_byte(r, y);
        address(r, x, &o, true);
        z51_m6_use(r, "sta", &o, 0);
        return;
    case Z51_B_POKEW:
        t = z51_m6_temp(r, 2);
        word_to(r, y, &t);
        address(r, x, &o, false);
        z51_m6_free(r, 2);
        for (int k = 0; k < 2; k++) {
            EMIT(r, "lda %s", z51_m6_text(r, &t, k)), z51_m6_use(r, "sta", &o, k);
        }
        return;
    case Z51_B_HALT:
        if (z51_banks_apart(r) && z51_fn_bank(r->cur) >= 0) {
            r->m6_near_halt = true;
            EMIT(r, "jsl @near.halt");
        } else {
            EMIT(r, "jsr @halt");
        }
        return;
    case Z51_B_DI: EMIT(r, "sei"); return;
    case Z51_B_EI: EMIT(r, "cli"); return;
    case Z51_B_ROL: z51_m6_byte(r, x), EMIT(r, "cmp #128"), EMIT(r, "rol a"); return;
    case Z51_B_ROR: z51_m6_byte(r, x), EMIT(r, "pha"), EMIT(r, "lsr a"), EMIT(r, "pla"),
                    EMIT(r, "ror a"); return;
    case Z51_B_SWAP:
        z51_m6_byte(r, x);
        EMIT(r, "asl a"), EMIT(r, "adc #128"), EMIT(r, "rol a");
        EMIT(r, "asl a"), EMIT(r, "adc #128"), EMIT(r, "rol a");
        return;
    case Z51_B_COPY:
    case Z51_B_FILL: {   /* the runtime's: @r0 the destination, @r2 the source or the value, @r4
                            the count */
        Z51Node *z = e->args[2];
        if (z->kind == Z51_N_NUM && !(z->value & 0xFFFF)) {
            return;
        }
        runtime_args(r, e->args, e->builtin == Z51_B_FILL ? 1 : -1);
        z51_m6_call_rt(r, e->builtin == Z51_B_COPY ? "@copy" : "@fill");
        return;
    }
    case Z51_B_MIN:
    case Z51_B_MAX: min_max(r, e, dst); return;
    case Z51_B_ABS: absolute(r, x, dst); return;
    case Z51_B_SIN:
    case Z51_B_COS:   /* the runtime's: X says which */
        word_to(r, x, &r0);
        EMIT(r, "ldx #%d", e->builtin == Z51_B_SIN ? 0 : 64), z51_m6_call_rt(r, "@sincos");
        word_result(r, dst, &r4);
        return;
    case Z51_B_SQRT:
        word_to(r, x, &r0);
        z51_m6_call_rt(r, "@sqrtfix");
        word_result(r, dst, &r2);
        return;
    case Z51_B_CLEAR: clear(r, x, y); return;
    }
    z51_err_at(r, e->line, e->col, "%s on the 6502: not made yet", e->name ? e->name : "this");
}
