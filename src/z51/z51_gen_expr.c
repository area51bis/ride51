/*
 * z51/z51_gen_expr.c - Code generation: expressions and conditions.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- expressions */

enum { CC_Z, CC_NZ, CC_C, CC_NC, CC_ALWAYS, CC_NEVER, CC_NONE };
static const char *cc_names[] = { "z", "nz", "c", "nc" };
static int cc_not(int cc)
{
    static const int n[] = { CC_NZ, CC_Z, CC_NC, CC_C, CC_NEVER, CC_ALWAYS };
    return n[cc];
}

void z51_gen_value(Z51 *r, Z51Node *e)
{
    if (z51_m6(r)) {
        z51_m6_value(r, e);
        return;
    }
    if (z51_word_like(r, e->type)) {
        z51_gen_word(r, e);
    } else {
        z51_gen_byte(r, e);
    }
}

/* A = L op R for add a, / sub / and / or / xor / cp: R as a number, (hl) or a register */
/* a byte value whose code needs A alone (and HL): no BC, DE or the stack, so a value can wait in B
 * meanwhile (a place, a number, a unary or a shift by a number of one, an operation with a number)
 */
static bool a_only(Z51 *r, Z51Node *e)
{
    if (!e || !z51_byte_like(r, e->type)) {
        return false;
    }
    if (z51_is_simple(r, e)) {
        return true;
    }
    if (e->kind == Z51_N_UN && (e->op == '~' || e->op == '-')) {
        return a_only(r, e->a);
    }
    if (e->kind == Z51_N_BIN && e->b && e->b->kind == Z51_N_NUM &&
        (e->op == '+' || e->op == '-' || e->op == '&' || e->op == '|' || e->op == '^' ||
         ((e->op == Z51_OP_SHL || e->op == Z51_OP_SHR) && !z51_is_signed(e->type)))) {
        return a_only(r, e->a);
    }
    if (e->kind == Z51_N_BIN && e->a && e->a->kind == Z51_N_NUM &&
        (e->op == '+' || e->op == '&' || e->op == '|' || e->op == '^')) {
        return a_only(r, e->b); /* the number first: the operation turns round */
    }
    return false;
}

/* a byte value whose code leaves BC and the stack alone, so that a value can wait in B meanwhile:
 * what a_only takes, and a byte read through a pointer variable or from an array at a fixed address
 * with a number or an A-only index (HL, DE and A do it) */
static bool keeps_b(Z51 *r, Z51Node *e)
{
    if (a_only(r, e)) {
        return true;
    }
    if (!e || !z51_byte_like(r, e->type) || e->type == Z51_T_BOOL) {
        return false;
    }
    const char *b;
    int32_t o;
    if (e->kind == Z51_N_DEREF) {
        return z51_is_simple(r, e->a) && e->a->kind != Z51_N_NUM;
    }
    if (e->kind == Z51_N_FIELD && !e->f->width &&
        z51_size_of(r, e->type) == 1) { /* a struct's at its place, p.x, e.x */
        return z51_fixed(r, e, &b, &o) || (e->a->kind == Z51_N_DEREF && z51_is_simple(r, e->a->a) &&
                                           e->a->a->kind != Z51_N_NUM);
    }
    if (e->kind == Z51_N_INDEX && z51_size_of(r, e->type) == 1) {
        Z51Node *a = e->a, *i = e->b;
        bool arr = z51_kind_of(r, a->type) == Z51_TY_ARRAY;
        bool base_ok =
            arr ? z51_fixed(r, a, &b, &o) : (z51_is_simple(r, a) && a->kind != Z51_N_NUM);
        return base_ok && (i->kind == Z51_N_NUM || (i->type == Z51_T_BYTE && a_only(r, i)));
    }
    return false;
}

/* A = L, B = R */
static void byte_pair(Z51 *r, Z51Node *L, Z51Node *R)
{
    if (R->kind == Z51_N_NUM || R->kind == Z51_N_IMM) {
        z51_gen_byte(r, L);
        if (R->kind == Z51_N_IMM) {
            z51_emit(r, "ld b,%s", z51_imm_read(r, R));
        } else {
            z51_emit(r, "ld b,%d", (int)(R->value & 0xFF));
        }
        return;
    }
    z51_gen_byte(r, R);
    if (keeps_b(r, L)) {
        z51_emit(r, "ld b,a");
        z51_gen_byte(r, L);
    } else {
        z51_emit(r, "push af");
        z51_gen_byte(r, L);
        z51_emit(r, "pop bc");
    }
}

static void byte_op(Z51 *r, Z51Node *L, Z51Node *R, const char *ins)
{
    if (R->kind == Z51_N_NUM) {
        z51_gen_byte(r, L);
        z51_emit(r, "%s%d", ins, (int)(R->value & 0xFF));
    } else if (R->kind == Z51_N_IMM) { /* its value in this instruction (D-071) */
        z51_gen_byte(r, L);
        z51_emit(r, "%s%s", ins, z51_imm_read(r, R));
    } else if (z51_is_simple(r, R)) {
        z51_gen_byte(r, L);
        z51_emit(r, "ld hl,%s", z51_ref(r, R));
        z51_emit(r, "%s(hl)", ins);
    } else {
        byte_pair(r, L, R), z51_emit(r, "%sb", ins);
    }
}


/* HL = L, DE = R */
static void word_pair(Z51 *r, Z51Node *L, Z51Node *R)
{
    if (R->kind == Z51_N_NUM) {
        z51_gen_word(r, L);
        z51_emit(r, "ld de,%d", (int)(R->value & 0xFFFF));
    } else if (R->kind == Z51_N_IMM) {
        z51_gen_word(r, L);
        z51_emit(r, "ld de,%s", z51_imm_read(r, R));
    } else if (z51_is_simple(r, R)) {
        z51_gen_word(r, L);
        z51_emit(r, "ld de,(%s)", z51_ref(r, R));
    } else {
        z51_gen_word(r, R);
        if (z51_is_simple(r, L)) {
            z51_emit(r, "ex de,hl");
            z51_gen_word(r, L);
        } else {
            z51_emit(r, "push hl");
            z51_gen_word(r, L);
            z51_emit(r, "pop de");
        }
    }
}

/* A = A * k */
static void byte_mul_const(Z51 *r, int32_t k)
{
    k &= 0xFF;
    if (!k) {
        z51_emit(r, "xor a");
        return;
    }
    int top = 7;
    while (!(k & (1 << top))) {
        top--;
    }
    if (k & (k - 1)) {
        z51_emit(r, "ld c,a");
    }
    for (int b = top - 1; b >= 0; b--) {
        z51_emit(r, "add a,a");
        if (k & (1 << b)) {
            z51_emit(r, "add a,c");
        }
    }
}

/* HL = HL * k (DE changed) */
void z51_word_mul_const(Z51 *r, int32_t k)
{
    k &= 0xFFFF;
    if (k == 1) {
        return;
    }
    if (!k) {
        z51_emit(r, "ld hl,0");
        return;
    }
    int top = 15;
    while (!(k & (1 << top))) {
        top--;
    }
    if (k & (k - 1)) {
        z51_emit(r, "ld d,h"), z51_emit(r, "ld e,l");
    }
    for (int b = top - 1; b >= 0; b--) {
        z51_emit(r, "add hl,hl");
        if (k & (1 << b)) {
            z51_emit(r, "add hl,de");
        }
    }
}

/* a shift by a count in B (B and the value's register changed) */
static void shift_loop(Z51 *r, const char *step1, const char *step2)
{
    const char *top = z51_new_label(r), *test = z51_new_label(r);
    z51_emit(r, "inc b");
    z51_emit(r, "jr %s", test);
    z51_label(r, top);
    z51_emit(r, "%s", step1);
    if (step2) {
        z51_emit(r, "%s", step2);
    }
    z51_label(r, test);
    z51_emit(r, "djnz %s", top);
}

/* (x >> 1) | (y << 7) and (x << 1) | (y >> 7), a byte shifted with a bit of another (a sprite's
 * bytes moved a pixel): y's bit through the carry, RRA / RLA, x loaded in between (a load: the
 * carry stays) */
static bool gen_through_carry(Z51 *r, Z51Node *a, Z51Node *b)
{
    Z51Node *pairs[2][2] = { { a, b }, { b, a } };
    for (int t = 0; t < 2; t++) {
        Z51Node *x = pairs[t][0], *y = pairs[t][1]; /* x shifted by 1, y by 7 */
        if (x->kind != Z51_N_BIN || y->kind != Z51_N_BIN || x->b->kind != Z51_N_NUM ||
            y->b->kind != Z51_N_NUM) {
            continue;
        }
        if (z51_is_signed(x->type) || z51_is_signed(y->type) || z51_size_of(r, x->type) != 1 ||
            z51_size_of(r, y->type) != 1) {
            continue;
        }
        bool right =
            x->op == Z51_OP_SHR && x->b->value == 1 && y->op == Z51_OP_SHL && y->b->value == 7;
        bool left =
            x->op == Z51_OP_SHL && x->b->value == 1 && y->op == Z51_OP_SHR && y->b->value == 7;
        /* x a variable (LD A,(x): no flags; a number may be XOR A) */
        if ((!right && !left) || x->a->kind == Z51_N_NUM || !z51_is_simple(r, x->a) ||
            z51_size_of(r, x->a->type) != 1) {
            continue;
        }
        z51_gen_byte(r, y->a);
        z51_emit(r, right ? "rra" : "rla");
        z51_gen_byte(r, x->a);
        z51_emit(r, right ? "rra" : "rla");
        return true;
    }
    return false;
}

/* HL = 0 - HL */
static void neg_hl(Z51 *r)
{
    z51_emit(r, "xor a"), z51_emit(r, "sub l"), z51_emit(r, "ld l,a");
    z51_emit(r, "sbc a,a"), z51_emit(r, "sub h"), z51_emit(r, "ld h,a");
}

static bool udiv_a_const(Z51 *r, Z51Node *L, int d, bool mod, bool any);
static void gen_byte_binary(Z51 *r, Z51Node *e)
{
    Z51Node *L = e->a, *R = e->b;
    int32_t k = R->kind == Z51_N_NUM ? R->value & 0xFF : -1;
    if ((e->op == '+' || e->op == '&' || e->op == '|' || e->op == '^') &&
        L->kind == Z51_N_IMM && R->kind != Z51_N_NUM && R->kind != Z51_N_IMM) {
        L = e->b, R = e->a; /* the imm parameter the instruction's value (D-071) */
    }
    switch (e->op) {
    case '+':
        if (L->kind == Z51_N_NUM && R->kind != Z51_N_NUM) {
            L = e->b, R = e->a, k = R->value & 0xFF;
        }
        if (k >= 1 && k <= 2) {
            z51_gen_byte(r, L);
            while (k--) {
                z51_emit(r, "inc a");
            }
        } else {
            byte_op(r, L, R, "add a,");
        }
        return;
    case '-':
        if (k >= 1 && k <= 2) {
            z51_gen_byte(r, L);
            while (k--) {
                z51_emit(r, "dec a");
            }
        } else {
            byte_op(r, L, R, "sub ");
        }
        return;
    case '&':
    case '|':
    case '^':
        if (e->op == '|' && gen_through_carry(r, L, R)) {
            return;
        }
        if (L->kind == Z51_N_NUM && R->kind != Z51_N_NUM) {
            L = e->b, R = e->a;
        }
        byte_op(r, L, R, e->op == '&' ? "and " : e->op == '|' ? "or " : "xor ");
        return;
    case '*':
        if (L->kind == Z51_N_NUM && R->kind != Z51_N_NUM) {
            L = e->b, R = e->a, k = R->value & 0xFF;
        }
        if (k >= 0) {
            z51_gen_byte(r, L);
            byte_mul_const(r, k);
        } else {
            byte_pair(r, L, R);
            z51_emit(r, "call @mul8");
            r->use_mul8 = true;
        }
        return;
    case '/':
    case '%': {
        bool sgn = z51_is_signed(e->type), mod = e->op == '%';
        int d = sgn ? (int)(int8_t)(k & 0xFF) : (int)k; /* (a signed one's number as it is) */
        if (!sgn && k > 0 && udiv_a_const(r, L, (int)k, mod, false)) {
            return;
        }
        if (sgn && d > 0 && z51_signed_div_inline(r)) { /* |x| divided, the sign put back: C's */
            const char *done = z51_new_label(r);
            z51_gen_byte(r, L);
            z51_emit(r, "ld c,a"), z51_emit(r, "push bc"); /* x: its sign */
            z51_z80_family(r)->abs_a(r);
            if (udiv_a_const(r, NULL, d, mod, true)) {
                z51_emit(r, "pop bc"), z51_emit(r, "bit 7,c"), z51_emit(r, "jr z,%s", done),
                    z51_emit(r, "neg");
                z51_label(r, done);
                return;
            }
            z51_emit(r, "pop bc"); /* (cannot happen: every d from 1 has a way) */
        }
        byte_pair(r, L, R);
        z51_emit(r, sgn ? "call @div8s" : "call @div8");
        if (e->op == '%') {
            z51_emit(r, "ld a,c");
        }
        r->use_div8 = true, r->use_div8s |= sgn;
        return;
    }
    case Z51_OP_SHL:
    case Z51_OP_SHR: {
        const char *right = z51_is_signed(e->type) ? "sra a" : "srl a";
        if (k >= 0) {
            z51_gen_byte(r, L);
            if (k >= 8 && e->op == Z51_OP_SHR && z51_is_signed(e->type)) {
                z51_emit(r, "add a,a"), z51_emit(r, "sbc a,a"); /* the sign */
            } else if (k >= 8) {
                z51_emit(r, "xor a");
            } else if (e->op == Z51_OP_SHL &&
                       k >= 5) { /* rotated the other way, the low bits cleared */
                for (int i = 0; i < 8 - k; i++) {
                    z51_emit(r, "rrca");
                }
                z51_emit(r, "and %d", (0xFF << k) & 0xFF);
            } else if (e->op == Z51_OP_SHR && !z51_is_signed(e->type) &&
                       k >= 2) { /* rotated, the high bits cleared */
                for (int i = 0; i < (k >= 5 ? 8 - k : k); i++) {
                    z51_emit(r, k >= 5 ? "rlca" : "rrca");
                }
                z51_emit(r, "and %d", 0xFF >> k);
            } else {
                for (int i = 0; i < k; i++) {
                    z51_emit(r, "%s", e->op == Z51_OP_SHL ? "add a,a" : right);
                }
            }
            return;
        }
        byte_pair(r, L, R);
        shift_loop(r, e->op == Z51_OP_SHL ? "add a,a" : right, NULL);
        return;
    }
    }
}

/* A = x / d or x % d, unsigned, d a number from 1 (x: L made into A, or NULL: A already): a shift
 * or a mask for a power of two, else (x * m) >> s when the mode takes it (z51_div8_reciprocal);
 * any: d's way taken whatever the mode (the caller weighed it). False: nothing written */
static bool udiv_a_const(Z51 *r, Z51Node *L, int d, bool mod, bool any)
{
    int sh = z51_log2_exact(d), m = 0, sr = 0;
    if (sh < 0 && !z51_div8_reciprocal(r, d, &m, &sr) &&
        !(any && z51_div8_reciprocal_any(d, &m, &sr))) {
        return false;
    }
    if (L) {
        z51_gen_byte(r, L);
    }
    if (sh >= 0) {
        if (mod) {
            z51_emit(r, "and %d", d - 1);
        } else {
            for (int i = 0; i < sh; i++) {
                z51_emit(r, "srl a");
            }
        }
        return true;
    }
    bool nine = m > 255; /* x * (m - 256) / 256 + x: nine bits */
    if (mod || nine) {
        z51_emit(r, "ld b,a"); /* x, added back or for x - q * d */
    }
    z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
    z51_word_mul_const(r, nine ? m - 256 : m);
    z51_emit(r, "ld a,h");
    if (nine) {
        z51_emit(r, "add a,b"), z51_emit(r, "rra"); /* the carry: the ninth bit */
    }
    for (int i = nine ? 9 : 8; i < sr; i++) {
        z51_emit(r, "srl a");
    }
    if (mod) {
        byte_mul_const(r, d);
        z51_emit(r, "ld c,a"), z51_emit(r, "ld a,b"), z51_emit(r, "sub c");
    }
    return true;
}

void z51_gen_byte(Z51 *r, Z51Node *e)
{
    if (e->type == Z51_T_BOOL) {
        z51_gen_bool(r, e);
        return;
    }
    switch (e->kind) {
    case Z51_N_NUM:
        if (e->value & 0xFF) {
            z51_emit(r, "ld a,%d", (int)(e->value & 0xFF));
        } else {
            z51_emit(r, "xor a");
        }
        return;
    case Z51_N_IMM: z51_emit(r, "ld a,%s", z51_imm_read(r, e)); return;
    case Z51_N_NAME:
    case Z51_N_INDEX:
    case Z51_N_DEREF: z51_load_byte(r, e); return;
    case Z51_N_FIELD:
        if (e->f->width) {
            z51_gen_bits_field(r, e);
        } else {
            z51_load_byte(r, e);
        }
        return;
    case Z51_N_CAST: z51_gen_byte(r, e->a); return;
    case Z51_N_UN:
        z51_gen_byte(r, e->a);
        z51_emit(r, e->op == '-' ? "neg" : "cpl");
        return;
    case Z51_N_BIN: gen_byte_binary(r, e); return;
    case Z51_N_CALL:
        if (e->builtin) {
            z51_gen_builtin(r, e);
        } else {
            z51_gen_call(r, e);
        }
        return;
    }
}

static bool hl_free(Z51 *r, Z51Node *e);

/* a byte made a word without its sign (word(b), or b widened where a word goes): the byte, or NULL
 */
static Z51Node *unsigned_byte(Z51 *r, Z51Node *e)
{
    Z51Node *b = NULL;
    if (e->kind == Z51_N_WIDEN && !e->op) {
        b = e->a;
    } else if (e->kind == Z51_N_CALL && e->builtin == Z51_B_WORD && e->nargs == 1) {
        b = e->args[0];
    }
    return b && b->kind != Z51_N_NUM && z51_byte_like(r, b->type) && b->type != Z51_T_SBYTE &&
                   b->type != Z51_T_BOOL
               ? b
               : NULL;
}

static void gen_word_binary(Z51 *r, Z51Node *e)
{
    Z51Node *L = e->a, *R = e->b;
    int32_t k = R->kind == Z51_N_NUM ? R->value & 0xFFFF : -1;
    switch (e->op) {
    case '+': {
        if (L->kind == Z51_N_NUM && R->kind != Z51_N_NUM) {
            L = e->b, R = e->a, k = R->value & 0xFFFF;
        }
        if (k >= 1 && k <= 3) {
            z51_gen_word(r, L);
            while (k--) {
                z51_emit(r, "inc hl");
            }
            return;
        }
        /* a word plus a byte (a pointer and an offset: p + word(col)): the word in HL, the byte
         * added to L and the carry to H, through A; nothing on the stack */
        Z51Node *b = unsigned_byte(r, R), *w = L;
        if (!b && (b = unsigned_byte(r, L))) {
            w = R;
        }
        if (b && w->kind != Z51_N_NUM && hl_free(r, b)) {
            z51_gen_word(r, w);
            z51_gen_byte(r, b);
            z51_emit(r, "add a,l"), z51_emit(r, "ld l,a"), z51_emit(r, "adc a,h"),
                z51_emit(r, "sub l"), z51_emit(r, "ld h,a");
            return;
        }
        if (z51_is_simple(r, L) && L->kind != Z51_N_NUM && !z51_is_simple(r, R)) {
            Z51Node *t = L; /* s + x: x in HL, s read into DE (no EX DE,HL; s's DE its own) */
            L = R, R = t;
        }
        word_pair(r, L, R);
        z51_emit(r, "add hl,de");
        return;
    }
    case '-':
        if (k >= 1 && k <= 3) {
            z51_gen_word(r, L);
            while (k--) {
                z51_emit(r, "dec hl");
            }
            return;
        }
        if (k > 0) { /* + its negative */
            z51_gen_word(r, L);
            z51_emit(r, "ld de,%d", (int)((-k) & 0xFFFF));
            z51_emit(r, "add hl,de");
            return;
        }
        word_pair(r, L, R);
        z51_emit(r, "or a");
        z51_emit(r, "sbc hl,de");
        return;
    case '&':
    case '|':
    case '^': {
        const char *ins = e->op == '&' ? "and" : e->op == '|' ? "or" : "xor";
        if (L->kind == Z51_N_NUM && R->kind != Z51_N_NUM) {
            L = e->b, R = e->a, k = R->value & 0xFFFF;
        }
        if (k >= 0) { /* each byte: nothing to do (OR / XOR 0, AND FFh), a known one (AND 0, OR
                         FFh), or the op */
            z51_gen_word(r, L);
            for (int half = 0; half < 2; half++) {
                int v = half ? (int)(k & 0xFF) : (int)(k >> 8);
                const char *reg = half ? "l" : "h";
                bool and_ = e->op == '&';
                if ((!and_ && v == 0) || (and_ && v == 0xFF)) {
                    continue;
                }
                if (and_ && v == 0) {
                    z51_emit(r, "ld %s,0", reg);
                } else if (e->op == '|' && v == 0xFF) {
                    z51_emit(r, "ld %s,255", reg);
                } else {
                    z51_emit(r, "ld a,%s", reg), z51_emit(r, "%s %d", ins, v),
                        z51_emit(r, "ld %s,a", reg);
                }
            }
            return;
        }
        word_pair(r, L, R);
        z51_emit(r, "ld a,h"), z51_emit(r, "%s d", ins), z51_emit(r, "ld h,a");
        z51_emit(r, "ld a,l"), z51_emit(r, "%s e", ins), z51_emit(r, "ld l,a");
        return;
    }
    case '*':
        if (z51_is_fixed(e->type) && !e->value) { /* 8.8 times 8.8 */
            word_pair(r, L, R);
            bool sgn = e->type == Z51_T_SFIX;
            z51_emit(r, sgn ? "call @mulsfix" : "call @mulfix");
            r->use_mulfix = true, r->use_mulsfix |= sgn;
            return;
        }
        if (L->kind == Z51_N_NUM && R->kind != Z51_N_NUM) {
            L = e->b, R = e->a, k = R->value & 0xFFFF;
        }
        if (k >= 0) {
            z51_gen_word(r, L);
            z51_word_mul_const(r, k);
            return;
        }
        word_pair(r, L, R);
        z51_emit(r, "call @mul16");
        r->use_mul16 = true;
        return;
    case '/':
    case '%': {
        if (z51_is_fixed(e->type) && !e->value) { /* 8.8 divided by 8.8 */
            word_pair(r, L, R);
            bool sgn = e->type == Z51_T_SFIX;
            z51_emit(r, sgn ? "call @divsfix" : "call @divfix");
            r->use_divfix = true, r->use_divsfix |= sgn;
            return;
        }
        if (z51_is_signed(e->type)) {
            word_pair(r, L, R);
            z51_emit(r, "call @div16s");
            if (e->op == '%') {
                z51_emit(r, "ex de,hl");
            }
            r->use_div16 = r->use_div16s = true;
            return;
        }
        int sh = k >= 0 ? z51_log2_exact(k) : -1;
        if (sh >= 0) {
            z51_gen_word(r, L);
            if (e->op == '%') {
                z51_emit(r, "ld a,h"), z51_emit(r, "and %d", (int)((k - 1) >> 8)),
                    z51_emit(r, "ld h,a");
                z51_emit(r, "ld a,l"), z51_emit(r, "and %d", (int)((k - 1) & 0xFF)),
                    z51_emit(r, "ld l,a");
                return;
            }
            if (sh >= 8) {
                z51_emit(r, "ld l,h"), z51_emit(r, "ld h,0"), sh -= 8;
            }
            for (int i = 0; i < sh; i++) {
                z51_emit(r, "srl h"), z51_emit(r, "rr l");
            }
            return;
        }
        word_pair(r, L, R);
        z51_emit(r, "call @div16");
        if (e->op == '%') {
            z51_emit(r, "ex de,hl");
        }
        r->use_div16 = true;
        return;
    }
    case Z51_OP_SHL:
    case Z51_OP_SHR:
        if (R->kind == Z51_N_NUM) {
            int32_t n = R->value & 0xFF;
            z51_gen_word(r, L);
            if (n >= 16) {
                if (e->op == Z51_OP_SHR && z51_is_signed(e->type)) {
                    z51_emit(r, "ld a,h"), z51_emit(r, "rla"), z51_emit(r, "sbc a,a"),
                        z51_emit(r, "ld h,a"), z51_emit(r, "ld l,a");
                } else {
                    z51_emit(r, "ld hl,0");
                }
                return;
            }
            bool sgn = z51_is_signed(e->type), left = e->op == Z51_OP_SHL;
            if (n >= 8) { /* a byte moved, then the one byte shifted on (the other is 0, or the
                           * sign) */
                if (left) {
                    z51_emit(r, "ld h,l"), z51_emit(r, "ld l,0");
                } else if (sgn) {
                    z51_emit(r, "ld l,h"), z51_emit(r, "ld a,h"), z51_emit(r, "rla"),
                        z51_emit(r, "sbc a,a"), z51_emit(r, "ld h,a");
                } else {
                    z51_emit(r, "ld l,h"), z51_emit(r, "ld h,0");
                }
                for (int i = 8; i < n; i++) {
                    z51_emit(r, left ? "sla h" : sgn ? "sra l" : "srl l");
                }
            } else if (left && n >= 6) { /* << 8 then back: A takes what goes right */
                z51_emit(r, "xor a");
                for (int i = n; i < 8; i++) {
                    z51_emit(r, "srl h"), z51_emit(r, "rr l"), z51_emit(r, "rra");
                }
                z51_emit(r, "ld h,l"), z51_emit(r, "ld l,a");
            } else if (!left && !sgn && n >= 5) { /* >> 8 then back: A takes what goes left */
                z51_emit(r, "xor a");
                for (int i = n; i < 8; i++) {
                    z51_emit(r, "add hl,hl"), z51_emit(r, "rla");
                }
                z51_emit(r, "ld l,h"), z51_emit(r, "ld h,a");
            } else {
                for (int i = 0; i < n; i++) {
                    if (left) {
                        z51_emit(r, "add hl,hl");
                    } else {
                        z51_emit(r, "%s", sgn ? "sra h" : "srl h"), z51_emit(r, "rr l");
                    }
                }
            }
            return;
        }
        z51_gen_byte(r, R);
        if (z51_is_simple(r, L)) {
            z51_emit(r, "ld b,a");
            z51_gen_word(r, L);
        } else {
            z51_emit(r, "push af");
            z51_gen_word(r, L);
            z51_emit(r, "pop bc");
        }
        if (e->op == Z51_OP_SHL) {
            shift_loop(r, "add hl,hl", NULL);
        } else {
            shift_loop(r, z51_is_signed(e->type) ? "sra h" : "srl h", "rr l");
        }
        return;
    }
}

void z51_gen_word(Z51 *r, Z51Node *e)
{
    switch (e->kind) {
    case Z51_N_NUM: z51_emit(r, "ld hl,%d", (int)(e->value & 0xFFFF)); return;
    case Z51_N_IMM: z51_emit(r, "ld hl,%s", z51_imm_read(r, e)); return;
    case Z51_N_NAME:
    case Z51_N_INDEX:
    case Z51_N_DEREF: z51_load_word(r, e); return;
    case Z51_N_FIELD:
        if (e->f->width) {
            z51_gen_bits_field(r, e);
        } else {
            z51_load_word(r, e);
        }
        return;
    case Z51_N_ADDR:
    case Z51_N_DECAY: z51_gen_addr(r, e->a); return;
    case Z51_N_CAST: z51_gen_word(r, e->a); return;
    case Z51_N_WIDEN:
        if (e->a->kind == Z51_N_NUM) {
            int32_t v = e->a->type == Z51_T_SBYTE ? (int8_t)e->a->value : e->a->value & 0xFF;
            z51_emit(r, "ld hl,%d", (int)((e->op == 'f' ? v * 256 : v) & 0xFFFF));
            return;
        }
        z51_gen_byte(r, e->a);
        if (e->op == 'f') {
            z51_emit(r, "ld h,a"), z51_emit(r, "ld l,0"); /* the integer part */
        } else if (e->op == 's') {
            z51_emit(r, "ld l,a"), z51_emit(r, "rla"), z51_emit(r, "sbc a,a"),
                z51_emit(r, "ld h,a"); /* its sign */
        } else {
            z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
        }
        return;
    case Z51_N_UN:
        z51_gen_word(r, e->a);
        if (e->op == '-') {
            neg_hl(r);
        } else {
            z51_emit(r, "ld a,h"), z51_emit(r, "cpl"), z51_emit(r, "ld h,a");
            z51_emit(r, "ld a,l"), z51_emit(r, "cpl"), z51_emit(r, "ld l,a");
        }
        return;
    case Z51_N_BIN: gen_word_binary(r, e); return;
    case Z51_N_CALL:
        if (e->builtin) {
            z51_gen_builtin(r, e);
        } else {
            z51_gen_call(r, e);
        }
        return;
    }
}

/* the flags of a comparison: the condition that means true */
/* the flags of a comparison: the condition that means true. Signed ones compare with the sign
 * bit flipped on both sides (-128...127 becomes 0...255) */
static int gen_compare(Z51 *r, Z51Node *e)
{
    Z51Node *L = e->a, *R = e->b;
    int op = e->op;
    bool word = z51_word_like(r, L->type) || z51_word_like(r, R->type);
    int32_t max = word ? 0xFFFF : 0xFF;
    bool sgn =
        op != Z51_OP_EQ && op != Z51_OP_NE && (z51_is_signed(L->type) || z51_is_signed(R->type));
    int32_t bias = sgn ? (word ? 0x8000 : 0x80) : 0;
    int32_t plus = 0; /* compare with R + 1: for > and <= with a number */
    int32_t rv = R->kind == Z51_N_NUM ? (R->value ^ bias) & max : 0;
    if (op == '>' || op == Z51_OP_LE) {
        if (R->kind == Z51_N_NUM) {
            if (rv == max && z51_is_simple(r, L)) {
                return op == '>' ? CC_NEVER : CC_ALWAYS;
            }
            if (rv != max) {
                plus = 1;
            }
        }
        if (!plus) { /* L > R is R < L */
            Z51Node *t = L;
            L = R, R = t;
            op = op == '>' ? '<' : Z51_OP_GE;
            rv = R->kind == Z51_N_NUM ? (R->value ^ bias) & max : 0;
        } else {
            op = op == '>' ? Z51_OP_GE : '<';
        }
    }
    if ((op == '<' || op == Z51_OP_GE) && R->kind == Z51_N_NUM && !rv && !plus &&
        z51_is_simple(r, L)) {
        return op == '<' ? CC_NEVER : CC_ALWAYS;
    }
    int32_t k = R->kind == Z51_N_NUM ? (rv + plus) & max : -1;
    bool eq = op == Z51_OP_EQ || op == Z51_OP_NE;
    if (word) {
        if (k == 0 && eq) {
            z51_gen_word(r, L);
            z51_emit(r, "ld a,h");
            z51_emit(r, "or l");
        } else if (k >= 0 && !eq &&
                   !sgn) { /* < and >=: the carry only, a byte at a time in A (HL, DE kept; not
                            * signed: XOR 128 would lose the low byte's borrow) */
            z51_gen_word(r, L);
            if (k & 0xFF) {
                z51_emit(r, "ld a,l"), z51_emit(r, "sub %d", (int)(k & 0xFF)),
                    z51_emit(r, "ld a,h");
            } else {
                z51_emit(r, "ld a,h");
            }
            z51_emit(r, (k & 0xFF) ? "sbc a,%d" : "cp %d", (int)(k >> 8));
        } else if (k >= 0) {
            z51_gen_word(r, L);
            if (sgn) {
                z51_emit(r, "ld a,h"), z51_emit(r, "xor 128"), z51_emit(r, "ld h,a");
            }
            z51_emit(r, "ld de,%d", (int)k);
            z51_emit(r, "or a");
            z51_emit(r, "sbc hl,de");
        } else {
            word_pair(r, L, R);
            if (sgn) {
                z51_emit(r, "ld a,h"), z51_emit(r, "xor 128"), z51_emit(r, "ld h,a");
                z51_emit(r, "ld a,d"), z51_emit(r, "xor 128"), z51_emit(r, "ld d,a");
            }
            z51_emit(r, "or a");
            z51_emit(r, "sbc hl,de");
        }
    } else {
        if (k == 0 && eq) {
            z51_gen_byte(r, L);
            z51_emit(r, "or a");
        } else if (k >= 0) {
            z51_gen_byte(r, L);
            if (sgn) {
                z51_emit(r, "xor 128");
            }
            z51_emit(r, "cp %d", (int)k);
        } else if (sgn && !eq) {
            byte_pair(r, L, R);
            z51_z80_family(r)->signed_less(r);
        } else {
            byte_op(r, L, R, "cp ");
        }
    }
    switch (op) {
    case Z51_OP_EQ: return CC_Z;
    case Z51_OP_NE: return CC_NZ;
    case '<': return CC_C;
    default: return CC_NC;
    }
}

static void jump_if(Z51 *r, int cc, const char *to, bool when)
{
    if (!when) {
        cc = cc_not(cc);
    }
    if (cc == CC_ALWAYS) {
        z51_emit(r, "jp %s", to);
    } else if (cc != CC_NEVER) {
        z51_emit(r, "jp %s,%s", cc_names[cc], to);
    }
}

/* the flag a call's bool result is in, after the call */
static int call_flag(Z51 *r, Z51Node *e)
{
    Z51Fn *f = e->sym->f;
    z51_gen_call(r, e);
    if (f->rreg == Z51_F_CARRY) {
        return CC_C;
    }
    if (f->rreg == Z51_F_ZERO) {
        return CC_Z;
    }
    if (f->rreg != Z51_R_A) {
        z51_emit(r, "ld a,%s", z51_reg_names[f->rreg]);
    }
    z51_emit(r, "or a");
    return CC_NZ;
}

static bool is_andor(const Z51Node *e)
{
    return e->kind == Z51_N_BIN && (e->op == Z51_OP_ANDAND || e->op == Z51_OP_OROR);
}

/* x in [items]: the value once, then each item's compare (a when's) */
static void gen_in_cond(Z51 *r, Z51Node *e, const char *to, bool when)
{
    bool w = z51_word_like(r, e->a->type);
    z51_gen_value(r, e->a);
    if (when) {
        z51_gen_match(r, e->args, e->his, e->nargs, w, to);
        return;
    }
    const char *in = z51_new_label(r);
    z51_gen_match(r, e->args, e->his, e->nargs, w, in);
    z51_emit(r, "jp %s", to);
    z51_label(r, in);
}

/* x in [one item] of a byte: a flag, no jump (a value: CP; a range: SUB lo / CP its size) */
static bool in_one_flag(Z51 *r, const Z51Node *e)
{
    return e->kind == Z51_N_IN && e->nargs == 1 && !z51_word_like(r, e->a->type);
}

/* a bool as a flag: the condition that means true. CC_NONE, nothing emitted, for && and || and an
 * in of several items or of a word (they need jumps) */
static int gen_flag(Z51 *r, Z51Node *e)
{
    switch (e->kind) {
    case Z51_N_NUM: return e->value ? CC_ALWAYS : CC_NEVER;
    case Z51_N_IN: {
        if (!in_one_flag(r, e)) {
            return CC_NONE;
        }
        int lo = (int)(e->args[0]->value & 0xFF),
            hi = e->his[0] ? (int)(e->his[0]->value & 0xFF) : lo;
        z51_gen_byte(r, e->a);
        if (lo == hi) {
            z51_emit(r, lo ? "cp %d" : "or a", lo);
            return CC_Z;
        }
        if (lo) {
            z51_emit(r, "sub %d", lo);
        }
        if (hi - lo == 255) {
            return CC_ALWAYS;
        }
        z51_emit(r, "cp %d", hi - lo + 1);
        return CC_C;
    }
    case Z51_N_UN:
        if (e->op == '!') {
            int cc = gen_flag(r, e->a);
            return cc == CC_NONE ? CC_NONE : cc_not(cc);
        }
        break;
    case Z51_N_BIN:
        if (is_andor(e)) {
            return CC_NONE;
        }
        if (z51_is_compare(e->op)) {
            return gen_compare(r, e);
        }
        break;
    case Z51_N_FIELD: { /* a 1-bit field: BIT */
        int off;
        if (e->f->width == 1 && z51_bits_in_byte(r, e, &off)) {
            z51_emit(r, "bit %d,a", off);
            return CC_NZ;
        }
        break;
    }
    case Z51_N_CALL:
        if (!e->builtin) {
            return call_flag(r, e);
        }
        break;
    }
    z51_gen_byte(r, e); /* a bool in memory */
    z51_emit(r, "or a");
    return CC_NZ;
}

void z51_gen_cond(Z51 *r, Z51Node *e, const char *to, bool when)
{
    if (e->kind == Z51_N_UN && e->op == '!') {
        z51_gen_cond(r, e->a, to, !when);
        return;
    }
    if (e->kind == Z51_N_IN && !in_one_flag(r, e)) {
        gen_in_cond(r, e, to, when);
        return;
    }
    if (is_andor(e)) {
        bool and_ = e->op == Z51_OP_ANDAND;
        if (and_ != when) { /* && jumping when false, || jumping when true: either side */
            z51_gen_cond(r, e->a, to, when);
            z51_gen_cond(r, e->b, to, when);
        } else {
            const char *skip = z51_new_label(r);
            z51_gen_cond(r, e->a, skip, !when);
            z51_gen_cond(r, e->b, to, when);
            z51_label(r, skip);
        }
        return;
    }
    jump_if(r, gen_flag(r, e), to, when);
}

bool z51_gen_flag_result(Z51 *r, Z51Node *e, bool carry, const char *yes)
{
    int cc = gen_flag(r, e);
    if (cc == CC_NONE) {
        z51_gen_cond(r, e, yes, true);
        return false;
    }
    if (cc == (carry ? CC_C : CC_Z)) {
        return true;
    }
    if (carry && cc == CC_NC) {
        z51_emit(r, "ccf");
        return true;
    }
    if (cc == CC_ALWAYS || cc == CC_NEVER) {
        z51_emit(r, "%s", cc == CC_ALWAYS ? (carry ? "scf" : "cp a") : (carry ? "or a" : "or 1"));
        return true;
    }
    jump_if(r, cc, yes, true);
    return false;
}

/* (y & 1) compared with 0 or 1: already the bool (true: the bit when the comparison holds with
 * the bit set); -1 when e is not one */
static int low_bit_compare(Z51Node *e, Z51Node **bit)
{
    if (e->kind != Z51_N_BIN || (e->op != Z51_OP_EQ && e->op != Z51_OP_NE)) {
        return -1;
    }
    Z51Node *L = e->a, *R = e->b;
    if (L->kind == Z51_N_NUM) {
        Z51Node *t = L;
        L = R, R = t;
    }
    if (R->kind != Z51_N_NUM || (R->value != 0 && R->value != 1) || L->kind != Z51_N_BIN ||
        L->op != '&' || !((L->b->kind == Z51_N_NUM && L->b->value == 1) ||
                          (L->a->kind == Z51_N_NUM && L->a->value == 1))) {
        return -1;
    }
    *bit = L;
    return (e->op == Z51_OP_EQ) == (R->value == 1);
}

void z51_gen_bool(Z51 *r, Z51Node *e)
{
    if (e->kind == Z51_N_NUM) {
        if (e->value) {
            z51_emit(r, "ld a,1");
        } else {
            z51_emit(r, "xor a");
        }
        return;
    }
    if (e->kind == Z51_N_IMM) {
        z51_emit(r, "ld a,%s", z51_imm_read(r, e));
        return;
    }
    if (z51_is_place_kind(e) && e->kind != Z51_N_FIELD) {
        z51_load_byte(r, e);
        return;
    }
    if (e->kind == Z51_N_FIELD) {
        if (e->f->width) {
            z51_gen_bits_field(r, e);
        } else {
            z51_load_byte(r, e);
        }
        return;
    }
    if (e->kind == Z51_N_CALL && e->builtin) {
        z51_gen_builtin(r, e);
        return;
    }
    if (e->kind == Z51_N_CALL && e->sym->f->rreg < Z51_F_CARRY) {
        Z51Fn *f = e->sym->f;
        z51_gen_call(r, e);
        if (f->rreg != Z51_R_A) {
            z51_emit(r, "ld a,%s", z51_reg_names[f->rreg]);
        }
        return;
    }
    Z51Node *bit;
    int keep = low_bit_compare(e, &bit);
    if (keep >= 0) { /* (y & 1) == 1 is y & 1 */
        z51_gen_byte(r, bit);
        if (!keep) {
            z51_emit(r, "xor 1");
        }
        return;
    }
    if (e->kind == Z51_N_UN && e->op == '!' &&
        !(e->a->kind == Z51_N_BIN && z51_is_compare(e->a->op)) &&
        !(e->a->kind == Z51_N_CALL && !e->a->builtin)) { /* a bool's 0 / 1 turned over */
        z51_gen_bool(r, e->a);
        z51_emit(r, "xor 1");
        return;
    }
    int cc = gen_flag(r, e);
    if (cc == CC_NONE) {
        const char *no = z51_new_label(r), *end = z51_new_label(r);
        z51_gen_cond(r, e, no, false);
        z51_emit(r, "ld a,1");
        z51_emit(r, "jr %s", end);
        z51_label(r, no);
        z51_emit(r, "xor a");
        z51_label(r, end);
    } else if (cc == CC_ALWAYS || cc == CC_NEVER) {
        z51_emit(r, cc == CC_ALWAYS ? "ld a,1" : "xor a");
    } else if (cc == CC_C) {
        z51_emit(r, "ld a,0"), z51_emit(r, "rla"); /* the carry into bit 0 */
    } else if (cc == CC_NC) {
        z51_emit(r, "sbc a,a"), z51_emit(r, "inc a"); /* carry: FFh + 1, else 0 + 1 */
    } else { /* zero: without a flag's instruction, one jump over INC */
        const char *l = z51_new_label(r);
        z51_emit(r, "ld a,0");
        jump_if(r, cc, l, false);
        z51_emit(r, "inc a");
        z51_label(r, l);
    }
}

/* a simple value (a number or a variable) straight into a register */
/* an address the program knows (&x of a fixed place, an array at its place, a string): its text */
static const char *const_addr(Z51 *r, Z51Node *e)
{
    const char *b;
    int32_t o;
    if ((e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY) && z51_fixed(r, e->a, &b, &o)) {
        return z51_addr_text(r, b, o);
    }
    if (e->kind == Z51_N_STR) {
        return z51_data_label(r, e);
    }
    return NULL;
}

/* an argument loaded straight into its register or parameter: a number, a place, a known address */
static bool arg_simple(Z51 *r, Z51Node *e)
{
    if (z51_is_simple(r, e)) {
        return true;
    }
    const char *b;
    int32_t o;
    return ((e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY) && z51_fixed(r, e->a, &b, &o)) ||
           e->kind == Z51_N_STR;
}

static void load_simple(Z51 *r, Z51Node *e, int reg)
{
    const char *ca = !z51_is_simple(r, e) ? const_addr(r, e) : NULL;
    if (ca) {
        z51_emit(r, "ld %s,%s", z51_reg_is_word(reg) ? z51_reg_names[reg] : "hl", ca);
        return;
    }
    if (z51_reg_is_word(reg)) {
        if (e->kind == Z51_N_NUM) {
            z51_emit(r, "ld %s,%d", z51_reg_names[reg], (int)(e->value & 0xFFFF));
        } else {
            z51_emit(r, "ld %s,(%s)", z51_reg_names[reg], z51_ref(r, e));
        }
        return;
    }
    if (e->kind == Z51_N_NUM) {
        z51_emit(r, "ld %s,%d", z51_reg_names[reg], (int)(e->value & 0xFF));
    } else {
        z51_emit(r, "ld a,(%s)", z51_ref(r, e));
        if (reg != Z51_R_A) {
            z51_emit(r, "ld %s,a", z51_reg_names[reg]);
        }
    }
}

/* the values in their registers (or the function's frame), the call, the result as an
 * expression expects it. Everything that needs code is computed first, on the stack: a call
 * in a value may use the memory of the parameters (the frames of functions never active together
 * share it). Pushed: the one for A first, the ones in memory last; they come off in reverse. */
/* whether a call to `from` can come back to `to` (its recursion) */
bool z51_reaches(Z51Fn *from, Z51Fn *to, int depth)
{
    if (from == to) {
        return true;
    }
    if (depth > 64) {
        return false;
    }
    for (int i = 0; i < from->ncalls; i++) {
        if (from->calls[i] != from && z51_reaches(from->calls[i], to, depth + 1)) {
            return true;
        }
    }
    return false;
}

static void gen_call_inner(Z51 *r, Z51Node *e);

int z51_saved_frame(const Z51 *r, Z51Fn *f)
{
    Z51Fn *cur = r->cur;
    return cur && cur->recursive && cur->frame && z51_reaches(f, cur, 0) ? cur->frame : 0;
}

/* a recursive fn calling what can come back to it keeps its locals on the stack meanwhile (they
 * stay at their addresses: the code is the same; the debugger sees the current call's) */
/* ---- inline fns that hand their parameters on --------------------------------------------- */

/* Without effects: no call (but a conversion and the built-ins that only read), no ++ / --; its
 * value the same wherever it is computed. */
static bool pure(const Z51Node *e)
{
    if (!e) {
        return true;
    }
    if (e->kind == Z51_N_CALL && !e->cast && e->builtin != Z51_B_BYTE &&
        e->builtin != Z51_B_WORD && e->builtin != Z51_B_WORD2 && e->builtin != Z51_B_HI &&
        e->builtin != Z51_B_LO && e->builtin != Z51_B_PEEK && e->builtin != Z51_B_PEEKW) {
        return false;
    }
    if (e->kind == Z51_N_UN && (e->op == Z51_OP_INC || e->op == Z51_OP_DEC)) {
        return false;
    }
    if (!pure(e->a) || !pure(e->b)) {
        return false;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (!pure(e->args[i])) {
            return false;
        }
    }
    return true;
}

/* f's parameter that `e` names, or -1 */
static int param_of(const Z51Fn *f, const Z51Node *e)
{
    for (int i = 0; e->kind == Z51_N_NAME && e->sym && i < f->nparams; i++) {
        if (f->params[i].var == e->sym) {
            return i;
        }
    }
    return -1;
}

/* How often `e` reads each of f's parameters (reads[]); false when it changes one or takes its
 * address (then it is a place, not a value to hand on). */
static bool param_reads(const Z51Fn *f, const Z51Node *e, int *reads)
{
    if (!e) {
        return true;
    }
    if ((e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY ||
         (e->kind == Z51_N_UN && (e->op == Z51_OP_INC || e->op == Z51_OP_DEC))) &&
        e->a && param_of(f, e->a) >= 0) {
        return false;
    }
    int i = param_of(f, e);
    if (i >= 0) {
        reads[i]++;
        return true;
    }
    if (!param_reads(f, e->a, reads) || !param_reads(f, e->b, reads)) {
        return false;
    }
    for (int k = 0; k < e->nargs; k++) {
        if (!param_reads(f, e->args[k], reads)) {
            return false;
        }
    }
    return true;
}

/* `e` with f's parameters given their arguments' expressions (a copy where it changes) */
static Z51Node *handed(Z51 *r, const Z51Fn *f, Z51Node *e, Z51Node **args)
{
    if (!e) {
        return NULL;
    }
    int i = param_of(f, e);
    if (i >= 0) {
        return args[i];
    }
    Z51Node *c = z51_alloc(r, sizeof *c);
    *c = *e;
    c->a = handed(r, f, e->a, args);
    c->b = handed(r, f, e->b, args);
    if (e->nargs) {
        c->args = z51_alloc(r, sizeof(Z51Node *) * (size_t)e->nargs);
        for (int k = 0; k < e->nargs; k++) {
            c->args[k] = handed(r, f, e->args[k], args);
        }
    }
    return c;
}

/* Whether `e` is a call to a function (or an inline fn that only returns such a call) that gives
 * inline fn f's bool where f gives it
 * (the carry, the zero flag, A): f's return of it is the call alone. */
static bool same_flag_call(const Z51Fn *f, const Z51Node *e)
{
    const Z51Fn *g = e->kind == Z51_N_CALL && !e->a && !e->builtin && !e->cast && e->sym
                         ? e->sym->f
                         : NULL;
    if (!g || g->is_sig || g->rtype != Z51_T_BOOL || g->rreg != f->rreg) {
        return false;
    }
    /* an inline fn: one return of such a call itself (a machine's name for a shared function) */
    const Z51Stmt *b = g->is_inline && g->body ? g->body->first : NULL;
    return !g->is_inline ||
           (g != f && b && !b->next && b->kind == Z51_ST_RETURN && b->e && same_flag_call(g, b->e));
}

/* Whether statement `b` of inline fn `f` can be handed on: an expression, an assignment (not to a
 * parameter), or (`only`: the body's one statement) the return of a value; its parameters' reads
 * counted in reads[]. */
static bool handed_statement(const Z51Fn *f, const Z51Stmt *b, bool only, int *reads)
{
    bool assign = b->kind == Z51_ST_ASSIGN;
    return b->e &&
           (b->kind == Z51_ST_EXPR || (assign && param_of(f, b->target) < 0) ||
            (only && b->kind == Z51_ST_RETURN && f->rtype != Z51_T_VOID &&
             (f->rtype != Z51_T_BOOL || same_flag_call(f, b->e)))) &&
           param_reads(f, b->e, reads) && (!assign || param_reads(f, b->target, reads));
}

/* Statement `b` made with the arguments in place of f's parameters; false if it cannot be. */
static bool gen_handed_statement(Z51 *r, const Z51Fn *f, const Z51Stmt *b, Z51Node **args)
{
    Z51Node *body = handed(r, f, b->e, args);
    if (b->kind == Z51_ST_ASSIGN) {
        z51_gen_assign(r, handed(r, f, b->target, args), body);
    } else if (b->kind == Z51_ST_RETURN && f->rtype == Z51_T_BOOL) {
        z51_gen_call(r, body);   /* (same_flag_call: its bool where f's goes) */
    } else if (b->kind == Z51_ST_RETURN) {
        z51_gen_value(r, body);
    } else if (body->kind == Z51_N_CALL && body->builtin) { /* as a statement of it */
        z51_gen_builtin(r, body);
    } else if (body->kind == Z51_N_CALL) {
        z51_gen_call(r, body);
    } else {
        return false;
    }
    return true;
}

/* Whether argument `a` keeps its value while an inline fn's statements run: a number, or a local
 * of the caller whose address is never taken and which no asm of its can name (nothing but the
 * caller itself writes it). */
static bool kept_value(const Z51Node *a)
{
    const Z51Sym *s = a->kind == Z51_N_NAME ? a->sym : NULL;
    return a->kind == Z51_N_NUM ||
           (s && s->kind == Z51_S_VAR && s->local && !s->addressed && s->owner &&
            !s->owner->has_asm);
}

/* Whether an inline fn's body is one statement that does nothing but its own call or assignment
 * (its parts, its parameters' reads, without effects): an argument with effects (a call) read
 * once there has them once, before that call, as any call's arguments do (in no fixed order). */
static bool quiet_body(const Z51Stmt *first)
{
    const Z51Node *e = first->e;
    if (first->next) {
        return false;
    }
    if (first->kind == Z51_ST_ASSIGN) {
        return pure(e) && pure(first->target);
    }
    if (!e || e->kind != Z51_N_CALL) {
        return e && pure(e);
    }
    for (int i = 0; i < e->nargs; i++) {
        if (!pure(e->args[i])) {
            return false;
        }
    }
    return !e->a;   /* (not through a pointer: it is computed) */
}

/* An inline fn whose body is expressions (calls) and assignments (not to a parameter), or one
 * return of a value, and whose arguments can be handed on as they are (without effects, or one
 * read once in a quiet_body; a
 * parameter read more than once only when its argument is a name or a number, and after the first
 * statement only when it keeps its value: what ran before may change a global's). */
bool z51_hands_on(const Z51Node *e)
{
    const Z51Fn *f = e->sym->f;
    const Z51Stmt *first = f->body && f->body->kind == Z51_ST_BLOCK ? f->body->first : f->body;
    int reads[Z51_MAX_PARAMS] = { 0 }, later[Z51_MAX_PARAMS] = { 0 };
    if (f->is_asm || !first) {
        return false;
    }
    for (const Z51Stmt *b = first; b; b = b->next) {
        if (b->kind == Z51_ST_EXPR && b->e && b->e->kind != Z51_N_CALL) {
            return false;
        }
        if (!handed_statement(f, b, !first->next, b == first ? reads : later)) {
            return false;
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        const Z51Node *a = e->args[i];
        bool cheap = a->kind == Z51_N_NUM || a->kind == Z51_N_NAME;
        if (f->params[i].imm || (!pure(a) && !(reads[i] == 1 && quiet_body(first))) ||
            (reads[i] + later[i] > 1 && !cheap) || (later[i] > 0 && !kept_value(a))) {
            return false;
        }
    }
    return true;
}

/* z51_hands_on's call: its body made with the arguments in place of the parameters, nothing
 * copied into them. False: expanded as any inline fn. */
const char **z51_inline_enter(Z51 *r, Z51Fn *f)
{
    const Z51Fn *cur = r->cur;
    const char **saved = core_alloc(sizeof(char *) * (size_t)(f->nlocals ? f->nlocals : 1));
    for (int k = 0; k < f->nlocals; k++) {
        saved[k] = f->locals[k]->label;
        for (int i = 0; i < cur->ninl; i++) {
            if (cur->inl_of[i] == f->locals[k]) {
                f->locals[k]->label = cur->inl_as[i]->label;
            }
        }
    }
    return saved;
}

void z51_inline_leave(Z51Fn *f, const char **saved)
{
    for (int k = 0; k < f->nlocals; k++) {
        f->locals[k]->label = saved[k];
    }
    core_free(saved);
}

bool z51_gen_handed_on(Z51 *r, Z51Node *e)
{
    const Z51Fn *f = e->sym->f;
    if (!z51_hands_on(e)) {
        return false;
    }
    int unit = r->unit;
    Z51SourcePos at = r->at;
    r->unit = f->unit;
    for (const Z51Stmt *b = f->body->kind == Z51_ST_BLOCK ? f->body->first : f->body; b;
         b = b->next) {
        gen_handed_statement(r, f, b, e->args);   /* (z51_hands_on: each one can be) */
    }
    r->unit = unit, r->at = at;
    return true;
}

/* whether working out `e` does something besides its value: a call, ++ or -- */
static bool has_effects(const Z51Node *e)
{
    if (!e) {
        return false;
    }
    if (e->kind == Z51_N_CALL || (e->kind == Z51_N_UN && (e->op == Z51_OP_INC ||
                                                          e->op == Z51_OP_DEC))) {
        return true;
    }
    for (int i = 0; i < e->nargs; i++) {
        if (has_effects(e->args[i])) {
            return true;
        }
    }
    return has_effects(e->a) || has_effects(e->b);
}

void z51_gen_call(Z51 *r, Z51Node *e)
{
    if (z51_m6(r)) {
        z51_m6_call(r, e);
        return;
    }
    Z51Fn *cur = r->cur, *f = e->sym->f;
    if (f->no_code) { /* no call: only what its arguments do, in their order */
        for (int i = 0; i < e->nargs; i++) {
            if (has_effects(e->args[i])) {
                z51_gen_value(r, e->args[i]);
            }
        }
        return;
    }
    if (f->is_sig) { /* the pointer into its CALL's address (no register taken), then the call as to
                        any */
        const char *at = z51_new_label(r), *outer = r->icall;
        if (r->in_rom) { /* (the code cannot be written: a JP in the RAM, called) */
            r->ram_jumps = z51_grow(r->ram_jumps, &r->capram_jumps, r->nram_jumps + 1,
                                    sizeof *r->ram_jumps);
            r->ram_jumps[r->nram_jumps++] = at;
        }
        int words = z51_saved_frame(r, f) / 2;
        for (int k = 0; k < words; k++) {
            z51_emit(r, "ld hl,(%s.@frame+%d)", cur->s->label, 2 * k), z51_emit(r, "push hl");
        }
        z51_gen_word(r, e->a);
        z51_emit(r, "ld (%s+1),hl", at);
        r->icall = at;
        gen_call_inner(r, e);
        r->icall = outer;
        for (int k = words - 1; k >= 0; k--) {
            z51_emit(r, "pop de"), z51_emit(r, "ld (%s.@frame+%d),de", cur->s->label, 2 * k);
        }
        return;
    }
    if (f->is_inline && z51_gen_handed_on(r, e)) {
        return;
    }
    if (f->is_inline) {
        const char **saved = z51_inline_enter(r, f);
        gen_call_inner(r, e);
        z51_inline_leave(f, saved);
        return;
    }
    int words = z51_saved_frame(r, f) / 2;
    for (int k = 0; k < words; k++) {
        z51_emit(r, "ld hl,(%s.@frame+%d)", cur->s->label, 2 * k), z51_emit(r, "push hl");
    }
    bool weighed = f->imm_fn && !f->is_asm; /* its call's code, weighed (z51_imm_weigh) */
    if (weighed) {
        z51_out_line(r, z51_strf(r, ";@imm call %s", f->s->label));
    }
    gen_call_inner(r, e);
    if (weighed) {
        z51_out_line(r, ";@end imm call");
    }
    for (int k = words - 1; k >= 0; k--) {
        z51_emit(r, "pop de"), z51_emit(r, "ld (%s.@frame+%d),de", cur->s->label, 2 * k);
    }
}

static void gen_call_inner(Z51 *r, Z51Node *e)
{
    Z51Fn *f = e->sym->f;
    uint32_t bound = 0; /* (an inline fn's parameters put in its body as numbers) */
    Z51Stmt *body = !f->is_inline ? NULL
                    : e->inl_body ? (bound = e->inl_bound, e->inl_body)
                                  : z51_inline_body(r, f, e->args, &bound);
    bool far = z51_fn_bank(f) >= 0 && z51_fn_bank(f) != z51_fn_bank(r->cur);
    if (far) {
        r->far_args++; /* its literals where every bank sees them */
    }
    int order[Z51_MAX_PARAMS], n = 0, a_complex = -1;
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].reg == Z51_R_A && !arg_simple(r, e->args[i])) {
            order[n++] = a_complex = i;
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].reg && f->params[i].reg != Z51_R_A && !arg_simple(r, e->args[i])) {
            order[n++] = i;
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        if (!f->params[i].reg && !arg_simple(r, e->args[i])) {
            order[n++] = i;
        }
    }
    /* B and C from variables before any computed value, when every one's code leaves BC alone
     * (not through A between the values) */
    bool before[Z51_MAX_PARAMS] = { false }, keeps = n > 0;
    for (int k = 0; k < n; k++) {
        keeps = keeps && keeps_b(r, e->args[order[k]]);
    }
    for (int i = 0; i < f->nparams; i++) {
        int reg = f->params[i].reg;
        before[i] = keeps && (reg == Z51_R_B || reg == Z51_R_C) && arg_simple(r, e->args[i]) &&
                    e->args[i]->kind != Z51_N_NUM;
        if (before[i]) {
            load_simple(r, e->args[i], reg);
        }
    }
    /* one computed value, in HL (or in A with numbers, words and B / C set besides): straight
     * there */
    if (n == 1) {
        Z51Param *p = &f->params[order[0]];
        bool direct = p->reg == Z51_R_HL;
        for (int i = 0; i < f->nparams && direct; i++) {
            direct = f->params[i].reg != Z51_R_NONE;
        }
        if (p->reg == Z51_R_A) {
            direct = true;
            for (int i = 0; i < f->nparams && direct; i++) {
                int reg = f->params[i].reg;
                direct = i == order[0] || before[i] ||
                         (reg && (e->args[i]->kind == Z51_N_NUM || z51_reg_is_word(reg)));
            }
        }
        if (direct) {
            z51_gen_value(r, e->args[order[0]]);
            for (int pass = 0; pass < 2;
                 pass++) { /* A last: the other byte registers are loaded through it */
                for (int i = 0; i < f->nparams; i++) {
                    if (i != order[0] && !before[i] &&
                        (f->params[i].reg == Z51_R_A) == (pass == 1)) {
                        load_simple(r, e->args[i], f->params[i].reg);
                    }
                }
            }
            n = -1;
        }
    }
    for (int k = 0; k < n; k++) {
        Z51Node *a = e->args[order[k]];
        z51_gen_value(r, a);
        z51_emit(r, z51_word_like(r, a->type) ? "push hl" : "push af");
    }
    if (n < 0) {
        goto call;
    }
    int nreg = 0; /* order[0, nreg): registers; [nreg, n): memory */
    while (nreg < n && f->params[order[nreg]].reg) {
        nreg++;
    }
    /* memory first (through A or HL, before any register is set) */
    for (int k = n - 1; k >= nreg; k--) {
        Z51Param *p = &f->params[order[k]];
        bool w = z51_word_like(r, p->type);
        z51_emit(r, w ? "pop hl" : "pop af");
        z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", p->var->label);
    }
    for (int i = 0; i < f->nparams; i++) {
        Z51Param *p = &f->params[i];
        if (p->reg || !arg_simple(r, e->args[i]) || (p->imm && p->imm_same) || bound >> i & 1) {
            continue; /* (an imm parameter every call gives the same: in the code already; an
                         inline fn's put in its body) */
        }
        bool w = z51_word_like(r, p->type);
        load_simple(r, e->args[i], w ? Z51_R_HL : Z51_R_A);
        z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", p->var->label);
    }
    /* then the registers: A last, the others go through it */
    for (int k = nreg - 1; k >= 0; k--) {
        Z51Param *p = &f->params[order[k]];
        if (order[k] == a_complex) {
            continue;
        }
        if (z51_reg_is_word(p->reg)) {
            z51_emit(r, "pop %s", z51_reg_names[p->reg]);
        } else {
            z51_emit(r, "pop af"), z51_emit(r, "ld %s,a", z51_reg_names[p->reg]);
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].reg && f->params[i].reg != Z51_R_A && arg_simple(r, e->args[i]) &&
            !before[i]) {
            load_simple(r, e->args[i], f->params[i].reg);
        }
    }
    if (a_complex >= 0) {
        z51_emit(r, "pop af");
    }
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].reg == Z51_R_A && arg_simple(r, e->args[i])) {
            load_simple(r, e->args[i], Z51_R_A);
        }
    }
call:
    if (far) {
        r->far_args--;
    }
    if (f->is_inline) { /* its body here; its returns jump to the end (the result in A, HL or the
                           carry) */
        Z51Fn *outer = r->inl;
        const char *outer_end = r->inl_end;
        int unit = r->unit, copy = r->inl_copy;
        Z51SourcePos at = r->at;
        r->inl = f, r->inl_end = z51_new_label(r), r->unit = f->unit, r->inl_copy = ++r->ncopies;
        const char *end = r->inl_end;
        z51_gen_block(r, body); /* (its loops go above the caller's: a break in it is its own) */
        z51_label(r, end);
        r->inl = outer, r->inl_end = outer_end, r->unit = unit, r->at = at, r->inl_copy = copy;
        return;
    }
    if (f->is_sig) {
        if (r->in_rom) {
            z51_emit(r, "call %s", r->icall); /* (its JP's address written just before) */
        } else {
            z51_label(r, r->icall), z51_emit(r, "call 0"); /* (its address written there before) */
        }
    } else {
        z51_emit(r, "call %s%s", far ? "@far." : "", f->s->label);
    }
    if (z51_byte_like(r, f->rtype) && f->rtype != Z51_T_BOOL && f->rreg != Z51_R_A) {
        z51_emit(r, "ld a,%s", z51_reg_names[f->rreg]);
    }
    if (z51_word_like(r, f->rtype)) {
        if (f->rreg == Z51_R_DE) {
            z51_emit(r, "ex de,hl");
        } else if (f->rreg == Z51_R_BC) {
            z51_emit(r, "ld h,b"), z51_emit(r, "ld l,c");
        } else if (f->rreg == Z51_R_IX) {
            z51_emit(r, "push ix"), z51_emit(r, "pop hl");
        }
    }
}

/* the same place, written the same way, with no call or ++ / -- in it (an address made twice gives
 * the same) */
bool z51_same_place(const Z51Node *a, const Z51Node *b)
{
    if (!a || !b) {
        return a == b;
    }
    if (a->kind != b->kind || a->op != b->op || a->type != b->type) {
        return false;
    }
    switch (a->kind) {
    case Z51_N_NUM: return a->value == b->value;
    case Z51_N_NAME: return a->sym == b->sym;
    case Z51_N_FIELD: return a->f == b->f && z51_same_place(a->a, b->a);
    case Z51_N_INDEX:
    case Z51_N_BIN: return z51_same_place(a->a, b->a) && z51_same_place(a->b, b->b);
    case Z51_N_UN: return a->op != Z51_OP_INC && a->op != Z51_OP_DEC && z51_same_place(a->a, b->a);
    case Z51_N_DEREF:
    case Z51_N_CAST:
    case Z51_N_WIDEN: return z51_same_place(a->a, b->a);
    default: return false;
    }
}

/* a, b = b, a on bytes: each address once (DE, HL), the bytes crossed through A and B, nothing on
 * the stack */
bool z51_gen_swap2(Z51 *r, const Z51Stmt *s)
{
    if (s->n != 2) {
        return false;
    }
    Z51Node *t0 = s->targets[0], *t1 = s->targets[1];
    if (z51_size_of(r, t0->type) != 1 || z51_size_of(r, t1->type) != 1 ||
        !z51_same_place(s->values[0], t1) || !z51_same_place(s->values[1], t0)) {
        return false;
    }
    z51_gen_addr(r, t1);
    size_t mark = r->outlen;
    int nmark = r->nmap;
    z51_emit(r, "ex de,hl");
    size_t from = r->outlen;
    z51_gen_addr(r, t0);
    bool de = false; /* did t0's address need DE (or call something)? then through the stack */
    for (const char *l = r->out + from; *l && !de;) {
        const char *e = strchr(l, '\n');
        char line[300];
        snprintf(line, sizeof line, "%.*s", (int)(e ? e - l : (long)strlen(l)), l);
        de = (z51_line_regs(line, NULL, 0) & (Z51_RG_D | Z51_RG_E)) || strstr(line, "call") ||
             strstr(line, "rst") || strstr(line, "ex de");
        l = e ? e + 1 : l + strlen(l);
    }
    if (de) {
        r->outlen = mark, r->out[mark] = 0, r->nmap = nmark;
        z51_emit(r, "push hl");
        z51_gen_addr(r, t0);
        z51_emit(r, "pop de");
    }
    z51_emit(r, "ld a,(de)"), z51_emit(r, "ld b,(hl)"), z51_emit(r, "ld (hl),a"),
        z51_emit(r, "ld a,b"), z51_emit(r, "ld (de),a");
    return true;
}

Z51Node *z51_synth(Z51 *r, int kind, Z51Node *a, int type)
{
    Z51Node *n = z51_alloc(r, sizeof *n);
    n->kind = kind, n->a = a, n->type = type, n->checked = true;
    if (a) {
        n->line = a->line, n->col = a->col;
    }
    return n;
}

Z51Node *z51_num(Z51 *r, int32_t v, int type)
{
    Z51Node *n = z51_synth(r, Z51_N_NUM, NULL, type);
    n->value = v;
    return n;
}

/* the elements of an array place after the first take its value: an overlapping copy */
void z51_spread_first(Z51 *r, Z51Node *a)
{
    Z51TypeInfo *t = z51_ty(r, a->type);
    int esize = z51_size_of(r, t->elem), total = t->size;
    if (total <= esize) {
        return;
    }
    z51_gen_addr(r, a);
    z51_emit(r, "ld d,h"), z51_emit(r, "ld e,l");
    if (esize <= 3) {
        for (int i = 0; i < esize; i++) {
            z51_emit(r, "inc de");
        }
    } else {
        z51_emit(r, "push hl"), z51_emit(r, "ld hl,%d", esize), z51_emit(r, "add hl,de"),
            z51_emit(r, "ex de,hl"), z51_emit(r, "pop hl");
    }
    z51_emit(r, "ld bc,%d", total - esize);
    z51_emit(r, "ldir");
}

Z51Node *z51_element(Z51 *r, Z51Node *a, int i)
{
    Z51Node *x = z51_synth(r, Z51_N_INDEX, a, z51_ty(r, a->type)->elem);
    x->b = z51_num(r, i, i <= 255 ? Z51_T_BYTE : Z51_T_WORD);
    return x;
}

/* a number made another (what convert() left for run time) */
static void gen_convert(Z51 *r, Z51Node *e)
{
    Z51Node *x = e->args[0];
    int from = x->type, to = e->type;
    bool simple = z51_is_simple(r, x) && x->kind != Z51_N_NUM;
    if (from == Z51_T_BOOL) {
        z51_gen_bool(r, x);
        if (z51_word_like(r, to)) {
            z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
        }
        return;
    }
    if (e->builtin == Z51_B_FRAC) {
        if (simple) {
            z51_emit(r, "ld a,(%s)", z51_ref(r, x));
        } else {
            z51_gen_word(r, x), z51_emit(r, "ld a,l");
        }
        return;
    }
    if (z51_is_fixed(from) && !z51_is_fixed(to)) { /* the integer part */
        if (simple) {
            z51_emit(r, "ld a,(%s+1)", z51_ref(r, x));
        } else {
            z51_gen_word(r, x), z51_emit(r, "ld a,h");
        }
        if (z51_word_like(r, to)) {
            if (from == Z51_T_SFIX) {
                z51_emit(r, "ld l,a"), z51_emit(r, "rla"), z51_emit(r, "sbc a,a"),
                    z51_emit(r, "ld h,a");
            } else {
                z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
            }
        }
        return;
    }
    if (!z51_is_fixed(from) && z51_is_fixed(to)) { /* the whole number as the integer part */
        if (z51_byte_like(r, from)) {
            z51_gen_byte(r, x);
        } else if (simple) {
            z51_emit(r, "ld a,(%s)", z51_ref(r, x));
        } else {
            z51_gen_word(r, x), z51_emit(r, "ld a,l");
        }
        z51_emit(r, "ld h,a"), z51_emit(r, "ld l,0");
        return;
    }
    if (z51_byte_like(r, to)) { /* a word's low byte */
        if (!z51_word_like(r, from)) {
            z51_gen_byte(r, x);
        } else if (simple) {
            z51_emit(r, "ld a,(%s)", z51_ref(r, x));
        } else {
            z51_gen_word(r, x), z51_emit(r, "ld a,l");
        }
        return;
    }
    if (z51_byte_like(r, from)) {
        z51_gen_byte(r, x);
        if (from == Z51_T_SBYTE) {
            z51_emit(r, "ld l,a"), z51_emit(r, "rla"), z51_emit(r, "sbc a,a"),
                z51_emit(r, "ld h,a");
        } else {
            z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
        }
    } else {
        z51_gen_word(r, x);
    }
}

/* a byte value whose code leaves HL alone (A, and B for an operation's other side) */
static bool hl_free(Z51 *r, Z51Node *e)
{
    if (a_only(r, e)) {
        return true;
    }
    return e->kind == Z51_N_BIN && z51_byte_like(r, e->type) && e->type != Z51_T_BOOL &&
           (e->op == '&' || e->op == '|' || e->op == '^' || e->op == '+' || e->op == '-') &&
           !(z51_is_simple(r, e->b) && e->b->kind != Z51_N_NUM) && hl_free(r, e->a) &&
           hl_free(r, e->b);
}

/* HL = h (its address when addr) and A = the byte v: an order that keeps both, or A pushed */
static void hl_and_a(Z51 *r, Z51Node *h, bool addr, Z51Node *v)
{
    if (hl_free(r, v)) {
        addr ? z51_gen_addr(r, h) : z51_gen_word(r, h);
        z51_gen_byte(r, v);
    } else if (!addr && arg_simple(r, h)) {
        z51_gen_byte(r, v);
        load_simple(r, h, Z51_R_HL);
    } else {
        z51_gen_byte(r, v);
        z51_emit(r, "push af");
        addr ? z51_gen_addr(r, h) : z51_gen_word(r, h);
        z51_emit(r, "pop af");
    }
}

/* n bytes from HL take A (n known, not 0): up to 5 one by one (smaller and faster than LDIR's
 * setting up), more by LDIR from the first */
static void spread(Z51 *r, int n)
{
    z51_emit(r, "ld (hl),a");
    if (n <= 5) {
        for (int i = 1; i < n; i++) {
            z51_emit(r, "inc hl"), z51_emit(r, "ld (hl),a");
        }
        return;
    }
    z51_emit(r, "ld d,h"), z51_emit(r, "ld e,l"), z51_emit(r, "inc de"),
        z51_emit(r, "ld bc,%d", n - 1), z51_emit(r, "ldir");
}

void z51_gen_builtin(Z51 *r, Z51Node *e)
{
    if (z51_m6(r)) {
        z51_m6_call(r, e);
        return;
    }
    Z51Node *x = e->nargs > 0 ? e->args[0] : NULL, *y = e->nargs > 1 ? e->args[1] : NULL,
            *z = e->nargs > 2 ? e->args[2] : NULL;
    switch (e->builtin) {
    case Z51_B_ABS: /* negated when its sign bit is set */
        if (z51_size_of(r, e->type) == 1) {
            z51_gen_byte(r, x);
            z51_z80_family(r)->abs_a(r);
        } else {
            const char *keep = z51_new_label(r);
            z51_gen_word(r, x);
            z51_emit(r, "bit 7,h"), z51_emit(r, "jp z,%s", keep);
            neg_hl(r);
            z51_label(r, keep);
        }
        return;
    case Z51_B_SIN:
    case Z51_B_COS: /* (the runtime's: C says which) */
        z51_gen_word(r, x);
        z51_emit(r, "ld c,%d", e->builtin == Z51_B_SIN ? 0 : 64);
        z51_emit(r, "call @sincos");
        r->use_sincos = true;
        return;
    case Z51_B_SQRT:
        z51_gen_word(r, x);
        z51_emit(r, "call @sqrtfix");
        r->use_sqrtfix = true;
        return;
    case Z51_B_MIN:
    case Z51_B_MAX: { /* compared unsigned (signed ones with their sign bits turned over), the other
                         kept */
        bool sgn = z51_is_signed(e->type);
        const char *keep = z51_new_label(r),
                   *jump = e->builtin == Z51_B_MIN ? "jp c,%s" : "jp nc,%s";
        if (x->kind == Z51_N_NUM && y->kind != Z51_N_NUM) {
            x = e->args[1], y = e->args[0]; /* (either way round) */
        }
        if (z51_size_of(r, e->type) == 1 &&
            y->kind == Z51_N_NUM) { /* CP n: n (its sign bit turned over) */
            int k = (int)(y->value & 0xFF) ^ (sgn ? 128 : 0);
            z51_gen_byte(r, x);
            if (sgn) {
                z51_emit(r, "xor 128");
            }
            z51_emit(r, "cp %d", k);
            z51_emit(r, jump, keep);
            z51_emit(r, "ld a,%d", k);
            z51_label(r, keep);
            if (sgn) {
                z51_emit(r, "xor 128");
            }
        } else if (z51_size_of(r, e->type) == 1) { /* A = x, B = y */
            byte_pair(r, x, y);
            if (sgn) {
                z51_emit(r, "xor 128"), z51_emit(r, "ld c,a"), z51_emit(r, "ld a,b"),
                    z51_emit(r, "xor 128"), z51_emit(r, "ld b,a"), z51_emit(r, "ld a,c");
            }
            z51_emit(r, "cp b");
            z51_emit(r, jump, keep);
            z51_emit(r, "ld a,b");
            z51_label(r, keep);
            if (sgn) {
                z51_emit(r, "xor 128");
            }
        } else { /* HL = x, DE = y; HL - DE + DE leaves HL and the carry of x < y */
            word_pair(r, x, y);
            if (sgn) {
                z51_emit(r, "ld a,h"), z51_emit(r, "xor 128"), z51_emit(r, "ld h,a"),
                    z51_emit(r, "ld a,d"), z51_emit(r, "xor 128"), z51_emit(r, "ld d,a");
            }
            z51_emit(r, "or a"), z51_emit(r, "sbc hl,de"), z51_emit(r, "add hl,de");
            z51_emit(r, jump, keep);
            z51_emit(r, "ex de,hl");
            z51_label(r, keep);
            if (sgn) {
                z51_emit(r, "ld a,h"), z51_emit(r, "xor 128"), z51_emit(r, "ld h,a");
            }
        }
        return;
    }
    case Z51_B_WORD2: /* H and L: the one whose code leaves HL alone last, or the low byte kept on
                         the stack */
        if (hl_free(r, y)) {
            z51_gen_byte(r, x), z51_emit(r, "ld h,a");
            z51_gen_byte(r, y), z51_emit(r, "ld l,a");
        } else if (hl_free(r, x)) {
            z51_gen_byte(r, y), z51_emit(r, "ld l,a");
            z51_gen_byte(r, x), z51_emit(r, "ld h,a");
        } else {
            z51_gen_byte(r, y), z51_emit(r, "push af");
            z51_gen_byte(r, x), z51_emit(r, "ld h,a");
            z51_emit(r, "pop af"), z51_emit(r, "ld l,a");
        }
        return;
    case Z51_B_BYTE:
    case Z51_B_WORD:
    case Z51_B_SBYTE:
    case Z51_B_SWORD:
    case Z51_B_FIX:
    case Z51_B_SFIX:
    case Z51_B_INT:
    case Z51_B_FRAC: gen_convert(r, e); return;
    case Z51_B_HI:
    case Z51_B_LO:
        if (z51_is_simple(r, x) && x->kind != Z51_N_NUM) {
            z51_emit(r, "ld a,(%s%s)", z51_ref(r, x), e->builtin == Z51_B_HI ? "+1" : "");
        } else {
            z51_gen_word(r, x), z51_emit(r, e->builtin == Z51_B_HI ? "ld a,h" : "ld a,l");
        }
        return;
    case Z51_B_IN:
        if (x->kind == Z51_N_NUM) {
            z51_emit(r, "ld a,%d", (int)((x->value >> 8) & 0xFF));
            z51_emit(r, "in a,(%d)", (int)(x->value & 0xFF));
        } else {
            z51_gen_word(r, x);
            z51_emit(r, "ld b,h"), z51_emit(r, "ld c,l"), z51_emit(r, "in a,(c)");
        }
        return;
    case Z51_B_OUT:
        if (x->kind == Z51_N_NUM && x->value <= 0xFF) {
            z51_gen_byte(r, y);
            z51_emit(r, "out (%d),a", (int)x->value);
        } else if (z51_is_simple(r, x)) {
            z51_gen_byte(r, y);
            load_simple(r, x, Z51_R_BC);
            z51_emit(r, "out (c),a");
        } else {
            z51_gen_word(r, x);
            z51_emit(r, "push hl");
            z51_gen_byte(r, y);
            z51_emit(r, "pop bc");
            z51_emit(r, "out (c),a");
        }
        return;
    case Z51_B_HALT:   /* the next frame: on the CPC the interrupt of its VSYNC, on the ZX81 its
                          frame count (@halt) */
        r->use_halt = r->profile->family == Z51_CPC || r->profile->family == Z51_ZX81_FAMILY;
        z51_emit(r, r->use_halt ? "call @halt" : "halt");
        return;
    case Z51_B_DI: z51_emit(r, "di"); return;
    case Z51_B_EI: z51_emit(r, "ei"); return;
    case Z51_B_ROL: z51_gen_byte(r, x), z51_emit(r, "rlca"); return;
    case Z51_B_ROR: z51_gen_byte(r, x), z51_emit(r, "rrca"); return;
    case Z51_B_SWAP:
        z51_gen_byte(r, x), z51_emit(r, "rlca"), z51_emit(r, "rlca"), z51_emit(r, "rlca"),
            z51_emit(r, "rlca");
        return;
    case Z51_B_COPY: {
        if (z->kind == Z51_N_NUM && !z->value) {
            return;
        }
        if (z->kind == Z51_N_NUM) { /* the count known: balanced, a few bytes through A (BC left
                                     * alone), more by LDIR; speed and size: B-10 */
            int n = (int)(z->value & 0xFFFF);
            word_pair(r, y, x); /* HL from, DE to */
            z51_emit_copy(r, n, z51_copy_way(r, n, n <= 8 ? Z51_COPY_THROUGH_A : Z51_COPY_LDIR));
            return;
        }
        z51_gen_word(r, x), z51_emit(r, "push hl");
        z51_gen_word(r, y), z51_emit(r, "push hl");
        z51_gen_word(r, z), z51_emit(r, "ld b,h"), z51_emit(r, "ld c,l");
        z51_emit(r, "pop hl"), z51_emit(r, "pop de");
        const char *skip = NULL;
        if (z->kind != Z51_N_NUM) {
            skip = z51_new_label(r);
            z51_emit(r, "ld a,b"), z51_emit(r, "or c"), z51_emit(r, "jr z,%s", skip);
        }
        z51_emit(r, "ldir");
        if (skip) {
            z51_label(r, skip);
        }
        return;
    }
    case Z51_B_FILL: {
        if (z->kind == Z51_N_NUM && !z->value) {
            return;
        }
        if (z->kind == Z51_N_NUM) { /* the count known: no stack, no test */
            hl_and_a(r, x, false, y);
            spread(r, (int)(z->value & 0xFFFF));
            return;
        }
        z51_gen_word(r, x), z51_emit(r, "push hl");
        z51_gen_word(r, z), z51_emit(r, "push hl");
        z51_gen_byte(r, y);
        z51_emit(r, "pop bc"), z51_emit(r, "pop hl");
        const char *skip = z51_new_label(r);
        z51_emit(r, "ld e,a");
        z51_emit(r, "ld a,b"), z51_emit(r, "or c"), z51_emit(r, "jr z,%s", skip);
        z51_emit(r, "ld (hl),e");
        z51_emit(r, "dec bc");
        z51_emit(r, "ld a,b"), z51_emit(r, "or c"), z51_emit(r, "jr z,%s", skip);
        z51_emit(r, "ld d,h"), z51_emit(r, "ld e,l"), z51_emit(r, "inc de");
        z51_emit(r, "ldir");
        z51_label(r, skip);
        return;
    }
    case Z51_B_CLEAR: {
        Z51TypeInfo *t = z51_ty(r, x->type);
        if (z51_size_of(r, t->elem) == 1) {
            hl_and_a(r, x, true, y);
            spread(r, t->n);
            return;
        }
        z51_gen_assign(r, z51_element(r, x, 0), y);
        z51_spread_first(r, x);
        return;
    }
    }
}
