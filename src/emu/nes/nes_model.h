/*
 * emu/nes/nes_model.h - The NES's models as data (18 §3, D-109).
 *
 * A model says its master clock, the CPU's and the PPU's dividers of it
 * (a CPU cycle is 12, 16 or 15 master ticks, a PPU dot 4 or 5: the PAL
 * machine's 3.2 dots a cycle need no fractions), its PPU (lines, the
 * vertical blank's line, the odd frame's skipped dot, the colors:
 * nes_ppu.h), its APU's tables (NTSC's, the Dendy's too, or PAL's:
 * nes_apu.h) and its pads (the Famicom's second pad has no Select or
 * Start, and a microphone). The machine reads the row; no branch per
 * model.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_NES_NES_MODEL_H
#define EMU_NES_NES_MODEL_H

#include "emu/m6502/m6502.h"
#include "emu/nes/nes_apu.h"
#include "emu/nes/nes_ppu.h"

CORE_EXTERN_C_BEGIN

#define NES_NTSC_MASTER_HZ 21477272u   /* 236.25 MHz / 11 */
#define NES_PAL_MASTER_HZ  26601712u

typedef struct NesModel {
    const char         *id;          /* "ntsc", for --machine */
    const char         *name;        /* "NES (NTSC)" */
    uint32_t            master_hz;   /* EmuTime's ticks a second */
    uint8_t             cpu_div;     /* master ticks a CPU cycle */
    uint8_t             ppu_div;     /* master ticks a PPU dot */
    const NesPpuChip   *ppu;
    const M6502Variant *cpu;
    const NesApuRates  *apu;         /* the frame counter's, noise's and DMC's tables */
    bool                famicom;     /* pad 2 without Select and Start, with a microphone */
} NesModel;

extern const NesModel nes_model_ntsc;
extern const NesModel nes_model_pal;
extern const NesModel nes_model_famicom;
extern const NesModel nes_model_dendy;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const NesModel *nes_model_find(const char *id);
const NesModel *nes_model_at(unsigned index);

/* The CPU's clock in Hz (master_hz / cpu_div, rounded down). */
CORE_INLINE uint32_t nes_model_cpu_hz(const NesModel *model)
{
    return model->master_hz / model->cpu_div;
}

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_MODEL_H */
