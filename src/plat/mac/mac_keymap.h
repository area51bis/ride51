/*
 * plat/mac/mac_keymap.h - macOS's virtual key codes as USB HID scancodes, and
 * the logical key under the active keyboard layout (plat/keys.h). Internal to
 * src/plat.
 */
#ifndef PLAT_MAC_KEYMAP_H
#define PLAT_MAC_KEYMAP_H

#include "plat/keys.h"

/* Reads the keyboard's type once: on an ISO keyboard (Spanish, British...)
 * macOS swaps the codes of the key left of 1 and the one beside left Shift. */
void mac_keymap_init(void);

PlatScancode mac_scancode_from_keycode(unsigned keycode);

/* The key's unshifted character under the active layout, else
 * PLAT_KEY_FROM_SCANCODE(sc). */
PlatKey mac_logical_key(unsigned keycode, PlatScancode sc);

#endif /* PLAT_MAC_KEYMAP_H */
