/*
 * emu/common/emu_rom.h - A machine's ROM checked against its good dumps.
 *
 * A machine's ROMs (a BIOS: the user's, copyrighted, not shipped) are
 * known by their SHA-1s: a space-separated list of the good dumps' (40
 * lowercase hex digits each), as the machines' tables give them.
 *
 * Thread-safety: none needed (no state).
 */
#ifndef EMU_COMMON_EMU_ROM_H
#define EMU_COMMON_EMU_ROM_H

#include "core/checksum.h"

CORE_EXTERN_C_BEGIN

#define EMU_SHA1_HEX (2u * CORE_SHA1_SIZE + 1u)

/* Whether `data`'s SHA-1 is one of `list`'s; its SHA-1 in `hex` (lowercase, for a message). */
bool emu_rom_listed(const char *list, const uint8_t *data, size_t size, char hex[EMU_SHA1_HEX]);

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_ROM_H */
