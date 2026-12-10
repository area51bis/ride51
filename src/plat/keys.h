/*
 * plat/keys.h - Keyboard identification: physical scancodes, logical keys,
 * modifiers.
 *
 * Two views of every key press:
 *   - PlatScancode: the PHYSICAL key, independent of the keyboard layout.
 *     Values are USB HID usage IDs (keyboard page 0x07). Emulators use them
 *     to drive keyboard matrices and scancode sets.
 *   - PlatKey: the LOGICAL key under the active layout, for shortcuts. For
 *     keys that produce a character it is the Unicode code point of the
 *     unshifted character (e.g. 'a', 'ñ', '1'). For other keys it is
 *     PLAT_KEY_SPECIAL | scancode (see PLAT_KEY_FROM_SCANCODE).
 * Text input is separate (PLAT_EVENT_TEXT) and handles dead keys, compose
 * sequences and input methods.
 */
#ifndef PLAT_KEYS_H
#define PLAT_KEYS_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* ENTRY(name, usb_hid_usage) - one place defines the enum and the names table.
 * (The parameter is not called X because X is also a key name.) */
#define PLAT_SCANCODE_LIST(ENTRY)                                                                \
    ENTRY(UNKNOWN, 0) ENTRY(A, 4) ENTRY(B, 5) ENTRY(C, 6) ENTRY(D, 7) ENTRY(E, 8) ENTRY(F, 9)    \
    ENTRY(G, 10) ENTRY(H, 11) ENTRY(I, 12) ENTRY(J, 13) ENTRY(K, 14) ENTRY(L, 15) ENTRY(M, 16)   \
    ENTRY(N, 17) ENTRY(O, 18) ENTRY(P, 19) ENTRY(Q, 20) ENTRY(R, 21) ENTRY(S, 22) ENTRY(T, 23)   \
    ENTRY(U, 24) ENTRY(V, 25) ENTRY(W, 26) ENTRY(X, 27) ENTRY(Y, 28) ENTRY(Z, 29) ENTRY(1, 30)   \
    ENTRY(2, 31) ENTRY(3, 32) ENTRY(4, 33) ENTRY(5, 34) ENTRY(6, 35) ENTRY(7, 36) ENTRY(8, 37)   \
    ENTRY(9, 38) ENTRY(0, 39) ENTRY(RETURN, 40) ENTRY(ESCAPE, 41) ENTRY(BACKSPACE, 42)           \
    ENTRY(TAB, 43) ENTRY(SPACE, 44) ENTRY(MINUS, 45) ENTRY(EQUALS, 46) ENTRY(LEFTBRACKET, 47)    \
    ENTRY(RIGHTBRACKET, 48) ENTRY(BACKSLASH, 49) ENTRY(NONUSHASH, 50) ENTRY(SEMICOLON, 51)       \
    ENTRY(APOSTROPHE, 52) ENTRY(GRAVE, 53) ENTRY(COMMA, 54) ENTRY(PERIOD, 55) ENTRY(SLASH, 56)   \
    ENTRY(CAPSLOCK, 57) ENTRY(F1, 58) ENTRY(F2, 59) ENTRY(F3, 60) ENTRY(F4, 61) ENTRY(F5, 62)    \
    ENTRY(F6, 63) ENTRY(F7, 64) ENTRY(F8, 65) ENTRY(F9, 66) ENTRY(F10, 67) ENTRY(F11, 68)        \
    ENTRY(F12, 69) ENTRY(PRINTSCREEN, 70) ENTRY(SCROLLLOCK, 71) ENTRY(PAUSE, 72)                 \
    ENTRY(INSERT, 73) ENTRY(HOME, 74) ENTRY(PAGEUP, 75) ENTRY(DELETE, 76) ENTRY(END, 77)         \
    ENTRY(PAGEDOWN, 78) ENTRY(RIGHT, 79) ENTRY(LEFT, 80) ENTRY(DOWN, 81) ENTRY(UP, 82)           \
    ENTRY(NUMLOCK, 83) ENTRY(KP_DIVIDE, 84) ENTRY(KP_MULTIPLY, 85) ENTRY(KP_MINUS, 86)           \
    ENTRY(KP_PLUS, 87) ENTRY(KP_ENTER, 88) ENTRY(KP_1, 89) ENTRY(KP_2, 90) ENTRY(KP_3, 91)       \
    ENTRY(KP_4, 92) ENTRY(KP_5, 93) ENTRY(KP_6, 94) ENTRY(KP_7, 95) ENTRY(KP_8, 96)              \
    ENTRY(KP_9, 97) ENTRY(KP_0, 98) ENTRY(KP_PERIOD, 99) ENTRY(NONUSBACKSLASH, 100)              \
    ENTRY(APPLICATION, 101) ENTRY(LCTRL, 224) ENTRY(LSHIFT, 225) ENTRY(LALT, 226)                \
    ENTRY(LGUI, 227) ENTRY(RCTRL, 228) ENTRY(RSHIFT, 229) ENTRY(RALT, 230) ENTRY(RGUI, 231)

typedef enum PlatScancode {
#define PLAT_SCANCODE_ENUM(name, usage) PLAT_SCANCODE_##name = usage,
    PLAT_SCANCODE_LIST(PLAT_SCANCODE_ENUM)
#undef PLAT_SCANCODE_ENUM
    PLAT_SCANCODE_COUNT = 256
} PlatScancode;

/* Name of a scancode ("A", "F1", "KP_ENTER"…), or "UNKNOWN". */
const char *plat_scancode_name(PlatScancode sc);

/* The scancode of a name plat_scancode_name gives; PLAT_SCANCODE_UNKNOWN if none. */
PlatScancode plat_scancode_from_name(const char *name);

/* A scancode as the user reads it, the key of a US keyboard there ("A", "Up", "Keypad 8",
 * "Left Alt", "Enter"), or "Unknown". */
const char *plat_scancode_label(PlatScancode sc);

typedef uint32_t PlatKey;

#define PLAT_KEY_NONE                0u
#define PLAT_KEY_SPECIAL             0x40000000u
#define PLAT_KEY_FROM_SCANCODE(sc)   (PLAT_KEY_SPECIAL | (uint32_t)(sc))
#define PLAT_KEY_IS_CHAR(k)          ((k) != PLAT_KEY_NONE && ((k) & PLAT_KEY_SPECIAL) == 0)

typedef enum PlatModifier {
    PLAT_MOD_SHIFT    = 1 << 0,
    PLAT_MOD_CTRL     = 1 << 1,
    PLAT_MOD_ALT      = 1 << 2,
    PLAT_MOD_SUPER    = 1 << 3,
    PLAT_MOD_ALTGR    = 1 << 4,
    PLAT_MOD_CAPSLOCK = 1 << 5,
    PLAT_MOD_NUMLOCK  = 1 << 6
} PlatModifier;

CORE_EXTERN_C_END

#endif /* PLAT_KEYS_H */
