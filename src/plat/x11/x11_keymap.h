/*
 * plat/x11/x11_keymap.h - X11 keycode/keysym translation.
 *
 * X keycodes on Linux are evdev codes + 8 (evdev and libinput drivers, and
 * XWayland). The scancode table maps evdev codes to USB HID usages.
 */
#ifndef PLAT_X11_KEYMAP_H
#define PLAT_X11_KEYMAP_H

#include "plat/keys.h"

PlatScancode x11_scancode_from_keycode(unsigned keycode);

/* Unicode code point of a keysym, or 0 if it has no printable character. */
uint32_t x11_keysym_to_unicode(unsigned long keysym);

/* Logical key: the unshifted character, or PLAT_KEY_SPECIAL | scancode. */
PlatKey x11_logical_key(unsigned long unshifted_keysym, PlatScancode sc);

#endif /* PLAT_X11_KEYMAP_H */
