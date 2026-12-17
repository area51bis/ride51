/*
 * emu/c64/c64_cart_internal.h - What the cartridges' kinds share (c64_cart_types.c,
 * c64_cart_freezers.c): the modes, the banks' helpers, the freezers' rows.
 */
#ifndef EMU_C64_C64_CART_INTERNAL_H
#define EMU_C64_C64_CART_INTERNAL_H

#include "emu/c64/c64_cart.h"

#define IO2         0xDF00u
#define PAGE        0x00FFu
#define LAST_PAGES  0x1E00u      /* ROML's last two pages, which many show at DE00h-DFFFh */

/* A mode: the two lines as most registers hold them, bit 0 /GAME low, bit 1 /EXROM high. */
enum { M_8K = 0, M_16K = 1, M_OFF = 2, M_ULTIMAX = 3 };

CORE_INLINE bool c64_cart_io2(uint16_t address)
{
    return address >= IO2;
}

/* The lines of mode `mode`, the windows. */
CORE_INLINE void c64_cart_mode(C64Cart *c, unsigned mode, const uint8_t *roml,
                               const uint8_t *romh)
{
    c64_cart_set(c, (mode & 2u) == 0, (mode & 1u) != 0, roml, romh);
}

/* Mode `mode` with bank `bank` (16 KB: its ROML and ROMH). */
CORE_INLINE void c64_cart_bank16(C64Cart *c, unsigned mode, unsigned bank)
{
    c->bank = bank;
    c64_cart_mode(c, mode, c64_cart_roml(c, bank), c64_cart_romh(c, bank));
}

/* Mode `mode` with 8 KB bank `bank` in both windows (a single ROM chip). */
CORE_INLINE void c64_cart_bank8(C64Cart *c, unsigned mode, unsigned bank)
{
    c->bank = bank;
    c64_cart_mode(c, mode, c64_cart_roml(c, bank), c64_cart_roml(c, bank));
}

/* DE00h-DFFFh showing ROML's last two pages of the bank. */
CORE_INLINE bool c64_cart_last_pages(C64Cart *c, uint16_t address, uint8_t *value)
{
    *value = c64_cart_roml(c, c->bank)[LAST_PAGES | (address & 0x01FFu)];
    return true;
}

/* /RESET to 16 KB, bank 0. */
void c64_cart_reset_16k(C64Cart *cart, EmuTime now);

/* The freezers' and utilities' rows (c64_cart_freezers.c). */
extern const C64CartType C64_CART_FREEZERS[];
extern const unsigned C64_CART_FREEZER_COUNT;

#endif /* EMU_C64_C64_CART_INTERNAL_H */
