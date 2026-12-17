/*
 * emu/zx/zx_keys.h - The Spectrum's 40 keys (06 §1).
 *
 * A key's number is its place in the matrix: half row (the address line
 * A8-A15 that selects it) * 5 + bit (0-4 of port FEh). Names are what is
 * printed on the key ("SYMBOL SHIFT", "ENTER", "A"), for front ends and
 * test scripts.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_ZX_ZX_KEYS_H
#define EMU_ZX_ZX_KEYS_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef enum ZxKey {
    ZX_KEY_CAPS_SHIFT, ZX_KEY_Z, ZX_KEY_X, ZX_KEY_C, ZX_KEY_V,
    ZX_KEY_A, ZX_KEY_S, ZX_KEY_D, ZX_KEY_F, ZX_KEY_G,
    ZX_KEY_Q, ZX_KEY_W, ZX_KEY_E, ZX_KEY_R, ZX_KEY_T,
    ZX_KEY_1, ZX_KEY_2, ZX_KEY_3, ZX_KEY_4, ZX_KEY_5,
    ZX_KEY_0, ZX_KEY_9, ZX_KEY_8, ZX_KEY_7, ZX_KEY_6,
    ZX_KEY_P, ZX_KEY_O, ZX_KEY_I, ZX_KEY_U, ZX_KEY_Y,
    ZX_KEY_ENTER, ZX_KEY_L, ZX_KEY_K, ZX_KEY_J, ZX_KEY_H,
    ZX_KEY_SPACE, ZX_KEY_SYMBOL_SHIFT, ZX_KEY_M, ZX_KEY_N, ZX_KEY_B,
    ZX_KEY_COUNT
} ZxKey;

CORE_INLINE unsigned zx_key_row(ZxKey key)
{
    return (unsigned)key / 5u;
}

CORE_INLINE unsigned zx_key_bit(ZxKey key)
{
    return (unsigned)key % 5u;
}

const char *zx_key_name(ZxKey key);

/* The key with this name (case-insensitive), or ZX_KEY_COUNT. */
ZxKey zx_key_find(const char *name);

/* The keys a person presses for character `c` on a 48K: a letter or a
 * digit its key ('A'-'Z' with CAPS SHIFT), ' ' SPACE, '\r' or '\n'
 * ENTER, the symbols printed in red with SYMBOL SHIFT ('"' is SYMBOL
 * SHIFT + P). What the ROM makes of them depends on its mode (in K mode
 * 'j' is LOAD). `second` is ZX_KEY_COUNT for one key. False for a
 * character no key gives ('[', '~': the extended mode's). */
bool zx_keys_of_char(char c, ZxKey *first, ZxKey *second);

/* A symbol printed on a key, typed with SHIFT. */
typedef struct ZxKeySymbol {
    char  c;
    ZxKey key;
} ZxKeySymbol;

/* The ZX81's and the ZX80's (D-146), each ended by { '\0' }: '"' is SHIFT
 * + P on the ZX81, SHIFT + Y on the ZX80. */
extern const ZxKeySymbol zx_keys_symbols81[];
extern const ZxKeySymbol zx_keys_symbols80[];

/* The same on a ZX81 or a ZX80 (D-146), whose keys are the Spectrum's in
 * place: no lower case (a letter is its key, upper or lower), '.' the key
 * where SYMBOL SHIFT is, `symbols` with SHIFT (CAPS SHIFT's place; ','
 * SHIFT + '.'). */
bool zx_keys_of_char81(const ZxKeySymbol *symbols, char c, ZxKey *first, ZxKey *second);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_KEYS_H */
