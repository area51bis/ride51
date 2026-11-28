/*
 * emu/x86/x86_float.c - The 387's arithmetic in software (see x86_float.h).
 *
 * Finite values are worked on unpacked: a sign, an unbiased exponent and a
 * significand normalized to bit 63 (Num: value = sig * 2^(exp - 63)), with
 * the bits below it kept for rounding in a second word. round_pack()
 * rounds to the precision and range and raises what the 387 raises.
 * Transcendentals use Wide numbers: 128-bit significands, rounded once at
 * the end; their series and reductions keep the error far below the
 * final rounding.
 */
#include "emu/x86/x86_float.h"

#include <string.h>

#define BIAS        16383
#define EXP_MAX     0x7FFF
#define INT_BIT     0x8000000000000000ull
#define QUIET_BIT   0x4000000000000000ull
#define WRAP        24576     /* the exponent adjust of unmasked overflow and underflow */

/* ---- 64 and 128-bit helpers --------------------------------------------------- */

static unsigned clz64(uint64_t v)
{
    unsigned n = 0;
    if (v == 0) {
        return 64;
    }
    while (!(v & INT_BIT)) {
        v <<= 1;
        n++;
    }
    return n;
}

static void mul64(uint64_t a, uint64_t b, uint64_t *hi, uint64_t *lo)
{
    uint64_t a0 = a & 0xFFFFFFFFu, a1 = a >> 32, b0 = b & 0xFFFFFFFFu, b1 = b >> 32;
    uint64_t p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    uint64_t mid = (p00 >> 32) + (p01 & 0xFFFFFFFFu) + (p10 & 0xFFFFFFFFu);
    *lo = (p00 & 0xFFFFFFFFu) | mid << 32;
    *hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
}

/* (hi:lo) >> n, what falls off kept as a sticky bit 0 of lo. */
static void shift_right_sticky(uint64_t *hi, uint64_t *lo, uint32_t n)
{
    uint64_t sticky;
    if (n == 0) {
        return;
    }
    if (n >= 128) {
        sticky = (*hi | *lo) != 0;
        *hi = 0;
        *lo = sticky;
        return;
    }
    if (n >= 64) {
        sticky = *lo != 0 || (n > 64 && (*hi << (128 - n)) != 0);
        *lo = (n == 64 ? *hi : *hi >> (n - 64)) | sticky;
        *hi = 0;
        return;
    }
    sticky = (*lo << (64 - n)) != 0;
    *lo = (*lo >> n) | (*hi << (64 - n)) | sticky;
    *hi >>= n;
}

static void shift_left128(uint64_t *hi, uint64_t *lo, unsigned n)
{
    if (n == 0) {
        return;
    }
    if (n >= 64) {
        *hi = *lo << (n - 64);
        *lo = 0;
        return;
    }
    *hi = (*hi << n) | (*lo >> (64 - n));
    *lo <<= n;
}

static bool lt128(uint64_t ah, uint64_t al, uint64_t bh, uint64_t bl)
{
    return ah < bh || (ah == bh && al < bl);
}

static void sub128(uint64_t *ah, uint64_t *al, uint64_t bh, uint64_t bl)
{
    uint64_t borrow = *al < bl;
    *al -= bl;
    *ah -= bh + borrow;
}

static void add128(uint64_t *ah, uint64_t *al, uint64_t bh, uint64_t bl)
{
    *al += bl;
    *ah += bh + (*al < bl);
}

/* ---- Values ------------------------------------------------------------------------ */

X86F80 x86_f80_make(bool sign, unsigned exponent, uint64_t sig)
{
    X86F80 r;
    r.sig = sig;
    r.se = (uint16_t)((sign ? 0x8000u : 0) | (exponent & EXP_MAX));
    return r;
}

X86F80 x86_f80_indefinite(void)
{
    return x86_f80_make(true, EXP_MAX, INT_BIT | QUIET_BIT);
}

X86F80 x86_f80_zero(bool sign)
{
    return x86_f80_make(sign, 0, 0);
}

X86F80 x86_f80_one(void)
{
    return x86_f80_make(false, BIAS, INT_BIT);
}

static X86F80 infinity(bool sign)
{
    return x86_f80_make(sign, EXP_MAX, INT_BIT);
}

static unsigned exponent_of(X86F80 a)
{
    return a.se & EXP_MAX;
}

X86FloatClass x86_f80_class(X86F80 a)
{
    unsigned e = exponent_of(a);
    bool integer = (a.sig & INT_BIT) != 0;
    if (e == EXP_MAX) {
        if (!integer) {
            return X86_FC_UNSUPPORTED;   /* pseudo-NaN, pseudo-infinity */
        }
        return (a.sig << 1) == 0 ? X86_FC_INFINITY : X86_FC_NAN;
    }
    if (e == 0) {
        return a.sig == 0 ? X86_FC_ZERO : X86_FC_DENORMAL;
    }
    return integer ? X86_FC_NORMAL : X86_FC_UNSUPPORTED;   /* unnormal */
}

static bool is_snan(X86F80 a)
{
    return x86_f80_class(a) == X86_FC_NAN && !(a.sig & QUIET_BIT);
}

void x86_float_env(X86FloatEnv *env, uint16_t control)
{
    static const uint8_t PRECISION[4] = { 24, 64, 53, 64 };   /* 01 is reserved */
    env->masks = (uint8_t)(control & 0x3F);
    env->precision = PRECISION[(control >> 8) & 3];
    env->rounding = (uint8_t)((control >> 10) & 3);
    env->flags = 0;
    env->rounded_up = false;
}

/* ---- Unpacking and rounding ---------------------------------------------------- */

typedef struct Num {
    bool     sign;
    int32_t  exp;    /* unbiased */
    uint64_t sig;    /* normalized (bit 63) when not zero */
} Num;

/* A finite value unpacked; denormal operands raise DE. */
static Num unpack(X86FloatEnv *env, X86F80 a)
{
    Num n;
    n.sign = x86_f80_sign(a);
    n.sig = a.sig;
    if (exponent_of(a) == 0) {
        unsigned shift;
        if (a.sig == 0) {
            n.exp = 0;
            return n;
        }
        env->flags |= X86_FE_DENORMAL;
        shift = clz64(a.sig);
        n.sig <<= shift;
        n.exp = 1 - BIAS - (int32_t)shift;
        return n;
    }
    n.exp = (int32_t)exponent_of(a) - BIAS;
    return n;
}

static void raise(X86FloatEnv *env, unsigned flags)
{
    env->flags |= (uint8_t)flags;
}

/* Rounds sign * (hi.lo) * 2^(exp - 63), hi normalized, to the precision
 * and range, as the 387 does. */
static X86F80 round_pack_p(X86FloatEnv *env, bool sign, int32_t exp, uint64_t hi, uint64_t lo,
                           unsigned precision)
{
    int32_t e = exp + BIAS;
    bool tiny = false, inexact, round, sticky, increment;
    uint64_t unit = precision >= 64 ? 1 : 1ull << (64 - precision);
    if (hi == 0 && lo == 0) {
        return x86_f80_zero(sign);
    }
    if (e < 1) {
        if (!(env->masks & X86_FE_UNDERFLOW)) {
            raise(env, X86_FE_UNDERFLOW);
            e += WRAP;
        } else {
            tiny = true;
            shift_right_sticky(&hi, &lo, (uint32_t)(1 - e));
            e = 0;
        }
    }
    if (precision >= 64) {
        round = (lo >> 63) != 0;
        sticky = (lo << 1) != 0;
    } else {
        round = (hi >> (63 - precision)) & 1;
        sticky = (hi & ((1ull << (63 - precision)) - 1)) != 0 || lo != 0;
    }
    inexact = round || sticky;
    switch (env->rounding) {
    case X86_ROUND_NEAREST: increment = round && (sticky || (hi & unit)); break;
    case X86_ROUND_UP:      increment = !sign && inexact; break;
    case X86_ROUND_DOWN:    increment = sign && inexact; break;
    default:                increment = false; break;
    }
    hi &= ~(unit - 1);
    if (increment) {
        hi += unit;
        if (hi == 0) {
            hi = INT_BIT;   /* carried out of the significand */
            e++;
        } else if (e == 0 && (hi & INT_BIT)) {
            e = 1;          /* a denormal rounded up into the normals */
        }
    }
    if (tiny && inexact) {
        raise(env, X86_FE_UNDERFLOW);
    }
    if (e >= EXP_MAX) {
        if (!(env->masks & X86_FE_OVERFLOW)) {
            raise(env, X86_FE_OVERFLOW);
            e -= WRAP;
        } else {
            bool to_infinity = env->rounding == X86_ROUND_NEAREST ||
                               (env->rounding == X86_ROUND_UP && !sign) ||
                               (env->rounding == X86_ROUND_DOWN && sign);
            raise(env, X86_FE_OVERFLOW | X86_FE_PRECISION);
            env->rounded_up = to_infinity;
            if (to_infinity) {
                return infinity(sign);
            }
            return x86_f80_make(sign, EXP_MAX - 1, ~(unit - 1));
        }
    }
    if (inexact) {
        raise(env, X86_FE_PRECISION);
        env->rounded_up = increment;
    }
    return x86_f80_make(sign, (unsigned)e, hi);
}

static X86F80 round_pack(X86FloatEnv *env, bool sign, int32_t exp, uint64_t hi, uint64_t lo)
{
    return round_pack_p(env, sign, exp, hi, lo, env->precision);
}

/* Normalizes (hi:lo) and rounds; zero gives a zero of `sign`. */
static X86F80 normalize_round(X86FloatEnv *env, bool sign, int32_t exp, uint64_t hi,
                              uint64_t lo, unsigned precision)
{
    unsigned shift;
    if (hi == 0 && lo == 0) {
        return x86_f80_zero(sign);
    }
    shift = hi != 0 ? clz64(hi) : 64 + clz64(lo);
    shift_left128(&hi, &lo, shift);
    return round_pack_p(env, sign, exp - (int32_t)shift, hi, lo, precision);
}

/* ---- NaNs and invalid operations -------------------------------------------------- */

static X86F80 invalid(X86FloatEnv *env)
{
    raise(env, X86_FE_INVALID);
    return x86_f80_indefinite();
}

static X86F80 quiet(X86F80 a)
{
    a.sig |= QUIET_BIT;
    return a;
}

/* The result of an operation with a NaN or an unsupported operand among
 * a and b (b NULL: one operand); true if there was one. */
static bool special_nan(X86FloatEnv *env, X86F80 a, const X86F80 *b, X86F80 *out)
{
    X86FloatClass ca = x86_f80_class(a), cb = b ? x86_f80_class(*b) : X86_FC_ZERO;
    if (ca == X86_FC_UNSUPPORTED || cb == X86_FC_UNSUPPORTED) {
        *out = invalid(env);
        return true;
    }
    if (ca != X86_FC_NAN && cb != X86_FC_NAN) {
        return false;
    }
    if (is_snan(a) || (b && is_snan(*b))) {
        raise(env, X86_FE_INVALID);
    }
    if (ca == X86_FC_NAN && cb == X86_FC_NAN) {
        *out = quiet((a.sig << 1) >= (b->sig << 1) ? a : *b);   /* the larger significand */
    } else {
        *out = quiet(ca == X86_FC_NAN ? a : *b);
    }
    return true;
}

/* ---- Addition --------------------------------------------------------------------- */

static X86F80 add_signed(X86FloatEnv *env, X86F80 a, X86F80 b, bool negate)
{
    X86FloatClass ca, cb;
    Num x, y;
    X86F80 r;
    uint64_t hi, lo, bhi, blo;
    int32_t d;
    if (special_nan(env, a, &b, &r)) {
        return r;
    }
    if (negate) {
        b.se ^= 0x8000u;
    }
    ca = x86_f80_class(a);
    cb = x86_f80_class(b);
    if (ca == X86_FC_INFINITY || cb == X86_FC_INFINITY) {
        if (ca == X86_FC_INFINITY && cb == X86_FC_INFINITY &&
            x86_f80_sign(a) != x86_f80_sign(b)) {
            return invalid(env);
        }
        return ca == X86_FC_INFINITY ? a : b;
    }
    x = unpack(env, a);
    y = unpack(env, b);
    if (ca == X86_FC_ZERO && cb == X86_FC_ZERO) {
        return x86_f80_zero(x.sign == y.sign ? x.sign : env->rounding == X86_ROUND_DOWN);
    }
    if (ca == X86_FC_ZERO) {
        return round_pack(env, y.sign, y.exp, y.sig, 0);
    }
    if (cb == X86_FC_ZERO) {
        return round_pack(env, x.sign, x.exp, x.sig, 0);
    }
    if (x.exp < y.exp || (x.exp == y.exp && x.sig < y.sig)) {
        Num t = x;
        x = y;
        y = t;
    }
    d = x.exp - y.exp;
    hi = x.sig;
    lo = 0;
    bhi = y.sig;
    blo = 0;
    shift_right_sticky(&bhi, &blo, (uint32_t)d);
    if (x.sign == y.sign) {
        add128(&hi, &lo, bhi, blo);
        if (hi < x.sig) {   /* a carry out of bit 63 */
            uint64_t sticky = lo & 1;
            lo = (lo >> 1) | (hi << 63) | sticky;
            hi = (hi >> 1) | INT_BIT;
            return round_pack(env, x.sign, x.exp + 1, hi, lo);
        }
        return round_pack(env, x.sign, x.exp, hi, lo);
    }
    sub128(&hi, &lo, bhi, blo);
    if (hi == 0 && lo == 0) {
        return x86_f80_zero(env->rounding == X86_ROUND_DOWN);
    }
    return normalize_round(env, x.sign, x.exp, hi, lo, env->precision);
}

X86F80 x86_f80_add(X86FloatEnv *env, X86F80 a, X86F80 b)
{
    return add_signed(env, a, b, false);
}

X86F80 x86_f80_sub(X86FloatEnv *env, X86F80 a, X86F80 b)
{
    return add_signed(env, a, b, true);
}

/* ---- Multiplication and division ------------------------------------------- */

X86F80 x86_f80_mul(X86FloatEnv *env, X86F80 a, X86F80 b)
{
    X86FloatClass ca, cb;
    bool sign = x86_f80_sign(a) != x86_f80_sign(b);
    Num x, y;
    X86F80 r;
    uint64_t hi, lo;
    if (special_nan(env, a, &b, &r)) {
        return r;
    }
    ca = x86_f80_class(a);
    cb = x86_f80_class(b);
    if (ca == X86_FC_INFINITY || cb == X86_FC_INFINITY) {
        if (ca == X86_FC_ZERO || cb == X86_FC_ZERO) {
            return invalid(env);
        }
        if (ca == X86_FC_DENORMAL || cb == X86_FC_DENORMAL) {
            raise(env, X86_FE_DENORMAL);
        }
        return infinity(sign);
    }
    x = unpack(env, a);
    y = unpack(env, b);
    if (ca == X86_FC_ZERO || cb == X86_FC_ZERO) {
        return x86_f80_zero(sign);
    }
    mul64(x.sig, y.sig, &hi, &lo);
    if (hi & INT_BIT) {
        return round_pack(env, sign, x.exp + y.exp + 1, hi, lo);
    }
    shift_left128(&hi, &lo, 1);
    return round_pack(env, sign, x.exp + y.exp, hi, lo);
}

/* 128 bits of the quotient n / d (both normalized significands, so it
 * lies in (1/2, 2)), the first bit weighing 2^0; what remains sets the
 * last bit (sticky). */
static void divide_bits(uint64_t n, uint64_t d, uint64_t *qhi, uint64_t *qlo)
{
    uint64_t rem = n, carry = 0;
    unsigned i;
    *qhi = 0;
    *qlo = 0;
    for (i = 0; i < 128; i++) {
        uint64_t bit = 0;
        if (carry || rem >= d) {
            rem -= d;
            bit = 1;
        }
        carry = rem >> 63;
        rem <<= 1;
        *qhi = (*qhi << 1) | (*qlo >> 63);
        *qlo = (*qlo << 1) | bit;
    }
    *qlo |= (rem != 0 || carry) ? 1 : 0;
}

X86F80 x86_f80_div(X86FloatEnv *env, X86F80 a, X86F80 b)
{
    X86FloatClass ca, cb;
    bool sign = x86_f80_sign(a) != x86_f80_sign(b);
    Num x, y;
    X86F80 r;
    uint64_t hi, lo;
    if (special_nan(env, a, &b, &r)) {
        return r;
    }
    ca = x86_f80_class(a);
    cb = x86_f80_class(b);
    if (ca == X86_FC_INFINITY) {
        return cb == X86_FC_INFINITY ? invalid(env) : infinity(sign);
    }
    if (cb == X86_FC_INFINITY) {
        if (ca == X86_FC_DENORMAL) {
            raise(env, X86_FE_DENORMAL);
        }
        return x86_f80_zero(sign);
    }
    x = unpack(env, a);
    y = unpack(env, b);
    if (cb == X86_FC_ZERO) {
        if (ca == X86_FC_ZERO) {
            return invalid(env);
        }
        raise(env, X86_FE_ZERO_DIVIDE);
        return infinity(sign);
    }
    if (ca == X86_FC_ZERO) {
        return x86_f80_zero(sign);
    }
    divide_bits(x.sig, y.sig, &hi, &lo);   /* bit 127 weighs 2^(x.exp - y.exp) */
    return normalize_round(env, sign, x.exp - y.exp, hi, lo, env->precision);
}

/* ---- Square root ----------------------------------------------------------------- */

/* The square root of the 128-bit (rh:rl) followed by `zero_pairs` pairs of
 * zero bits: the root's bits in (qh:ql), whether a remainder is left. */
static bool sqrt_bits(uint64_t rh, uint64_t rl, unsigned zero_pairs, uint64_t *qh, uint64_t *ql)
{
    uint64_t remh = 0, reml = 0;
    unsigned pairs = 64 + zero_pairs, i;
    *qh = 0;
    *ql = 0;
    for (i = 0; i < pairs; i++) {
        unsigned pair = 0;
        uint64_t th, tl;
        if (i < 64) {
            pair = (unsigned)(rh >> 62);
            rh = (rh << 2) | (rl >> 62);
            rl <<= 2;
        }
        shift_left128(&remh, &reml, 2);
        reml |= pair;
        th = *qh;
        tl = *ql;
        shift_left128(&th, &tl, 2);
        tl |= 1;
        shift_left128(qh, ql, 1);
        if (!lt128(remh, reml, th, tl)) {
            sub128(&remh, &reml, th, tl);
            *ql |= 1;
        }
    }
    return remh != 0 || reml != 0;
}

X86F80 x86_f80_sqrt(X86FloatEnv *env, X86F80 a)
{
    X86FloatClass ca = x86_f80_class(a);
    X86F80 r;
    Num x;
    uint64_t rh, rl, qh, ql;
    int32_t e;
    if (special_nan(env, a, NULL, &r)) {
        return r;
    }
    if (ca == X86_FC_ZERO) {
        return a;
    }
    if (x86_f80_sign(a)) {
        return invalid(env);
    }
    if (ca == X86_FC_INFINITY) {
        return a;
    }
    x = unpack(env, a);
    /* value = R * 2^e with the integer R = sig (or 2 sig) and e even; the
     * root of R * 2^68 is Q = sqrt(R) * 2^34, 66 or 67 bits */
    e = x.exp - 63;
    rh = 0;
    rl = x.sig;
    if (e & 1) {
        shift_left128(&rh, &rl, 1);
        e--;
    }
    if (sqrt_bits(rh, rl, 34, &qh, &ql)) {
        ql |= 1;
    }
    /* sqrt(value) = Q * 2^(e/2 - 34), and (qh:ql) weighs 2^(exp - 127) */
    return normalize_round(env, false, 127 + e / 2 - 34, qh, ql, env->precision);
}

/* ---- Integers ------------------------------------------------------------------------ */

X86F80 x86_f80_from_int(int64_t v)
{
    bool sign = v < 0;
    uint64_t m = sign ? 0 - (uint64_t)v : (uint64_t)v;
    unsigned shift;
    if (m == 0) {
        return x86_f80_zero(false);
    }
    shift = clz64(m);
    return x86_f80_make(sign, (unsigned)(BIAS + 63 - (int32_t)shift), m << shift);
}

/* |a| rounded to an integer (by `rounding`), as a 64-bit magnitude; false
 * if it does not fit in 64 bits. */
static bool to_magnitude(X86FloatEnv *env, Num x, unsigned rounding, uint64_t *out)
{
    uint64_t hi = x.sig, lo = 0, unit;
    bool round, sticky, increment;
    int32_t shift = 63 - x.exp;
    if (x.sig == 0) {
        *out = 0;
        return true;
    }
    if (shift < 0) {
        return false;
    }
    shift_right_sticky(&hi, &lo, (uint32_t)shift);
    round = (lo >> 63) != 0;
    sticky = (lo << 1) != 0;
    unit = 1;
    switch (rounding) {
    case X86_ROUND_NEAREST: increment = round && (sticky || (hi & unit)); break;
    case X86_ROUND_UP:      increment = !x.sign && (round || sticky); break;
    case X86_ROUND_DOWN:    increment = x.sign && (round || sticky); break;
    default:                increment = false; break;
    }
    if (round || sticky) {
        raise(env, X86_FE_PRECISION);
        env->rounded_up = increment;
    }
    if (increment) {
        hi++;
        if (hi == 0) {
            return false;
        }
    }
    *out = hi;
    return true;
}

int64_t x86_f80_to_int(X86FloatEnv *env, X86F80 a, unsigned bits, bool truncate)
{
    X86FloatClass ca = x86_f80_class(a);
    uint64_t m, limit = 1ull << (bits - 1);
    Num x;
    if (ca == X86_FC_NAN || ca == X86_FC_INFINITY || ca == X86_FC_UNSUPPORTED) {
        raise(env, X86_FE_INVALID);
        return (int64_t)(0 - limit);
    }
    x = unpack(env, a);
    if (!to_magnitude(env, x, truncate ? X86_ROUND_ZERO : env->rounding, &m) ||
        m > (x.sign ? limit : limit - 1)) {
        env->flags &= (uint8_t)~X86_FE_PRECISION;
        raise(env, X86_FE_INVALID);
        return (int64_t)(0 - limit);
    }
    return x.sign ? (int64_t)(0 - m) : (int64_t)m;
}

X86F80 x86_f80_round_int(X86FloatEnv *env, X86F80 a)
{
    X86FloatClass ca = x86_f80_class(a);
    X86F80 r;
    Num x;
    uint64_t hi, lo;
    int32_t shift;
    bool round, sticky, increment;
    if (special_nan(env, a, NULL, &r)) {
        return r;
    }
    if (ca == X86_FC_ZERO || ca == X86_FC_INFINITY) {
        return a;
    }
    x = unpack(env, a);
    if (x.exp >= 63) {
        return a;   /* already an integer */
    }
    shift = 63 - x.exp;
    hi = x.sig;
    lo = 0;
    shift_right_sticky(&hi, &lo, (uint32_t)(shift > 127 ? 127 : shift));
    round = (lo >> 63) != 0;
    sticky = (lo << 1) != 0;
    switch (env->rounding) {
    case X86_ROUND_NEAREST: increment = round && (sticky || (hi & 1)); break;
    case X86_ROUND_UP:      increment = !x.sign && (round || sticky); break;
    case X86_ROUND_DOWN:    increment = x.sign && (round || sticky); break;
    default:                increment = false; break;
    }
    if (round || sticky) {
        raise(env, X86_FE_PRECISION);
        env->rounded_up = increment;
    }
    hi += increment ? 1 : 0;
    if (hi == 0) {
        return x86_f80_zero(x.sign);
    }
    return normalize_round(env, x.sign, 63, hi, 0, 64);
}

/* ---- Single and double ------------------------------------------------------------- */

/* A binary format: `frac` fraction bits, `ebits` exponent bits. */
static X86F80 from_binary(X86FloatEnv *env, uint64_t v, unsigned frac, unsigned ebits)
{
    unsigned bias = (1u << (ebits - 1)) - 1, emax = (1u << ebits) - 1;
    bool sign = (v >> (frac + ebits)) & 1;
    unsigned e = (unsigned)((v >> frac) & emax);
    uint64_t f = v & ((1ull << frac) - 1);
    if (e == emax) {
        if (f == 0) {
            return infinity(sign);
        }
        if (!(f >> (frac - 1))) {
            raise(env, X86_FE_INVALID);   /* a signaling NaN */
        }
        return x86_f80_make(sign, EXP_MAX, INT_BIT | QUIET_BIT | (f << (63 - frac)));
    }
    if (e == 0) {
        unsigned shift;
        if (f == 0) {
            return x86_f80_zero(sign);
        }
        raise(env, X86_FE_DENORMAL);
        shift = clz64(f);
        return x86_f80_make(sign, (unsigned)(BIAS + 64 - (int32_t)(bias + frac + shift)),
                            f << shift);
    }
    return x86_f80_make(sign, e - bias + BIAS, INT_BIT | (f << (63 - frac)));
}

X86F80 x86_f80_from_f32(X86FloatEnv *env, uint32_t v)
{
    return from_binary(env, v, 23, 8);
}

X86F80 x86_f80_from_f64(X86FloatEnv *env, uint64_t v)
{
    return from_binary(env, v, 52, 11);
}

static uint64_t to_binary(X86FloatEnv *env, X86F80 a, unsigned frac, unsigned ebits)
{
    int32_t bias = (1 << (ebits - 1)) - 1, emax = (1 << ebits) - 1;
    X86FloatClass ca = x86_f80_class(a);
    bool sign = x86_f80_sign(a);
    uint64_t s = (uint64_t)sign << (frac + ebits);
    X86FloatEnv inner = *env;
    X86F80 r;
    Num x;
    int32_t e;
    switch (ca) {
    case X86_FC_ZERO:
        return s;
    case X86_FC_INFINITY:
        return s | (uint64_t)emax << frac;
    case X86_FC_NAN:
        if (is_snan(a)) {
            raise(env, X86_FE_INVALID);
        }
        return s | (uint64_t)emax << frac | 1ull << (frac - 1) | ((a.sig << 1) >> (64 - frac));
    case X86_FC_UNSUPPORTED:
        raise(env, X86_FE_INVALID);
        return 1ull << (frac + ebits) | (uint64_t)emax << frac | 1ull << (frac - 1);
    default:
        break;
    }
    x = unpack(env, a);
    /* round to frac + 1 bits in the format's range: the 387's rounding with
     * the exponent rebiased to the format */
    inner.masks |= X86_FE_UNDERFLOW | X86_FE_OVERFLOW;
    inner.flags = 0;
    e = x.exp + bias;   /* biased in the format */
    if (e < 1) {
        /* a denormal of the format: round at its fixed point */
        uint64_t hi = x.sig, lo = 0;
        shift_right_sticky(&hi, &lo, (uint32_t)(1 - e));
        r = round_pack_p(&inner, sign, 0, hi, lo, frac + 1);
        if (inner.flags & X86_FE_PRECISION) {
            raise(env, X86_FE_UNDERFLOW);
        }
        env->flags |= inner.flags & X86_FE_PRECISION;
        env->rounded_up = inner.rounded_up;
        if (r.sig & INT_BIT) {
            return s | 1ull << frac;   /* rounded up to the smallest normal */
        }
        return s | (r.sig >> (63 - frac));
    }
    r = round_pack_p(&inner, sign, x.exp, x.sig, 0, frac + 1);
    env->flags |= inner.flags & X86_FE_PRECISION;
    env->rounded_up = inner.rounded_up;
    e = (int32_t)exponent_of(r) - BIAS + bias;
    if (e >= emax) {
        bool to_infinity = env->rounding == X86_ROUND_NEAREST ||
                           (env->rounding == X86_ROUND_UP && !sign) ||
                           (env->rounding == X86_ROUND_DOWN && sign);
        raise(env, X86_FE_OVERFLOW | X86_FE_PRECISION);
        if (to_infinity) {
            return s | (uint64_t)emax << frac;
        }
        return s | (uint64_t)(emax - 1) << frac | ((1ull << frac) - 1);
    }
    return s | (uint64_t)e << frac | ((r.sig << 1) >> (64 - frac));
}

uint32_t x86_f80_to_f32(X86FloatEnv *env, X86F80 a)
{
    return (uint32_t)to_binary(env, a, 23, 8);
}

uint64_t x86_f80_to_f64(X86FloatEnv *env, X86F80 a)
{
    return to_binary(env, a, 52, 11);
}

/* ---- Packed BCD ----------------------------------------------------------------------- */

X86F80 x86_f80_from_bcd(const uint8_t bcd[10])
{
    uint64_t v = 0;
    int i;
    for (i = 8; i >= 0; i--) {
        v = v * 100 + (uint64_t)(bcd[i] >> 4) * 10 + (bcd[i] & 0x0F);
    }
    if (v == 0) {
        return x86_f80_zero((bcd[9] & 0x80) != 0);
    }
    return (bcd[9] & 0x80) ? x86_f80_neg(x86_f80_from_int((int64_t)v))
                           : x86_f80_from_int((int64_t)v);
}

bool x86_f80_to_bcd(X86FloatEnv *env, X86F80 a, uint8_t bcd[10])
{
    static const uint8_t INDEFINITE[10] = { 0, 0, 0, 0, 0, 0, 0, 0xC0, 0xFF, 0xFF };
    X86FloatClass ca = x86_f80_class(a);
    uint64_t m;
    Num x;
    int i;
    if (ca == X86_FC_NAN || ca == X86_FC_INFINITY || ca == X86_FC_UNSUPPORTED) {
        raise(env, X86_FE_INVALID);
        memcpy(bcd, INDEFINITE, 10);
        return false;
    }
    x = unpack(env, a);
    if (!to_magnitude(env, x, env->rounding, &m) || m > 999999999999999999ull) {
        raise(env, X86_FE_INVALID);
        memcpy(bcd, INDEFINITE, 10);
        return false;
    }
    for (i = 0; i < 9; i++) {
        unsigned two = (unsigned)(m % 100);
        m /= 100;
        bcd[i] = (uint8_t)((two / 10) << 4 | (two % 10));
    }
    bcd[9] = x.sign ? 0x80 : 0;
    return true;
}

/* ---- Small operations --------------------------------------------------------------- */

X86F80 x86_f80_abs(X86F80 a)
{
    a.se &= 0x7FFFu;
    return a;
}

X86F80 x86_f80_neg(X86F80 a)
{
    a.se ^= 0x8000u;
    return a;
}

unsigned x86_f80_compare(X86FloatEnv *env, X86F80 a, X86F80 b, bool quiet_compare)
{
    X86FloatClass ca = x86_f80_class(a), cb = x86_f80_class(b);
    Num x, y;
    bool xs, ys;
    if (ca == X86_FC_NAN || cb == X86_FC_NAN || ca == X86_FC_UNSUPPORTED ||
        cb == X86_FC_UNSUPPORTED) {
        if (!quiet_compare || is_snan(a) || is_snan(b) || ca == X86_FC_UNSUPPORTED ||
            cb == X86_FC_UNSUPPORTED) {
            raise(env, X86_FE_INVALID);
        }
        return X86_CMP_UNORDERED;
    }
    if (ca == X86_FC_DENORMAL || cb == X86_FC_DENORMAL) {
        raise(env, X86_FE_DENORMAL);
    }
    if (ca == X86_FC_ZERO && cb == X86_FC_ZERO) {
        return X86_CMP_EQUAL;
    }
    xs = x86_f80_sign(a) && ca != X86_FC_ZERO;
    ys = x86_f80_sign(b) && cb != X86_FC_ZERO;
    if (xs != ys) {
        return xs ? X86_CMP_LESS : X86_CMP_GREATER;
    }
    if (ca == X86_FC_INFINITY || cb == X86_FC_INFINITY) {
        if (ca == cb) {
            return X86_CMP_EQUAL;
        }
        return (ca == X86_FC_INFINITY) != xs ? X86_CMP_GREATER : X86_CMP_LESS;
    }
    if (ca == X86_FC_ZERO || cb == X86_FC_ZERO) {
        return (ca == X86_FC_ZERO) != ys ? X86_CMP_LESS : X86_CMP_GREATER;
    }
    x = unpack(env, a);
    y = unpack(env, b);
    if (x.exp == y.exp && x.sig == y.sig) {
        return X86_CMP_EQUAL;
    }
    if ((x.exp > y.exp || (x.exp == y.exp && x.sig > y.sig)) != xs) {
        return X86_CMP_GREATER;
    }
    return X86_CMP_LESS;
}

X86F80 x86_f80_scale(X86FloatEnv *env, X86F80 a, X86F80 b)
{
    X86FloatClass ca, cb;
    X86F80 r;
    Num x;
    int64_t n;
    X86FloatEnv inner;
    if (special_nan(env, a, &b, &r)) {
        return r;
    }
    ca = x86_f80_class(a);
    cb = x86_f80_class(b);
    if (cb == X86_FC_INFINITY) {
        if (x86_f80_sign(b) ? ca == X86_FC_INFINITY : ca == X86_FC_ZERO) {
            return invalid(env);
        }
        return x86_f80_sign(b) ? x86_f80_zero(x86_f80_sign(a)) : infinity(x86_f80_sign(a));
    }
    if (ca == X86_FC_ZERO || ca == X86_FC_INFINITY) {
        return a;
    }
    inner = *env;
    inner.rounding = X86_ROUND_ZERO;
    n = cb == X86_FC_ZERO ? 0 : x86_f80_to_int(&inner, b, 64, true);
    if (inner.flags & X86_FE_INVALID) {
        n = x86_f80_sign(b) ? -100000 : 100000;   /* beyond any exponent */
    }
    n = n > 100000 ? 100000 : n < -100000 ? -100000 : n;
    x = unpack(env, a);
    return round_pack_p(env, x.sign, x.exp + (int32_t)n, x.sig, 0, 64);
}

void x86_f80_extract(X86FloatEnv *env, X86F80 a, X86F80 *exponent, X86F80 *significand)
{
    X86FloatClass ca = x86_f80_class(a);
    X86F80 r;
    Num x;
    if (special_nan(env, a, NULL, &r)) {
        *exponent = r;
        *significand = r;
        return;
    }
    if (ca == X86_FC_ZERO) {
        raise(env, X86_FE_ZERO_DIVIDE);
        *exponent = infinity(true);
        *significand = a;
        return;
    }
    if (ca == X86_FC_INFINITY) {
        *exponent = infinity(false);
        *significand = a;
        return;
    }
    x = unpack(env, a);
    *exponent = x86_f80_from_int(x.exp);
    *significand = x86_f80_make(x.sign, BIAS, x.sig);
}

/* ---- Partial remainder ------------------------------------------------------------- */

X86F80 x86_f80_rem(X86FloatEnv *env, X86F80 a, X86F80 b, bool ieee, bool *done,
                   unsigned *quotient)
{
    X86FloatClass ca, cb;
    X86F80 r;
    Num x, y;
    int32_t d;
    uint64_t rem, q = 0, carry;
    unsigned steps, i;
    *done = true;
    *quotient = 0;
    if (special_nan(env, a, &b, &r)) {
        return r;
    }
    ca = x86_f80_class(a);
    cb = x86_f80_class(b);
    if (ca == X86_FC_INFINITY || cb == X86_FC_ZERO) {
        return invalid(env);
    }
    if (ca == X86_FC_ZERO || cb == X86_FC_INFINITY) {
        if (ca == X86_FC_DENORMAL || cb == X86_FC_DENORMAL) {
            raise(env, X86_FE_DENORMAL);
        }
        return a;
    }
    x = unpack(env, a);
    y = unpack(env, b);
    d = x.exp - y.exp;
    if (d < 0) {
        /* |a| < |b|: FPREM keeps it; FPREM1 rounds the quotient to 1 when
         * |a| > |b| / 2 */
        if (ieee && d == -1 && x.sig > y.sig) {
            X86FloatEnv exact = *env;
            exact.precision = 64;
            *quotient = 1;
            r = x86_f80_sub(&exact, x86_f80_abs(b), x86_f80_abs(a));
            return x.sign ? r : x86_f80_neg(r);
        }
        return round_pack_p(env, x.sign, x.exp, x.sig, 0, 64);
    }
    /* the 387 reduces the exponent by at most 63 bits a time */
    steps = d >= 64 ? 32 + (unsigned)(d % 32) : (unsigned)d;
    *done = d < 64;
    rem = x.sig;
    carry = 0;
    if (rem >= y.sig) {
        rem -= y.sig;
        q = 1;
    }
    for (i = 0; i < steps; i++) {
        carry = rem >> 63;
        rem <<= 1;
        q <<= 1;
        if (carry || rem >= y.sig) {
            rem -= y.sig;
            q |= 1;
        }
    }
    if (*done && ieee) {
        /* round the quotient to nearest: compare 2 rem with the divisor */
        bool over = (rem >> 63) != 0 || (rem << 1) > y.sig;
        bool half = !(rem >> 63) && (rem << 1) == y.sig;
        if (over || (half && (q & 1))) {
            rem = y.sig - rem;
            q++;
            x.sign = !x.sign;
        }
    }
    if (*done) {
        *quotient = (unsigned)(q & 7);
    }
    if (rem == 0) {
        return x86_f80_zero(x.sign);
    }
    /* rem counts units of y's last bit, 2^(y.exp - 63), times 2^(d - steps) */
    return normalize_round(env, x.sign, y.exp + 64 + (*done ? 0 : d - (int32_t)steps), 0, rem,
                           64);
}

/* ---- Constants ------------------------------------------------------------------- */

/* 128-bit significands (value = (hi:lo) * 2^(exp - 127)). */
typedef struct Wide {
    bool     sign;
    int32_t  exp;
    uint64_t hi, lo;   /* normalized: bit 63 of hi; zero: both 0 */
} Wide;

static const Wide W_PI = { false, 1, 0xC90FDAA22168C234ull, 0xC4C6628B80DC1CD1ull };
static const Wide W_LN2 = { false, -1, 0xB17217F7D1CF79ABull, 0xC9E3B39803F2F6AFull };
static const Wide W_L2E = { false, 0, 0xB8AA3B295C17F0BBull, 0xBE87FED0691D3E88ull };
static const Wide W_L2T = { false, 1, 0xD49A784BCD1B8AFEull, 0x492BF6FF4DAFDB4Cull };
static const Wide W_LG2 = { false, -2, 0x9A209A84FBCFF798ull, 0x8F8959AC0B7C9178ull };

static X86F80 wide_round(X86FloatEnv *env, Wide w, unsigned precision)
{
    if (w.hi == 0 && w.lo == 0) {
        return x86_f80_zero(w.sign);
    }
    return round_pack_p(env, w.sign, w.exp, w.hi, w.lo, precision);
}

X86F80 x86_f80_constant(const X86FloatEnv *env, unsigned which)
{
    static const Wide *const TABLE[7] = { NULL, &W_L2T, &W_L2E, &W_PI, &W_LG2, &W_LN2, NULL };
    X86FloatEnv e = *env;
    if (which == 0) {
        return x86_f80_one();
    }
    if (which >= 6) {
        return x86_f80_zero(false);
    }
    e.masks = 0x3F;
    return wide_round(&e, *TABLE[which], 64);   /* rounded by RC; PC does not apply */
}

/* ---- Wide arithmetic ---------------------------------------------------------- */

static Wide w_zero(void)
{
    Wide w = { false, 0, 0, 0 };
    return w;
}

static bool w_is_zero(Wide a)
{
    return a.hi == 0 && a.lo == 0;
}

static Wide w_normalize(Wide w)
{
    unsigned shift;
    if (w_is_zero(w)) {
        return w;
    }
    shift = w.hi != 0 ? clz64(w.hi) : 64 + clz64(w.lo);
    shift_left128(&w.hi, &w.lo, shift);
    w.exp -= (int32_t)shift;
    return w;
}

static Wide w_from(X86FloatEnv *env, X86F80 a)
{
    Num x = unpack(env, a);
    Wide w;
    w.sign = x.sign;
    w.exp = x.exp;
    w.hi = x.sig;
    w.lo = 0;
    return w;
}

static Wide w_from_int(int64_t v)
{
    Wide w;
    uint64_t m = v < 0 ? 0 - (uint64_t)v : (uint64_t)v;
    w.sign = v < 0;
    w.exp = 63;
    w.hi = m;
    w.lo = 0;
    return w_normalize(w);
}

static Wide w_neg(Wide a)
{
    a.sign = !a.sign;
    return a;
}

static Wide w_add(Wide a, Wide b)
{
    Wide r;
    uint64_t bh, bl;
    if (w_is_zero(a)) {
        return b;
    }
    if (w_is_zero(b)) {
        return a;
    }
    if (a.exp < b.exp || (a.exp == b.exp && lt128(a.hi, a.lo, b.hi, b.lo))) {
        Wide t = a;
        a = b;
        b = t;
    }
    bh = b.hi;
    bl = b.lo;
    shift_right_sticky(&bh, &bl, (uint32_t)(a.exp - b.exp > 200 ? 200 : a.exp - b.exp));
    r = a;
    if (a.sign == b.sign) {
        add128(&r.hi, &r.lo, bh, bl);
        if (r.hi < a.hi) {
            r.lo = (r.lo >> 1) | (r.hi << 63);
            r.hi = (r.hi >> 1) | INT_BIT;
            r.exp++;
        }
        return r;
    }
    sub128(&r.hi, &r.lo, bh, bl);
    return w_normalize(r);
}

static Wide w_sub(Wide a, Wide b)
{
    return w_add(a, w_neg(b));
}

static Wide w_mul(Wide a, Wide b)
{
    Wide r;
    uint64_t hh_h, hh_l, hl_h, hl_l, lh_h, lh_l, ll_h, ll_l;
    uint64_t r0, r1, r2, r3, c;
    if (w_is_zero(a) || w_is_zero(b)) {
        return w_zero();
    }
    mul64(a.hi, b.hi, &hh_h, &hh_l);
    mul64(a.hi, b.lo, &hl_h, &hl_l);
    mul64(a.lo, b.hi, &lh_h, &lh_l);
    mul64(a.lo, b.lo, &ll_h, &ll_l);
    /* the 256-bit product r3 r2 r1 r0 */
    r0 = ll_l;
    r1 = ll_h;
    r2 = hh_l;
    r3 = hh_h;
    r1 += hl_l;
    c = r1 < hl_l;
    r1 += lh_l;
    c += r1 < lh_l;
    r2 += c;
    c = r2 < c;
    r2 += hl_h;
    c += r2 < hl_h;
    r2 += lh_h;
    c += r2 < lh_h;
    r3 += c;
    r.sign = a.sign != b.sign;
    r.exp = a.exp + b.exp + 1;
    r.hi = r3;
    r.lo = r2 | ((r1 | r0) != 0);
    if (!(r.hi & INT_BIT)) {
        shift_left128(&r.hi, &r.lo, 1);
        r.lo |= (r1 >> 63);
        r.exp--;
    }
    return r;
}

static Wide w_div(Wide a, Wide b)
{
    Wide r;
    uint64_t remh = a.hi, reml = a.lo, carry = 0, qh = 0, ql = 0;
    unsigned i;
    if (w_is_zero(a)) {
        return w_zero();
    }
    r.sign = a.sign != b.sign;
    r.exp = a.exp - b.exp;
    for (i = 0; i < 128; i++) {
        uint64_t bit = 0;
        if (carry || !lt128(remh, reml, b.hi, b.lo)) {
            sub128(&remh, &reml, b.hi, b.lo);
            bit = 1;
        }
        carry = remh >> 63;
        shift_left128(&remh, &reml, 1);
        qh = (qh << 1) | (ql >> 63);
        ql = (ql << 1) | bit;
    }
    r.hi = qh;
    r.lo = ql;
    return w_normalize(r);
}

static Wide w_scale(Wide a, int32_t n)
{
    if (!w_is_zero(a)) {
        a.exp += n;
    }
    return a;
}

static Wide w_sqrt(Wide a)
{
    /* a 64-bit root by the 80-bit square root, then a Newton step */
    X86FloatEnv env;
    X86F80 seed;
    Wide s, half;
    x86_float_env(&env, 0x037F);
    seed = x86_f80_sqrt(&env, round_pack_p(&env, false, a.exp, a.hi, a.lo, 64));
    s = w_from(&env, seed);
    half = w_add(s, w_div(a, s));
    return w_scale(half, -1);
}

/* ---- Series --------------------------------------------------------------------- */

/* expm1(y) for |y| < 1: y + y^2/2! + ... */
static Wide w_expm1(Wide y)
{
    Wide sum = y, term = y;
    int k;
    for (k = 2; k < 60 && !w_is_zero(term) && term.exp > sum.exp - 130; k++) {
        term = w_div(w_mul(term, y), w_from_int(k));
        sum = w_add(sum, term);
    }
    return sum;
}

/* atanh(u) for |u| < 1/2: u + u^3/3 + u^5/5 + ... */
static Wide w_atanh(Wide u)
{
    Wide sum = u, power = u, u2 = w_mul(u, u);
    int k;
    for (k = 3; k < 300; k += 2) {
        Wide term;
        power = w_mul(power, u2);
        term = w_div(power, w_from_int(k));
        if (w_is_zero(term) || term.exp < sum.exp - 130) {
            break;
        }
        sum = w_add(sum, term);
    }
    return sum;
}

/* atan(u) for |u| <= 1/4: u - u^3/3 + u^5/5 - ... */
static Wide w_atan_small(Wide u)
{
    Wide sum = u, power = u, u2 = w_mul(u, u);
    int k;
    for (k = 3; k < 300; k += 2) {
        Wide term;
        power = w_neg(w_mul(power, u2));
        term = w_div(power, w_from_int(k));
        if (w_is_zero(term) || term.exp < sum.exp - 130) {
            break;
        }
        sum = w_add(sum, term);
    }
    return sum;
}

/* atan(u) for 0 <= u <= 1: halved twice, atan(u) = 2 atan(u / (1 + sqrt(1 + u^2))). */
static Wide w_atan_unit(Wide u)
{
    Wide one = w_from_int(1);
    int i;
    for (i = 0; i < 2 && !w_is_zero(u); i++) {
        u = w_div(u, w_add(one, w_sqrt(w_add(one, w_mul(u, u)))));
    }
    return w_scale(w_atan_small(u), 2);
}

/* sin and cos of |r| <= pi/4 by their series. */
static void w_sincos_small(Wide r, Wide *s, Wide *c)
{
    Wide r2 = w_mul(r, r), term = r, cterm = w_from_int(1);
    int k;
    *s = r;
    *c = cterm;
    for (k = 1; k < 40; k++) {
        term = w_neg(w_div(w_mul(term, r2), w_from_int((2 * k) * (2 * k + 1))));
        cterm = w_neg(w_div(w_mul(cterm, r2), w_from_int((2 * k - 1) * (2 * k))));
        *s = w_add(*s, term);
        *c = w_add(*c, cterm);
        if ((w_is_zero(term) || term.exp < -140) && (w_is_zero(cterm) || cterm.exp < -140)) {
            break;
        }
    }
}

/* ---- Transcendentals ---------------------------------------------------------- */

static bool operand_ok(X86FloatEnv *env, X86F80 a, X86F80 *out)
{
    return !special_nan(env, a, NULL, out);
}

X86F80 x86_f80_2xm1(X86FloatEnv *env, X86F80 a)
{
    X86FloatClass ca = x86_f80_class(a);
    X86F80 r;
    if (!operand_ok(env, a, &r)) {
        return r;
    }
    if (ca == X86_FC_ZERO) {
        return a;
    }
    if (ca == X86_FC_INFINITY) {
        return x86_f80_sign(a) ? x86_f80_neg(x86_f80_one()) : a;
    }
    return wide_round(env, w_expm1(w_mul(w_from(env, a), W_LN2)), env->precision);
}

/* log2(x) for x > 0 finite. */
static Wide w_log2(X86FloatEnv *env, X86F80 x)
{
    Wide m = w_from(env, x), one = w_from_int(1);
    int32_t e = m.exp;
    m.exp = 0;   /* m in [1, 2) */
    if (m.hi > 0xB504F333F9DE6484ull) {   /* above sqrt(2): m / 2 */
        m.exp = -1;
        e++;
    }
    return w_add(w_from_int(e),
                 w_mul(w_scale(w_atanh(w_div(w_sub(m, one), w_add(m, one))), 1), W_L2E));
}

X86F80 x86_f80_yl2x(X86FloatEnv *env, X86F80 y, X86F80 x)
{
    X86FloatClass cx, cy;
    X86F80 r;
    if (special_nan(env, x, &y, &r)) {
        return r;
    }
    cx = x86_f80_class(x);
    cy = x86_f80_class(y);
    if (x86_f80_sign(x) && cx != X86_FC_ZERO) {
        return invalid(env);
    }
    if (cx == X86_FC_ZERO) {
        if (cy == X86_FC_ZERO) {
            return invalid(env);
        }
        raise(env, X86_FE_ZERO_DIVIDE);
        return infinity(!x86_f80_sign(y));
    }
    if (cx == X86_FC_INFINITY) {
        if (cy == X86_FC_ZERO) {
            return invalid(env);
        }
        return infinity(x86_f80_sign(y));
    }
    if (cy == X86_FC_INFINITY) {
        Wide l = w_log2(env, x);
        if (w_is_zero(l)) {
            return invalid(env);
        }
        return infinity(x86_f80_sign(y) != l.sign);
    }
    if (cy == X86_FC_ZERO) {
        Wide l = w_log2(env, x);
        return x86_f80_zero(x86_f80_sign(y) != (l.sign && !w_is_zero(l)));
    }
    return wide_round(env, w_mul(w_from(env, y), w_log2(env, x)), env->precision);
}

X86F80 x86_f80_yl2xp1(X86FloatEnv *env, X86F80 y, X86F80 x)
{
    X86FloatClass cx, cy;
    X86F80 r;
    Wide wx, l;
    if (special_nan(env, x, &y, &r)) {
        return r;
    }
    cx = x86_f80_class(x);
    cy = x86_f80_class(y);
    if (cx == X86_FC_INFINITY || cy == X86_FC_INFINITY) {
        return invalid(env);   /* outside FYL2XP1's domain */
    }
    if (cx == X86_FC_ZERO || cy == X86_FC_ZERO) {
        if (cx == X86_FC_DENORMAL || cy == X86_FC_DENORMAL) {
            raise(env, X86_FE_DENORMAL);
        }
        return x86_f80_zero(x86_f80_sign(x) != x86_f80_sign(y));
    }
    wx = w_from(env, x);
    /* log2(1 + x) = 2 atanh(x / (2 + x)) * log2(e) */
    l = w_mul(w_scale(w_atanh(w_div(wx, w_add(w_from_int(2), wx))), 1), W_L2E);
    return wide_round(env, w_mul(w_from(env, y), l), env->precision);
}

X86F80 x86_f80_atan2(X86FloatEnv *env, X86F80 y, X86F80 x)
{
    X86FloatClass cx, cy;
    X86F80 r;
    Wide wy, wx, ratio, angle, half_pi = w_scale(W_PI, -1);
    bool swap;
    if (special_nan(env, y, &x, &r)) {
        return r;
    }
    cx = x86_f80_class(x);
    cy = x86_f80_class(y);
    if (cy == X86_FC_ZERO || cx == X86_FC_INFINITY || cy == X86_FC_INFINITY ||
        cx == X86_FC_ZERO) {
        /* the edges of the plane, by the signs (as atan2) */
        Wide a;
        if (cy == X86_FC_INFINITY && cx == X86_FC_INFINITY) {
            a = w_scale(W_PI, x86_f80_sign(x) ? 0 : -2);
            if (x86_f80_sign(x)) {
                a = w_sub(W_PI, w_scale(W_PI, -2));   /* 3pi/4 */
            }
        } else if (cy == X86_FC_INFINITY || cx == X86_FC_ZERO) {
            a = half_pi;
            if (cy == X86_FC_ZERO) {
                a = x86_f80_sign(x) ? W_PI : w_zero();
            }
        } else if (cx == X86_FC_INFINITY) {
            a = x86_f80_sign(x) ? W_PI : w_zero();
        } else {
            a = x86_f80_sign(x) ? W_PI : w_zero();
        }
        if (x86_f80_sign(y)) {
            a = w_neg(a);
        }
        if (w_is_zero(a)) {
            return x86_f80_zero(x86_f80_sign(y));
        }
        return wide_round(env, a, env->precision);
    }
    wy = w_from(env, y);
    wx = w_from(env, x);
    wy.sign = false;
    wx.sign = false;
    swap = wy.exp > wx.exp || (wy.exp == wx.exp && !lt128(wy.hi, wy.lo, wx.hi, wx.lo));
    ratio = swap ? w_div(wx, wy) : w_div(wy, wx);
    angle = w_atan_unit(ratio);
    if (swap) {
        angle = w_sub(half_pi, angle);
    }
    if (x86_f80_sign(x)) {
        angle = w_sub(W_PI, angle);
    }
    angle.sign = x86_f80_sign(y);
    return wide_round(env, angle, env->precision);
}

/* r = a - k pi/2 with |r| <= pi/4; k's low two bits in *quadrant. */
static Wide reduce(X86FloatEnv *env, X86F80 a, unsigned *quadrant)
{
    Wide w = w_from(env, a), half_pi = w_scale(W_PI, -1), q, r;
    X86FloatEnv inner;
    X86F80 k;
    int64_t n;
    *quadrant = 0;
    if (w.exp < -1) {
        return w;   /* already small */
    }
    q = w_div(w, half_pi);
    x86_float_env(&inner, 0x037F);
    k = x86_f80_round_int(&inner, wide_round(&inner, q, 64));
    n = x86_f80_to_int(&inner, k, 64, false);
    r = w_sub(w, w_mul(w_from(&inner, k), half_pi));
    *quadrant = (unsigned)(n & 3);
    return r;
}

static bool in_range(X86F80 a)
{
    return exponent_of(a) < BIAS + 63;
}

bool x86_f80_sincos(X86FloatEnv *env, X86F80 a, X86F80 *sine, X86F80 *cosine)
{
    X86FloatClass ca = x86_f80_class(a);
    X86F80 r;
    Wide red, s, c;
    unsigned quadrant;
    if (!operand_ok(env, a, &r)) {
        *sine = r;
        *cosine = r;
        return true;
    }
    if (ca == X86_FC_INFINITY) {
        *sine = invalid(env);
        *cosine = *sine;
        return true;
    }
    if (!in_range(a)) {
        return false;
    }
    if (ca == X86_FC_ZERO) {
        *sine = a;
        *cosine = x86_f80_one();
        return true;
    }
    red = reduce(env, a, &quadrant);
    w_sincos_small(red, &s, &c);
    switch (quadrant) {
    case 1: { Wide t = s; s = c; c = w_neg(t); break; }
    case 2: s = w_neg(s); c = w_neg(c); break;
    case 3: { Wide t = s; s = w_neg(c); c = t; break; }
    default: break;
    }
    *sine = wide_round(env, s, env->precision);
    *cosine = wide_round(env, c, env->precision);
    return true;
}

bool x86_f80_tan(X86FloatEnv *env, X86F80 a, X86F80 *tangent)
{
    X86FloatClass ca = x86_f80_class(a);
    X86F80 r;
    Wide red, s, c;
    unsigned quadrant;
    if (!operand_ok(env, a, &r)) {
        *tangent = r;
        return true;
    }
    if (ca == X86_FC_INFINITY) {
        *tangent = invalid(env);
        return true;
    }
    if (!in_range(a)) {
        return false;
    }
    if (ca == X86_FC_ZERO) {
        *tangent = a;
        return true;
    }
    red = reduce(env, a, &quadrant);
    w_sincos_small(red, &s, &c);
    *tangent = wide_round(env, (quadrant & 1) ? w_neg(w_div(c, s)) : w_div(s, c), env->precision);
    return true;
}
