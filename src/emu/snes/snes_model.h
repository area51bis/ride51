/*
 * emu/snes/snes_model.h - The Super Nintendo's models as data (20 §3, D-138).
 *
 * A model is its master clock (EmuTime's ticks a second) and its frame's
 * lines. A line is 1364 master cycles (snes_machine.h's timing).
 */
#ifndef EMU_SNES_SNES_MODEL_H
#define EMU_SNES_SNES_MODEL_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct SnesModel {
    const char *id;          /* "ntsc", for --machine */
    const char *name;        /* "SNES (NTSC)" */
    uint32_t    master_hz;   /* the master clock: EmuTime's ticks a second */
    uint16_t    lines;       /* a frame's, without interlace */
    bool        pal;
} SnesModel;

extern const SnesModel snes_model_ntsc;
extern const SnesModel snes_model_pal;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const SnesModel *snes_model_find(const char *id);
const SnesModel *snes_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_MODEL_H */
