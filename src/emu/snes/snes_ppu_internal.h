/*
 * emu/snes/snes_ppu_internal.h - What the PPU's two files share (snes_ppu.c:
 * registers, timing; snes_ppu_render.c: the pixels).
 */
#ifndef EMU_SNES_SNES_PPU_INTERNAL_H
#define EMU_SNES_SNES_PPU_INTERNAL_H

#include "emu/snes/snes_ppu.h"

CORE_EXTERN_C_BEGIN

/* Line `line`'s (1 to the picture's last) pixels x0 to x1 (at most 256) drawn into the
 * picture with the registers as they are; its sprites first if x0 is 0. */
void snes_ppu_draw(struct SnesMachine *machine, unsigned line, unsigned x0, unsigned x1);

/* The sprites on line `line` drawn into obj_color and obj_priority (range and time
 * overflows flagged). */
void snes_ppu_sprites(struct SnesMachine *machine, unsigned line);

/* The sprite whose OAM entry the chip is reading at H `h` (master cycles) of line `line`
 * (0 to the picture's last; 20 §4), as ares has it: the last found in range of those
 * compared by then (one each 8 master cycles from H 0, for the line after), then from H 1080
 * each in range as its slivers are fetched (last to first, 8 cycles a sliver); else the
 * lines' before, the last picture's at line 0. OAM as it is now. */
unsigned snes_ppu_oam_reading(struct SnesMachine *machine, unsigned line, unsigned h);

/* The CGRAM index the chip read last for the line's pixels before x (the line drawn to x):
 * the main screen's pixel's, else (BG1's direct color) the sub screen's; 0 at the line's
 * start, as ares has it. */
uint8_t snes_ppu_cgram_reading(const SnesPpu *ppu, unsigned x);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_PPU_INTERNAL_H */
