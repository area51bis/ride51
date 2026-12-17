/*
 * emu/snes/snes_model.c - The models (see snes_model.h).
 */
#include "emu/snes/snes_model.h"

#include "core/str.h"

/* id, name; the master clock (NTSC: 315/88 MHz x 6; PAL: 17.734475 MHz x 6 / 5), lines. */
const SnesModel snes_model_ntsc = { "ntsc", "SNES (NTSC)", 21477272, 262, false };
const SnesModel snes_model_pal = { "pal", "SNES (PAL)", 21281370, 312, true };

static const SnesModel *const MODELS[] = { &snes_model_ntsc, &snes_model_pal };

const SnesModel *snes_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const SnesModel *snes_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
