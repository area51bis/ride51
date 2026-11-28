/*
 * plat/win/win_keymap.h - Windows keyboard translation: the scan code a key
 * message carries (PC set 1, with the E0 prefix as the "extended" bit) to
 * the USB HID usage, and the logical key of a virtual key.
 */
#ifndef PLAT_WIN_WIN_KEYMAP_H
#define PLAT_WIN_WIN_KEYMAP_H

#include "plat/keys.h"

/* `scan` is the set-1 code (bits 16-23 of a key message's lParam),
 * `extended` its bit 24. */
PlatScancode win_scancode_from_scan(unsigned scan, bool extended);

/* Logical key from the unshifted character under the layout (0 if the key
 * has none): the character, lower case, or PLAT_KEY_SPECIAL | scancode. */
PlatKey win_logical_key(uint32_t unshifted, PlatScancode sc);

#endif /* PLAT_WIN_WIN_KEYMAP_H */
