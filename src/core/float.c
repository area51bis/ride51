/*
 * core/float.c - Floating-point values as decimal text and back (see
 * float.h).
 */
#include "core/float.h"

#include "core/assert.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- The formats ---------------------------------------------------------------------- */

/* How a format lays its parts out. */
typedef enum Layout {
    LAYOUT_IEEE,   /* the fraction, the exponent, the sign at the top; denormals, inf, NaN */
    LAYOUT_X87,    /* the 387's: the mantissa with its leading bit, then sign and exponent */
    LAYOUT_Z88     /* z88dk's: the fraction with the sign in its top bit, then the
                    * exponent byte; exponent 0 is zero; no denormals, inf or NaN */
} Layout;

typedef struct Format {
    unsigned bytes;
    int      precision;   /* mantissa bits, the leading one included */
    int      exp_bits;
    int      bias;        /* of the leading bit's exponent */
    Layout   layout;
} Format;

static const Format FORMATS[4] = {
    { 4, 24, 8, 127, LAYOUT_IEEE },
    { 8, 53, 11, 1023, LAYOUT_IEEE },
    { 10, 64, 15, 16383, LAYOUT_X87 },
    { 6, 40, 8, 129, LAYOUT_Z88 },   /* 0.1m * 2^(e-128) is 1.m * 2^(e-129) */
};

unsigned core_float_size(CoreFloatKind kind)
{
    return FORMATS[kind].bytes;
}

enum { CLASS_ZERO, CLASS_FINITE, CLASS_INF, CLASS_NAN };

/* A value: m * 2^e (finite), with its sign. */
typedef struct Num {
    int      cls;
    bool     negative;
    uint64_t m;
    int32_t  e;
} Num;

static uint64_t load(const uint8_t *b, unsigned n)
{
    uint64_t v = 0;
    while (n-- > 0) {
        v = v << 8 | b[n];
    }
    return v;
}

static void store(uint8_t *b, unsigned n, uint64_t v)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        b[i] = (uint8_t)(v >> (8 * i));
    }
}

static int32_t min_exponent(const Format *f)   /* of the last bit of the smallest normal */
{
    return 1 - f->bias - (f->precision - 1);
}

static Num unpack(const Format *f, const uint8_t *bytes)
{
    Num n;
    uint64_t frac;
    unsigned field, max = (1u << f->exp_bits) - 1u;
    memset(&n, 0, sizeof(n));
    if (f->layout == LAYOUT_Z88) {
        uint64_t bits = load(bytes, 5);
        field = bytes[5];
        n.negative = (bits >> 39) != 0;
        n.cls = field == 0 ? CLASS_ZERO : CLASS_FINITE;
        n.m = (bits & ((((uint64_t)1) << 39) - 1u)) | (uint64_t)1 << 39;
        n.e = (int32_t)field - f->bias - (f->precision - 1);
        return n;
    }
    if (f->layout == LAYOUT_X87) {
        unsigned se = (unsigned)load(bytes + 8, 2);
        frac = load(bytes, 8);
        n.negative = (se >> 15) != 0;
        field = se & 0x7FFFu;
    } else {
        uint64_t bits = load(bytes, f->bytes);
        unsigned total = f->bytes * 8u;
        frac = bits & (((uint64_t)1 << (f->precision - 1)) - 1u);
        n.negative = (bits >> (total - 1)) != 0;
        field = (unsigned)(bits >> (f->precision - 1)) & max;
    }
    if (field == max) {
        uint64_t rest = f->layout == LAYOUT_X87 ? frac << 1 : frac;
        n.cls = rest == 0 ? CLASS_INF : CLASS_NAN;
    } else if (field == 0 && frac == 0) {
        n.cls = CLASS_ZERO;
    } else {
        n.cls = CLASS_FINITE;
        n.m = frac;
        if (field == 0) {
            n.e = min_exponent(f);   /* a denormal */
        } else {
            if (f->layout != LAYOUT_X87) {
                n.m |= (uint64_t)1 << (f->precision - 1);
            }
            n.e = (int32_t)field - f->bias - (f->precision - 1);
        }
    }
    return n;
}

static void pack(const Format *f, bool negative, unsigned field, uint64_t m, uint8_t *out)
{
    if (f->layout == LAYOUT_Z88) {
        store(out, 5, (m & ((((uint64_t)1) << 39) - 1u)) | (uint64_t)(negative ? 1 : 0) << 39);
        out[5] = (uint8_t)field;
        return;
    }
    if (f->layout == LAYOUT_X87) {
        store(out, 8, m);
        store(out + 8, 2, (negative ? 0x8000u : 0) | field);
    } else {
        uint64_t bits = (m & (((uint64_t)1 << (f->precision - 1)) - 1u)) |
                        (uint64_t)field << (f->precision - 1) |
                        (uint64_t)(negative ? 1 : 0) << (f->bytes * 8u - 1u);
        store(out, f->bytes, bits);
    }
}

static void pack_special(const Format *f, bool negative, int cls, uint8_t *out)
{
    unsigned max = (1u << f->exp_bits) - 1u;
    uint64_t top = (uint64_t)1 << (f->precision - 1);
    bool x87 = f->layout == LAYOUT_X87;
    if (f->layout == LAYOUT_Z88 && cls == CLASS_INF) {   /* none: the largest */
        pack(f, negative, max, ~(uint64_t)0, out);
        return;
    }
    switch (cls) {
    case CLASS_ZERO: pack(f, negative, 0, 0, out); break;
    case CLASS_INF:  pack(f, negative, max, x87 ? top : 0, out); break;
    default:         pack(f, false, max, x87 ? top | top >> 1 : top >> 1, out);
    }
}

/* ---- Big integers ------------------------------------------------------------------- */

#define BIG_LIMBS 1400   /* 44800 bits: every value of the formats, exactly */

typedef struct Big {
    int      n;   /* limbs used (no zero limb at the top) */
    uint32_t d[BIG_LIMBS];
} Big;

static void big_trim(Big *a)
{
    while (a->n > 0 && a->d[a->n - 1] == 0) {
        a->n--;
    }
}

static void big_set(Big *a, uint64_t v)
{
    a->d[0] = (uint32_t)v;
    a->d[1] = (uint32_t)(v >> 32);
    a->n = 2;
    big_trim(a);
}

static int big_bits(const Big *a)
{
    int bits;
    uint32_t top;
    if (a->n == 0) {
        return 0;
    }
    bits = (a->n - 1) * 32;
    for (top = a->d[a->n - 1]; top != 0; top >>= 1) {
        bits++;
    }
    return bits;
}

static void big_shl(Big *a, int bits)
{
    int limbs = bits / 32, shift = bits % 32, i;
    if (a->n == 0 || bits <= 0) {
        return;
    }
    CORE_VERIFY(a->n + limbs + 1 <= BIG_LIMBS);
    a->d[a->n + limbs] = 0;
    for (i = a->n - 1; i >= 0; i--) {
        uint64_t v = (uint64_t)a->d[i] << shift;
        a->d[i + limbs + 1] |= (uint32_t)(v >> 32);
        a->d[i + limbs] = (uint32_t)v;
    }
    for (i = 0; i < limbs; i++) {
        a->d[i] = 0;
    }
    a->n += limbs + 1;
    big_trim(a);
}

static void big_mul_small(Big *a, uint32_t k)
{
    uint64_t carry = 0;
    int i;
    for (i = 0; i < a->n; i++) {
        uint64_t v = (uint64_t)a->d[i] * k + carry;
        a->d[i] = (uint32_t)v;
        carry = v >> 32;
    }
    if (carry != 0) {
        CORE_VERIFY(a->n < BIG_LIMBS);
        a->d[a->n++] = (uint32_t)carry;
    }
}

static void big_add_small(Big *a, uint32_t k)
{
    uint64_t carry = k;
    int i;
    for (i = 0; i < a->n && carry != 0; i++) {
        uint64_t v = (uint64_t)a->d[i] + carry;
        a->d[i] = (uint32_t)v;
        carry = v >> 32;
    }
    if (carry != 0) {
        CORE_VERIFY(a->n < BIG_LIMBS);
        a->d[a->n++] = (uint32_t)carry;
    }
}

/* a *= 10^k (k >= 0) */
static void big_mul_pow10(Big *a, int k)
{
    for (; k >= 9; k -= 9) {
        big_mul_small(a, 1000000000u);
    }
    for (; k > 0; k--) {
        big_mul_small(a, 10u);
    }
}

static void big_copy(Big *to, const Big *from)
{
    to->n = from->n;
    memcpy(to->d, from->d, (size_t)from->n * sizeof(uint32_t));
}

static int big_cmp(const Big *a, const Big *b)
{
    int i;
    if (a->n != b->n) {
        return a->n < b->n ? -1 : 1;
    }
    for (i = a->n - 1; i >= 0; i--) {
        if (a->d[i] != b->d[i]) {
            return a->d[i] < b->d[i] ? -1 : 1;
        }
    }
    return 0;
}

static void big_add(Big *a, const Big *b)   /* a += b */
{
    uint64_t carry = 0;
    int i, n = a->n > b->n ? a->n : b->n;
    CORE_VERIFY(n < BIG_LIMBS);
    for (i = a->n; i < n; i++) {
        a->d[i] = 0;
    }
    for (i = 0; i < n; i++) {
        uint64_t v = (uint64_t)a->d[i] + (i < b->n ? b->d[i] : 0) + carry;
        a->d[i] = (uint32_t)v;
        carry = v >> 32;
    }
    a->n = n;
    if (carry != 0) {
        a->d[a->n++] = (uint32_t)carry;
    }
}

static void big_sub(Big *a, const Big *b)   /* a -= b, a >= b */
{
    int64_t borrow = 0;
    int i;
    for (i = 0; i < a->n; i++) {
        int64_t v = (int64_t)a->d[i] - (i < b->n ? b->d[i] : 0) - borrow;
        borrow = v < 0;
        a->d[i] = (uint32_t)(v + (borrow ? ((int64_t)1 << 32) : 0));
    }
    big_trim(a);
}

/* Bits [from, from + count) of `a` (count <= 64). */
static uint64_t big_bits_at(const Big *a, int from, int count)
{
    uint64_t v = 0;
    int i;
    for (i = count - 1; i >= 0; i--) {
        int bit = from + i, limb = bit / 32;
        v = v << 1 | (limb < a->n && bit >= 0 ? (a->d[limb] >> (bit % 32)) & 1u : 0);
    }
    return v;
}

/* Whether a bit below `bit` is set. */
static bool big_any_below(const Big *a, int bit)
{
    int i;
    for (i = 0; i < bit / 32 && i < a->n; i++) {
        if (a->d[i] != 0) {
            return true;
        }
    }
    return bit % 32 != 0 && bit / 32 < a->n &&
           (a->d[bit / 32] & ((1u << (bit % 32)) - 1u)) != 0;
}

/* q = a / b, a = a % b (b > 0), by bits: the quotients here have a few hundred bits. */
static void big_divmod(Big *a, const Big *b, Big *q)
{
    Big t;
    int i;
    q->n = 0;
    for (i = big_bits(a) - big_bits(b); i >= 0; i--) {
        big_copy(&t, b);
        big_shl(&t, i);
        if (big_cmp(a, &t) >= 0) {
            big_sub(a, &t);
            while (q->n <= i / 32) {
                q->d[q->n++] = 0;
            }
            q->d[i / 32] |= 1u << (i % 32);
        }
    }
    big_trim(q);
}

/* ---- Rounding to a format ------------------------------------------------------------ */

/* m * 2^e, plus something below its last bit when `sticky`, rounded once to `f`. */
static void round_pack(const Format *f, bool negative, const Big *m, int32_t e, bool sticky,
                       uint8_t *out)
{
    int      p = f->precision, length = big_bits(m);
    int32_t  top, biased, lsb, drop;
    unsigned max = (1u << f->exp_bits) - 1u, field;
    uint64_t mant;
    if (length == 0) {
        pack_special(f, negative, CLASS_ZERO, out);
        return;
    }
    top = length - 1 + e;
    biased = top + f->bias;
    if (f->layout == LAYOUT_Z88 && biased < 1) {   /* no denormals: zero */
        pack_special(f, negative, CLASS_ZERO, out);
        return;
    }
    lsb = biased >= 1 ? top - (p - 1) : min_exponent(f);
    drop = lsb - e;
    if (drop <= 0) {
        mant = big_bits_at(m, 0, length) << -drop;
    } else {
        bool half = big_bits_at(m, drop - 1, 1) != 0;
        bool rest = sticky || big_any_below(m, drop - 1);
        mant = length > drop ? big_bits_at(m, drop, length - drop) : 0;
        if (half && (rest || (mant & 1u))) {
            mant++;
            if (p == 64 ? mant == 0 : mant >> p != 0) {   /* a bit more: the next binade */
                mant = (uint64_t)1 << (p - 1);
                biased++;
            }
        }
    }
    field = biased >= 1 ? (unsigned)biased : (unsigned)(mant >> (p - 1) & 1u);
    if (biased >= (int32_t)max + (f->layout == LAYOUT_Z88 ? 1 : 0)) {   /* z88dk's: 255 too */
        pack_special(f, negative, CLASS_INF, out);
        return;
    }
    if (mant == 0) {
        pack_special(f, negative, CLASS_ZERO, out);
        return;
    }
    pack(f, negative, field, mant, out);
}

/* ---- Text to a value ------------------------------------------------------------------ */

enum { MAX_DIGITS = 800, MAX_DECIMAL_EXPONENT = 5000 };

static bool word(const char *p, size_t n, const char *w)
{
    size_t i;
    if (n != strlen(w)) {
        return false;
    }
    for (i = 0; i < n; i++) {
        if ((p[i] | 0x20) != w[i]) {
            return false;
        }
    }
    return true;
}

bool core_float_parse(CoreFloatKind kind, const char *text, size_t length, uint8_t *out)
{
    const Format *f = &FORMATS[kind];
    const char   *p = text, *end = text + length;
    bool          negative = false, any = false, point = false, truncated = false;
    char          digits[MAX_DIGITS];
    int           count = 0;
    long          exponent = 0;   /* of the last digit kept */
    Big           d;
    if (p < end && (*p == '+' || *p == '-')) {
        negative = *p++ == '-';
    }
    if (word(p, (size_t)(end - p), "inf") || word(p, (size_t)(end - p), "infinity")) {
        pack_special(f, negative, CLASS_INF, out);
        return f->layout != LAYOUT_Z88;
    }
    if (word(p, (size_t)(end - p), "nan")) {
        pack_special(f, negative, CLASS_NAN, out);
        return f->layout != LAYOUT_Z88;
    }
    for (; p < end; p++) {
        if (*p == '.' && !point) {
            point = true;
        } else if (*p >= '0' && *p <= '9') {
            any = true;
            if (count == 0 && *p == '0') {
                exponent -= point ? 1 : 0;   /* a leading zero */
            } else if (count < MAX_DIGITS) {
                digits[count++] = (char)(*p - '0');
                exponent -= point ? 1 : 0;
            } else {
                truncated = truncated || *p != '0';
                exponent += point ? 0 : 1;
            }
        } else {
            break;
        }
    }
    if (!any) {
        return false;
    }
    if (p < end && (*p | 0x20) == 'e') {
        bool minus = false;
        long e = 0;
        p++;
        if (p < end && (*p == '+' || *p == '-')) {
            minus = *p++ == '-';
        }
        if (p == end) {
            return false;
        }
        for (; p < end && *p >= '0' && *p <= '9'; p++) {
            e = e < 100000 ? e * 10 + (*p - '0') : e;
        }
        exponent += minus ? -e : e;
    }
    if (p != end) {
        return false;
    }
    if (count == 0) {
        pack_special(f, negative, CLASS_ZERO, out);
        return true;
    }
    if (exponent + count > MAX_DECIMAL_EXPONENT) {   /* far above the largest */
        pack_special(f, negative, CLASS_INF, out);
        return true;
    }
    if (exponent + count < -MAX_DECIMAL_EXPONENT) {   /* far below the smallest */
        pack_special(f, negative, CLASS_ZERO, out);
        return true;
    }
    d.n = 0;
    for (int i = 0; i < count; i++) {
        big_mul_small(&d, 10u);
        big_add_small(&d, (uint32_t)digits[i]);
    }
    if (exponent >= 0) {
        big_mul_pow10(&d, (int)exponent);
        round_pack(f, negative, &d, 0, truncated, out);
    } else {
        Big den, q;
        int shift;
        big_set(&den, 1);
        big_mul_pow10(&den, (int)-exponent);
        shift = f->precision + 4 + big_bits(&den) - big_bits(&d);   /* a quotient of p + 4 bits */
        shift = shift > 0 ? shift : 0;
        big_shl(&d, shift);
        big_divmod(&d, &den, &q);
        round_pack(f, negative, &q, -shift, truncated || d.n != 0, out);
    }
    return true;
}

/* ---- A value to text ------------------------------------------------------------------ */

/* Dragon4, free format: the fewest digits that read back as the value (Steele & White,
 * Burger & Dybvig's boundaries). The digits and k, the value being 0.d1d2... * 10^k. */
static int shortest_digits(const Format *f, const Num *v, char *digits, int *k_out)
{
    Big r, s, mp, mm, t;
    uint64_t lowest = (uint64_t)1 << (f->precision - 1);
    bool even = (v->m & 1u) == 0;
    bool asymmetric = v->m == lowest && v->e > min_exponent(f);   /* a smaller gap below */
    int length = 0, k;
    big_set(&r, v->m);
    if (v->e >= 0) {
        big_set(&mp, 1);
        big_shl(&mp, v->e);
        big_copy(&mm, &mp);
        big_shl(&r, v->e + (asymmetric ? 2 : 1));
        big_set(&s, asymmetric ? 4 : 2);
        if (asymmetric) {
            big_shl(&mp, 1);
        }
    } else {
        big_shl(&r, asymmetric ? 2 : 1);
        big_set(&s, 1);
        big_shl(&s, -v->e + (asymmetric ? 2 : 1));
        big_set(&mp, asymmetric ? 2 : 1);
        big_set(&mm, 1);
    }
    /* k: an estimate of ceil(log10(v)) from its top bit, never too high */
    {
        int b;
        for (b = 63; b > 0 && !(v->m >> b & 1u); b--) {
        }
        k = (int)ceil(((double)b + (double)v->e) * 0.30102999566398119521 - 0.69);
    }
    if (k >= 0) {
        big_mul_pow10(&s, k);
    } else {
        big_mul_pow10(&r, -k);
        big_mul_pow10(&mp, -k);
        big_mul_pow10(&mm, -k);
    }
    for (;;) {   /* while the value's upper boundary reaches 10^k: k is higher */
        big_copy(&t, &r);
        big_add(&t, &mp);
        if (even ? big_cmp(&t, &s) < 0 : big_cmp(&t, &s) <= 0) {
            break;
        }
        k++;
        big_mul_small(&s, 10u);
    }
    for (;;) {
        Big quotient;
        unsigned d;
        bool low, high;
        big_mul_small(&r, 10u);
        big_mul_small(&mp, 10u);
        big_mul_small(&mm, 10u);
        big_divmod(&r, &s, &quotient);
        d = quotient.n > 0 ? quotient.d[0] : 0;
        low = even ? big_cmp(&r, &mm) <= 0 : big_cmp(&r, &mm) < 0;
        big_copy(&t, &r);
        big_add(&t, &mp);
        high = even ? big_cmp(&t, &s) >= 0 : big_cmp(&t, &s) > 0;
        if (!low && !high && length < 40) {
            digits[length++] = (char)d;
            continue;
        }
        if (low && high) {   /* both read back: the nearer, the upper one on a tie */
            big_copy(&t, &r);
            big_add(&t, &r);
            high = big_cmp(&t, &s) >= 0;
        }
        digits[length++] = (char)(d + (high ? 1u : 0u));
        break;
    }
    while (length > 0 && digits[length - 1] == 10) {   /* a carry (not expected) */
        digits[--length] = 0;
        if (length == 0) {
            digits[length++] = 1;
            k++;
            break;
        }
        digits[length - 1]++;
    }
    while (length > 1 && digits[length - 1] == 0) {
        length--;
    }
    *k_out = k;
    return length;
}

void core_float_format(CoreFloatKind kind, const uint8_t *bytes, char *out, size_t size)
{
    const Format *f = &FORMATS[kind];
    Num v = unpack(f, bytes);
    char digits[48], text[64];
    int n, k, x, i, at = 0;
    switch (v.cls) {
    case CLASS_NAN:  snprintf(out, size, "nan"); return;
    case CLASS_INF:  snprintf(out, size, v.negative ? "-inf" : "inf"); return;
    case CLASS_ZERO: snprintf(out, size, v.negative ? "-0" : "0"); return;
    default: break;
    }
    n = shortest_digits(f, &v, digits, &k);
    x = k - 1;   /* the first digit's power of ten */
    if (v.negative) {
        text[at++] = '-';
    }
    if (x < -4 || x >= 21) {   /* d.ddde+xx */
        text[at++] = (char)('0' + digits[0]);
        if (n > 1) {
            text[at++] = '.';
        }
        for (i = 1; i < n; i++) {
            text[at++] = (char)('0' + digits[i]);
        }
        snprintf(text + at, sizeof(text) - (size_t)at, "e%c%02d", x < 0 ? '-' : '+',
                 x < 0 ? -x : x);
    } else if (x >= 0) {   /* ddd.ddd */
        for (i = 0; i < n || i <= x; i++) {
            if (i == x + 1) {
                text[at++] = '.';
            }
            text[at++] = (char)('0' + (i < n ? digits[i] : 0));
        }
        text[at] = '\0';
    } else {   /* 0.000ddd */
        text[at++] = '0';
        text[at++] = '.';
        for (i = 0; i < -x - 1; i++) {
            text[at++] = '0';
        }
        for (i = 0; i < n; i++) {
            text[at++] = (char)('0' + digits[i]);
        }
        text[at] = '\0';
    }
    snprintf(out, size, "%s", text);
}
