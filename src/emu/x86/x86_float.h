/*
 * emu/x86/x86_float.h - The 387's arithmetic: 80-bit extended precision
 * computed in software (D-015), never through the host's floating point.
 *
 * Values are the 387's registers as they are stored: a 64-bit significand
 * with its integer bit, a 15-bit exponent and a sign. Every operation
 * takes an environment with the control word's rounding, precision and
 * exception masks, and adds to it the exceptions it raises and C1 (the
 * result was rounded up). Masked exceptions give the 387's default
 * results (the indefinite QNaN, infinities, denormals); unmasked overflow
 * and underflow give the result scaled by 2^-24576 or 2^24576, as the 387
 * does for its handler; for the other unmasked exceptions the caller keeps
 * the destination (x86_fpu.c). Operands the 387 does not support
 * (unnormals, pseudo-NaNs, pseudo-infinities) are invalid.
 *
 * Transcendental functions are computed with 128-bit significands and
 * rounded once, within an ulp of the exact result (the 387's own are
 * within one too).
 *
 * Thread-safety: pure functions.
 */
#ifndef EMU_X86_X86_FLOAT_H
#define EMU_X86_X86_FLOAT_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct X86F80 {
    uint64_t sig;   /* with the integer bit (63) */
    uint16_t se;    /* sign (15) and biased exponent (14-0) */
} X86F80;

/* Exceptions, as the status and control words number them. */
enum {
    X86_FE_INVALID = 0x01, X86_FE_DENORMAL = 0x02, X86_FE_ZERO_DIVIDE = 0x04,
    X86_FE_OVERFLOW = 0x08, X86_FE_UNDERFLOW = 0x10, X86_FE_PRECISION = 0x20
};

enum { X86_ROUND_NEAREST, X86_ROUND_DOWN, X86_ROUND_UP, X86_ROUND_ZERO };

typedef struct X86FloatEnv {
    uint8_t rounding;     /* X86_ROUND_* */
    uint8_t precision;    /* significand bits: 24, 53 or 64 */
    uint8_t masks;        /* X86_FE_* masked */
    uint8_t flags;        /* X86_FE_* raised */
    bool    rounded_up;   /* C1 */
} X86FloatEnv;

/* The environment of a control word. */
void x86_float_env(X86FloatEnv *env, uint16_t control);

/* Kinds of values (FXAM, the tag word). */
typedef enum X86FloatClass {
    X86_FC_UNSUPPORTED, X86_FC_NAN, X86_FC_NORMAL, X86_FC_INFINITY, X86_FC_ZERO,
    X86_FC_DENORMAL
} X86FloatClass;

X86FloatClass x86_f80_class(X86F80 a);

CORE_INLINE bool x86_f80_sign(X86F80 a)
{
    return (a.se & 0x8000u) != 0;
}

X86F80 x86_f80_make(bool sign, unsigned exponent, uint64_t sig);
X86F80 x86_f80_indefinite(void);   /* the default NaN */
X86F80 x86_f80_zero(bool sign);
X86F80 x86_f80_one(void);

/* Arithmetic. FPREM (`ieee` false) and FPREM1: a partial remainder; *done
 * false when it must be run again (C2), *quotient the low three bits. */
X86F80 x86_f80_add(X86FloatEnv *env, X86F80 a, X86F80 b);
X86F80 x86_f80_sub(X86FloatEnv *env, X86F80 a, X86F80 b);
X86F80 x86_f80_mul(X86FloatEnv *env, X86F80 a, X86F80 b);
X86F80 x86_f80_div(X86FloatEnv *env, X86F80 a, X86F80 b);
X86F80 x86_f80_sqrt(X86FloatEnv *env, X86F80 a);
X86F80 x86_f80_rem(X86FloatEnv *env, X86F80 a, X86F80 b, bool ieee, bool *done,
                   unsigned *quotient);
X86F80 x86_f80_round_int(X86FloatEnv *env, X86F80 a);
X86F80 x86_f80_scale(X86FloatEnv *env, X86F80 a, X86F80 b);
/* FXTRACT: the exponent as a value, and the significand with exponent 0. */
void   x86_f80_extract(X86FloatEnv *env, X86F80 a, X86F80 *exponent, X86F80 *significand);
X86F80 x86_f80_abs(X86F80 a);
X86F80 x86_f80_neg(X86F80 a);

/* Comparison: X86_CMP_* (unordered with a NaN). `quiet`: QNaNs do not
 * raise invalid (FUCOM); any NaN does for FCOM. */
enum { X86_CMP_LESS, X86_CMP_EQUAL, X86_CMP_GREATER, X86_CMP_UNORDERED };
unsigned x86_f80_compare(X86FloatEnv *env, X86F80 a, X86F80 b, bool quiet);

/* Conversions. Integers of `bits` (16, 32, 64): too large or a NaN is
 * invalid and gives the integer indefinite (the most negative). Single
 * and double: rounded to their precision and range. Packed BCD: 18 digits
 * and a sign byte, 10 bytes. */
X86F80   x86_f80_from_int(int64_t v);
int64_t  x86_f80_to_int(X86FloatEnv *env, X86F80 a, unsigned bits, bool truncate);
X86F80   x86_f80_from_f32(X86FloatEnv *env, uint32_t v);
X86F80   x86_f80_from_f64(X86FloatEnv *env, uint64_t v);
uint32_t x86_f80_to_f32(X86FloatEnv *env, X86F80 a);
uint64_t x86_f80_to_f64(X86FloatEnv *env, X86F80 a);
X86F80   x86_f80_from_bcd(const uint8_t bcd[10]);
bool     x86_f80_to_bcd(X86FloatEnv *env, X86F80 a, uint8_t bcd[10]);

/* Constants of FLD1, FLDL2T, FLDL2E, FLDPI, FLDLG2, FLDLN2, FLDZ (`which`
 * 0-6, as their opcodes D9 E8-EE), rounded by the environment. */
X86F80 x86_f80_constant(const X86FloatEnv *env, unsigned which);

/* Transcendentals. sin, cos, sincos and tan: false (C2) when |a| >= 2^63
 * (the operand stays). */
X86F80 x86_f80_2xm1(X86FloatEnv *env, X86F80 a);
X86F80 x86_f80_yl2x(X86FloatEnv *env, X86F80 y, X86F80 x);
X86F80 x86_f80_yl2xp1(X86FloatEnv *env, X86F80 y, X86F80 x);
X86F80 x86_f80_atan2(X86FloatEnv *env, X86F80 y, X86F80 x);
bool   x86_f80_sincos(X86FloatEnv *env, X86F80 a, X86F80 *sine, X86F80 *cosine);
bool   x86_f80_tan(X86FloatEnv *env, X86F80 a, X86F80 *tangent);

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_FLOAT_H */
