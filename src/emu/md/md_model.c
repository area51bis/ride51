/*
 * emu/md/md_model.c - The models (see md_model.h).
 */
#include "emu/md/md_model.h"

#include "core/str.h"

/* id, name; the master clock (NTSC: 315/88 MHz x 15; PAL: 17.734475 MHz x 3), lines;
 * PAL, overseas, the region. */
const MdModel md_model_genesis = {
    "genesis", "Genesis (NTSC)", 53693175, 262, false, true, MD_REGION_AMERICAS
};
const MdModel md_model_pal = {
    "pal", "Mega Drive (PAL)", 53203424, 313, true, true, MD_REGION_EUROPE
};
const MdModel md_model_japan = {
    "japan", "Mega Drive (Japan)", 53693175, 262, false, false, MD_REGION_JAPAN
};

static const MdModel *const MODELS[] = { &md_model_genesis, &md_model_pal, &md_model_japan };

const MdModel *md_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const MdModel *md_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
