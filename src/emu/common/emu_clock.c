/*
 * emu/common/emu_clock.c - Emulated time and clock domains.
 */
#include "emu/common/emu_clock.h"

#include "core/assert.h"

#if defined(__SIZEOF_INT128__)

__extension__ typedef unsigned __int128 U128;   /* GCC and Clang */

uint64_t emu_muldiv(uint64_t a, uint64_t b, uint64_t c, bool round_up)
{
    U128 p = (U128)a * b;
    U128 q;
    CORE_ASSERT(c != 0);
    q = p / c;
    if (round_up && q * c != p) {
        q++;
    }
    return q > UINT64_MAX ? UINT64_MAX : (uint64_t)q;
}

#else

/* The 128-bit product as two 64-bit halves, then long division. */
uint64_t emu_muldiv(uint64_t a, uint64_t b, uint64_t c, bool round_up)
{
    uint64_t a_lo = a & 0xFFFFFFFFu, a_hi = a >> 32;
    uint64_t b_lo = b & 0xFFFFFFFFu, b_hi = b >> 32;
    uint64_t lo_lo = a_lo * b_lo, hi_lo = a_hi * b_lo, lo_hi = a_lo * b_hi, hi_hi = a_hi * b_hi;
    uint64_t middle = (lo_lo >> 32) + (hi_lo & 0xFFFFFFFFu) + lo_hi;
    uint64_t lo = (middle << 32) | (lo_lo & 0xFFFFFFFFu);
    uint64_t hi = hi_hi + (hi_lo >> 32) + (middle >> 32);
    uint64_t q = 0, r = 0;
    int bit;
    CORE_ASSERT(c != 0);
    if (hi >= c) {
        return UINT64_MAX;
    }
    r = hi;
    for (bit = 63; bit >= 0; bit--) {
        bool carry = (r >> 63) != 0;
        r = (r << 1) | ((lo >> bit) & 1);
        q <<= 1;
        if (carry || r >= c) {
            r -= c;
            q |= 1;
        }
    }
    if (round_up && r != 0) {
        q = q == UINT64_MAX ? q : q + 1;
    }
    return q;
}

#endif

static uint64_t gcd(uint64_t a, uint64_t b)
{
    while (b != 0) {
        uint64_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

void emu_clock_init(EmuClock *clock, uint64_t hz_num, uint64_t hz_den, uint64_t master_hz)
{
    uint64_t den = hz_den * master_hz;
    uint64_t g;
    CORE_ASSERT(hz_num != 0 && hz_den != 0 && master_hz != 0);
    g = gcd(hz_num, den);
    clock->num = hz_num / g;
    clock->den = den / g;
}

uint64_t emu_clock_ticks(const EmuClock *clock, EmuTime t)
{
    return emu_muldiv(t, clock->num, clock->den, false);
}

EmuTime emu_clock_time(const EmuClock *clock, uint64_t ticks)
{
    return emu_muldiv(ticks, clock->den, clock->num, true);
}
