/*
 * emu/common/emu_fm.h - The two ROMs Yamaha's FM chips share (the YM2413's
 * and the YM2612's, as their dies show): a quarter sine's attenuation and
 * the exponential that turns an attenuation back into a level.
 *
 * An operator's output: its phase's quarter (8 bits) through
 * EMU_FM_LOG_SIN, its attenuation added in the same units (1/256 of a
 * halving), the sum's low 8 bits through EMU_FM_EXP shifted right by its
 * high bits; the sign from the phase's half.
 */
#ifndef EMU_COMMON_EMU_FM_H
#define EMU_COMMON_EMU_FM_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* -log2(sin) x 256 over a quarter of a cycle (256 steps). */
extern const uint16_t EMU_FM_LOG_SIN[256];

/* 2^(-x / 256) x 4096, x 0-255 (to 2048, the next halving's first). */
extern const uint16_t EMU_FM_EXP[256];

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_FM_H */
