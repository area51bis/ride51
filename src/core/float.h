/*
 * core/float.h - A program's floating-point numbers as decimal text and
 * back, exactly (the debugger's values, 08 §6): IEEE single and double, the
 * 387's extended (80 bits) and z88dk's 48-bit floats (sccz80's), whatever
 * the host's own float types are.
 *
 * Values are their bytes, little-endian, as the program has them: 4, 8 or
 * 10 (the extended's 64-bit mantissa with its integer bit, then the sign
 * and the 15-bit exponent), or 6 (z88dk's: 0.1m * 2^(e - 128), the 40-bit
 * mantissa's top bit the sign, then the exponent byte e; e = 0 is zero; no
 * denormals, infinities or NaNs: a value too large reads as the largest,
 * too small as zero, "inf" and "nan" not at all). The text of a value is the shortest that reads
 * back as the same value (Steele & White's free-format Dragon4); reading
 * text rounds the exact decimal value once to the format, to nearest with
 * ties to even, as the 387 and IEEE 754 do. Infinities, NaNs, signed zeros
 * and denormals are kept as the formats have them. Arithmetic on these
 * numbers is not here: the emulator's (emu/x86/x86_float) computes the
 * 387's, and the debugger's expressions compute in the host's double.
 *
 * Exact arithmetic on integers of up to ~44800 bits, on the stack (some
 * tens of KB a call), so a value of any exponent converts exactly.
 *
 * Ownership: nothing is kept. Thread-safety: reentrant.
 */
#ifndef CORE_FLOAT_H
#define CORE_FLOAT_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef enum CoreFloatKind {
    CORE_FLOAT32,   /* IEEE single: 4 bytes */
    CORE_FLOAT64,   /* IEEE double: 8 bytes */
    CORE_FLOAT80,   /* the 387's extended: 10 bytes */
    CORE_FLOAT48    /* z88dk's (sccz80's, its classic library's): 6 bytes */
} CoreFloatKind;

/* The bytes of a value of `kind`. */
unsigned core_float_size(CoreFloatKind kind);

/* The shortest text that reads back as the value: C's, as %g writes it with as many digits
 * as that needs ("1.5", "-0.1", "100", "1e+30", "3.6451995318824746025e-4951", "inf",
 * "-inf", "nan", "-0"); scientific from an exponent of 21 up or below -4. `size` of 32 is
 * always enough. */
void core_float_format(CoreFloatKind kind, const uint8_t *bytes, char *out, size_t size);

/* Reads a C number of `length` chars ([+-]digits[.digits][(e|E)[+-]digits], also ".5" and
 * "5.", "inf", "infinity", "nan", any case) into `kind`, rounded once; false if it is
 * not one. */
bool core_float_parse(CoreFloatKind kind, const char *text, size_t length, uint8_t *out);

CORE_EXTERN_C_END

#endif /* CORE_FLOAT_H */
