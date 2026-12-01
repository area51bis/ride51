/*
 * emu/cpc/cpc_keys.h - The CPC's 80 keys and its joystick (15 §1, D-083).
 *
 * A key's number is its place in the matrix: row (0-9, PPI port C's bits
 * 0-3) * 8 + bit (the AY's port A, low while pressed). Row 9 holds the
 * joystick and DEL. Names are what is printed on the key ("RETURN",
 * "COPY", "F7", "A"), for front ends and test scripts.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_CPC_CPC_KEYS_H
#define EMU_CPC_CPC_KEYS_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define CPC_KEY_ROWS 10

typedef enum CpcKey {
    CPC_KEY_UP, CPC_KEY_RIGHT, CPC_KEY_DOWN, CPC_KEY_F9,
    CPC_KEY_F6, CPC_KEY_F3, CPC_KEY_ENTER, CPC_KEY_F_DOT,
    CPC_KEY_LEFT, CPC_KEY_COPY, CPC_KEY_F7, CPC_KEY_F8,
    CPC_KEY_F5, CPC_KEY_F1, CPC_KEY_F2, CPC_KEY_F0,
    CPC_KEY_CLR, CPC_KEY_LEFT_BRACKET, CPC_KEY_RETURN, CPC_KEY_RIGHT_BRACKET,
    CPC_KEY_F4, CPC_KEY_SHIFT, CPC_KEY_BACKSLASH, CPC_KEY_CONTROL,
    CPC_KEY_CARET, CPC_KEY_MINUS, CPC_KEY_AT, CPC_KEY_P,
    CPC_KEY_SEMICOLON, CPC_KEY_COLON, CPC_KEY_SLASH, CPC_KEY_DOT,
    CPC_KEY_0, CPC_KEY_9, CPC_KEY_O, CPC_KEY_I,
    CPC_KEY_L, CPC_KEY_K, CPC_KEY_M, CPC_KEY_COMMA,
    CPC_KEY_8, CPC_KEY_7, CPC_KEY_U, CPC_KEY_Y,
    CPC_KEY_H, CPC_KEY_J, CPC_KEY_N, CPC_KEY_SPACE,
    CPC_KEY_6, CPC_KEY_5, CPC_KEY_R, CPC_KEY_T,
    CPC_KEY_G, CPC_KEY_F, CPC_KEY_B, CPC_KEY_V,
    CPC_KEY_4, CPC_KEY_3, CPC_KEY_E, CPC_KEY_W,
    CPC_KEY_S, CPC_KEY_D, CPC_KEY_C, CPC_KEY_X,
    CPC_KEY_1, CPC_KEY_2, CPC_KEY_ESC, CPC_KEY_Q,
    CPC_KEY_TAB, CPC_KEY_A, CPC_KEY_CAPS_LOCK, CPC_KEY_Z,
    CPC_KEY_JOY_UP, CPC_KEY_JOY_DOWN, CPC_KEY_JOY_LEFT, CPC_KEY_JOY_RIGHT,
    CPC_KEY_JOY_FIRE2, CPC_KEY_JOY_FIRE1, CPC_KEY_JOY_FIRE3, CPC_KEY_DEL,
    CPC_KEY_COUNT
} CpcKey;

CORE_INLINE unsigned cpc_key_row(CpcKey key)
{
    return (unsigned)key / 8u;
}

CORE_INLINE unsigned cpc_key_bit(CpcKey key)
{
    return (unsigned)key % 8u;
}

const char *cpc_key_name(CpcKey key);

/* The key with this name (case-insensitive), or CPC_KEY_COUNT. */
CpcKey cpc_key_find(const char *name);

/* The keys a person presses for character `c` on the English keyboard:
 * its key, with SHIFT for what is printed above ('A'-'Z', '!', '"', ...);
 * '\r' or '\n' RETURN. `second` is CPC_KEY_COUNT for one key. False for
 * a character no key gives. */
bool cpc_keys_of_char(char c, CpcKey *first, CpcKey *second);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_KEYS_H */
