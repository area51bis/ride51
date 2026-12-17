/*
 * z51/z51_z80_cpu.c - The Z80's own forms in the Z80 family's generator (D-154).
 *
 * What the Z80 does otherwise than the SM83 (z51_sm83_cpu.c) where the shared code asks: the
 * sign flag and P/V, IX kept by the interrupt, the interrupt's return.
 */
#include "z51/z51_internal.h"

/* A without its sign: negated when its bit 7 is set */
static void abs_a(Z51 *r)
{
    const char *keep = z51_new_label(r);
    z51_emit(r, "or a"), z51_emit(r, "jp p,%s", keep), z51_emit(r, "neg");
    z51_label(r, keep);
}

/* L - R's sign, turned over when it overflowed, into the carry: L < R */
static void signed_less(Z51 *r)
{
    const char *same = z51_new_label(r);
    z51_emit(r, "sub b"), z51_emit(r, "jp po,%s", same), z51_emit(r, "xor 128");
    z51_label(r, same);
    z51_emit(r, "rla");
}

const Z51Z80Family z51_z80_own = {
    4, true, true, "\tei\n\treti", abs_a, signed_less,
    "\tpush hl\n\tld hl,(@bankm)\n\tex (sp),hl\n\tpush af", "\tpop af",
    "\tex (sp),hl\n\tpush af\n\tld a,l", "\tpop af\n\tpop hl\n\tret",
};
