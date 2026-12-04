/*
 * emu/cpc/cpc_model.c - The models (see cpc_model.h).
 */
#include "emu/cpc/cpc_model.h"

#include <string.h>

const CpcModel cpc_model_464 = {
    "464", "Amstrad CPC 464", 4, "cpc464.rom", NULL, 0, 0, 100, "run\"\r\r", 0, 0x060B,
    0x2836, 0x2A72,
};

const CpcModel cpc_model_6128 = {
    "6128", "Amstrad CPC 6128", 8, "cpc6128.rom", "amsdos.rom", 1,
    CPC_DEVICE_RAM_BANKING | CPC_DEVICE_FDC, 150, "|tape\rrun\"\r\r", 2, 0x061C, 0x29A6,
    0x2BE2,
};

static const CpcModel *const MODELS[] = { &cpc_model_464, &cpc_model_6128 };

const CpcModel *cpc_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (strcmp(MODELS[i]->id, id) == 0) {
            return MODELS[i];
        }
    }
    return NULL;
}

const CpcModel *cpc_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
