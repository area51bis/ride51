/*
 * emu/msx/msx_keys.h - The MSX's keys (16 §1, D-098).
 *
 * A key's number is its place in the matrix: row (0-10, PPI port C's
 * bits 0-3) * 8 + bit (PPI port B, low while pressed): the international
 * matrix (the MSX Assembly Page's key matrix, msx.org's Keyboard
 * Matrices). Names are what is printed on the key ("RETURN", "STOP",
 * "F1", "A") on the international keyboard, for front ends and test
 * scripts. The matrix is the keys' places: every keyboard has the same,
 * a layout only prints other characters on them (the French A on the
 * international Q's place), so a host's key presses the key in its place
 * whatever the layout. A layout is what each key types, alone and with
 * SHIFT, CODE or GRAPH (openMSX's unicodemaps): the model's.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_MSX_MSX_KEYS_H
#define EMU_MSX_MSX_KEYS_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define MSX_KEY_ROWS 11

typedef enum MsxKey {
    MSX_KEY_0, MSX_KEY_1, MSX_KEY_2, MSX_KEY_3, MSX_KEY_4, MSX_KEY_5, MSX_KEY_6, MSX_KEY_7,
    MSX_KEY_8, MSX_KEY_9, MSX_KEY_MINUS, MSX_KEY_EQUALS, MSX_KEY_BACKSLASH,
    MSX_KEY_LEFT_BRACKET, MSX_KEY_RIGHT_BRACKET, MSX_KEY_SEMICOLON,
    MSX_KEY_QUOTE, MSX_KEY_BACKQUOTE, MSX_KEY_COMMA, MSX_KEY_DOT, MSX_KEY_SLASH,
    MSX_KEY_DEAD, MSX_KEY_A, MSX_KEY_B,
    MSX_KEY_C, MSX_KEY_D, MSX_KEY_E, MSX_KEY_F, MSX_KEY_G, MSX_KEY_H, MSX_KEY_I, MSX_KEY_J,
    MSX_KEY_K, MSX_KEY_L, MSX_KEY_M, MSX_KEY_N, MSX_KEY_O, MSX_KEY_P, MSX_KEY_Q, MSX_KEY_R,
    MSX_KEY_S, MSX_KEY_T, MSX_KEY_U, MSX_KEY_V, MSX_KEY_W, MSX_KEY_X, MSX_KEY_Y, MSX_KEY_Z,
    MSX_KEY_SHIFT, MSX_KEY_CTRL, MSX_KEY_GRAPH, MSX_KEY_CAPS, MSX_KEY_CODE,
    MSX_KEY_F1, MSX_KEY_F2, MSX_KEY_F3,
    MSX_KEY_F4, MSX_KEY_F5, MSX_KEY_ESC, MSX_KEY_TAB, MSX_KEY_STOP, MSX_KEY_BS,
    MSX_KEY_SELECT, MSX_KEY_RETURN,
    MSX_KEY_SPACE, MSX_KEY_HOME, MSX_KEY_INS, MSX_KEY_DEL,
    MSX_KEY_LEFT, MSX_KEY_UP, MSX_KEY_DOWN, MSX_KEY_RIGHT,
    MSX_KEY_NUM_MULTIPLY, MSX_KEY_NUM_PLUS, MSX_KEY_NUM_DIVIDE, MSX_KEY_NUM_0,
    MSX_KEY_NUM_1, MSX_KEY_NUM_2, MSX_KEY_NUM_3, MSX_KEY_NUM_4,
    MSX_KEY_NUM_5, MSX_KEY_NUM_6, MSX_KEY_NUM_7, MSX_KEY_NUM_8,
    MSX_KEY_NUM_9, MSX_KEY_NUM_MINUS, MSX_KEY_NUM_COMMA, MSX_KEY_NUM_DOT,
    MSX_KEY_COUNT
} MsxKey;

CORE_INLINE unsigned msx_key_row(MsxKey key)
{
    return (unsigned)key / 8u;
}

CORE_INLINE unsigned msx_key_bit(MsxKey key)
{
    return (unsigned)key % 8u;
}

/* The keyboard layouts (16 §2): international, Japanese (ANSI's ASCII), Spanish, French
 * (AZERTY), German (QWERTZ), British. */
typedef enum MsxLayout {
    MSX_LAYOUT_INTERNATIONAL, MSX_LAYOUT_JAPANESE, MSX_LAYOUT_SPANISH, MSX_LAYOUT_FRENCH,
    MSX_LAYOUT_GERMAN, MSX_LAYOUT_UK, MSX_LAYOUT_COUNT
} MsxLayout;

/* "international", "Japanese"... */
const char *msx_layout_name(MsxLayout layout);

const char *msx_key_name(MsxKey key);

/* The key with this name (case-insensitive), or MSX_KEY_COUNT. */
MsxKey msx_key_find(const char *name);

/* The keys a person presses for character `c` (printable ASCII, '\t' TAB, '\r' or '\n'
 * RETURN) on keyboard `layout`: its key, then the SHIFT, CODE or GRAPH it needs (keys[1],
 * keys[2]; MSX_KEY_COUNT where none). False for a character no key gives. */
#define MSX_KEYS_OF_CHAR 3
bool msx_keys_of_char(MsxLayout layout, char c, MsxKey keys[MSX_KEYS_OF_CHAR]);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_KEYS_H */
