/*
 * emu/snes/snes_obc1.h - The OBC1's board (20 §9, D-138).
 *
 * Its 8 KB of RAM (the cartridge's, kept by the battery) at 6000h-7FFFh, the sprites'
 * table in it at 1800h or 1C00h by 1FF5h: 1FF0h-1FF3h a sprite's four bytes by 1FF6h's
 * index, 1FF4h its two high bits (as ares).
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_OBC1_H
#define EMU_SNES_SNES_OBC1_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SNES_OBC1_RAM 0x2000u

typedef struct SnesObc1 {
    uint8_t *ram;        /* SNES_OBC1_RAM bytes */
    uint16_t base;       /* the table's */
    uint8_t  index;      /* the sprite's */
    uint8_t  shift;      /* its high bits' in their byte */
} SnesObc1;

void snes_obc1_init(SnesObc1 *o, uint8_t *ram);

/* Power on or /RESET: the table and the index as the RAM has them. */
void snes_obc1_reset(SnesObc1 *o);

/* The CPU's accesses: `offset` the address's low 13 bits. */
uint8_t snes_obc1_read(const SnesObc1 *o, unsigned offset);
void    snes_obc1_write(SnesObc1 *o, unsigned offset, uint8_t value);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_OBC1_H */
