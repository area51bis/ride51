/*
 * emu/c64/c64_model.c - The models (see c64_model.h).
 */
#include "emu/c64/c64_model.h"

#include "core/str.h"

const char C64_BASIC_SHA1S[] = "79015323128650c742a3694c9429aa91f355905e";
const char C64_KERNAL_SHA1S[] = "1d503e56df85a62fee696e7618dc5b4e781df1bb";
const char C64_CHARGEN_SHA1S[] = "adc7c31e18c7c7413d54802ef2f4193da14711aa";

/* id, name; CPU clock, mains; VIC-II, CIAs; the port's fading (VICE's: the 6510's, the
 * 8500's). */
const C64Model c64_model_pal = {
    "pal", "C64 (PAL)", 985248, 50, &c64_vic_6569, CIA_6526, SID_6581, 350000,
};
const C64Model c64_model_ntsc = {
    "ntsc", "C64 (NTSC)", 1022727, 60, &c64_vic_6567r8, CIA_6526, SID_6581, 350000,
};
const C64Model c64_model_c64c = {
    "c64c", "C64C", 985248, 50, &c64_vic_6569, CIA_8521, SID_8580, 1500000,
};

static const C64Model *const MODELS[] = { &c64_model_pal, &c64_model_ntsc, &c64_model_c64c };

const C64Model *c64_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const C64Model *c64_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
