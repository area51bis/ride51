/*
 * emu/atari/atari_model.c - The models (see atari_model.h).
 */
#include "emu/atari/atari_model.h"

#include "core/str.h"

const char ATARI_OS_XL_SHA1S[] =
    "ae4f523ba08b6fd59f3cae515a2b2410bbd98f55 decde89fbae90adb591ad2fc553d35f49030c129";
const char ATARI_OS_800_SHA1S[] = "db1031585968cfc6ec2ecda5c9a5a52f61444a3b";
const char ATARI_BASIC_SHA1S[] = "3693c9cb9bf3b41bae1150f7a8264992468fc8c0";
const char ATARI_GAME_SHA1S[] = "a107db7f16a1129cf9d933c9cf4f013b068c9e82";

/* id, name, family; RAM, the 130XE's banks, ANTIC's own access to them; BASIC, the game,
 * the right slot. */
const AtariModel atari_model_800xl = {
    "800xl", "Atari 800XL", ATARI_XL, 64, 0, false, true, false, false,
};
const AtariModel atari_model_130xe = {
    "130xe", "Atari 130XE", ATARI_XL, 64, 4, true, true, false, false,
};
const AtariModel atari_model_65xe = {
    "65xe", "Atari 65XE", ATARI_XL, 64, 0, false, true, false, false,
};
const AtariModel atari_model_xegs = {
    "xegs", "Atari XE Game System", ATARI_XL, 64, 0, false, true, true, false,
};
const AtariModel atari_model_800 = {
    "800", "Atari 800", ATARI_800, 48, 0, false, false, false, true,
};
static const AtariModel atari_model_400 = {
    "400", "Atari 400", ATARI_800, 16, 0, false, false, false, false,
};

static const AtariModel *const MODELS[] = {
    &atari_model_800xl, &atari_model_130xe, &atari_model_65xe, &atari_model_xegs,
    &atari_model_800, &atari_model_400,
};

const AtariModel *atari_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const AtariModel *atari_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
