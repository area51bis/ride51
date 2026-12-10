/*
 * emu/nes/nes_model.c - The models (see nes_model.h).
 */
#include "emu/nes/nes_model.h"

#include "core/str.h"

/* id, name; master clock, CPU and PPU dividers; PPU, CPU, APU; Famicom pads. */
const NesModel nes_model_ntsc = {
    "ntsc", "NES (NTSC)", NES_NTSC_MASTER_HZ, 12, 4,
    &nes_ppu_2c02, &m6502_2a03, &nes_apu_ntsc, false,
};
const NesModel nes_model_pal = {
    "pal", "NES (PAL)", NES_PAL_MASTER_HZ, 16, 5,
    &nes_ppu_2c07, &m6502_2a03, &nes_apu_pal, false,
};
const NesModel nes_model_famicom = {
    "famicom", "Famicom", NES_NTSC_MASTER_HZ, 12, 4,
    &nes_ppu_2c02, &m6502_2a03, &nes_apu_ntsc, true,
};
const NesModel nes_model_dendy = {
    "dendy", "Dendy", NES_PAL_MASTER_HZ, 15, 5,
    &nes_ppu_ua6538, &m6502_2a03, &nes_apu_ntsc, false,
};

static const NesModel *const MODELS[] = {
    &nes_model_ntsc, &nes_model_pal, &nes_model_famicom, &nes_model_dendy,
};

const NesModel *nes_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const NesModel *nes_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
