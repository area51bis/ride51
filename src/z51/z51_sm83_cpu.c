/*
 * z51/z51_sm83_cpu.c - The SM83's own forms in the Z80 family's generator (D-154).
 *
 * Where the Z80 (z51_z80_cpu.c) reads the sign flag or P/V, which the SM83 has not, bit 7 and
 * the carry; no IX to keep; RETI gives the interrupts back itself. No EX (SP),HL: a call into a
 * bank keeps the bank to go back to on the stack through HL (SP plus its place), INC SP (no
 * flag changed) dropping it.
 */
#include "z51/z51_internal.h"

/* A without its sign: negated when its bit 7 is set */
static void abs_a(Z51 *r)
{
    const char *keep = z51_new_label(r);
    z51_emit(r, "bit 7,a"), z51_emit(r, "jr z,%s", keep), z51_emit(r, "cpl"),
        z51_emit(r, "inc a");
    z51_label(r, keep);
}

/* L < R both biased by 128: unsigned, into the carry */
static void signed_less(Z51 *r)
{
    z51_emit(r, "push af"), z51_emit(r, "ld a,b"), z51_emit(r, "xor 128"), z51_emit(r, "ld b,a");
    z51_emit(r, "pop af"), z51_emit(r, "xor 128"), z51_emit(r, "cp b");
}

const Z51Z80Family z51_sm83_own = {
    3, false, false, "\treti", abs_a, signed_less,
    "\tpush af\n\tpush af\n\tpush hl\n\tld hl,4\n\tadd hl,sp\n\tld a,(@bankm)\n\tld (hl),a\n"
    "\tpop hl",
    "\tpop af",
    "\tpush af\n\tpush hl\n\tld hl,4\n\tadd hl,sp\n\tld a,(hl)\n\tpop hl",
    "\tpop af\n\tinc sp\n\tinc sp\n\tret",
};
