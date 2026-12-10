/*
 * emu/msx/msx_slot.c - What a slot holds (see msx_slot.h).
 */
#include "emu/msx/msx_slot.h"

#include <string.h>

void msx_slot_clear(MsxSlot *slot, const uint8_t *unmapped)
{
    unsigned i;
    memset(slot, 0, sizeof *slot);
    for (i = 0; i < MSX_HALVES; i++) {
        slot->read[i] = unmapped;
    }
}
