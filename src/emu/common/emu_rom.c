/*
 * emu/common/emu_rom.c - A ROM checked against its good dumps (see emu_rom.h).
 */
#include "emu/common/emu_rom.h"

#include <string.h>

bool emu_rom_listed(const char *list, const uint8_t *data, size_t size, char hex[EMU_SHA1_HEX])
{
    const char *at;
    core_sha1_hex(data, size, hex);
    for (at = strstr(list, hex); at != NULL; at = strstr(at + 1, hex)) {
        if ((at == list || at[-1] == ' ') && (at[40] == ' ' || at[40] == '\0')) {
            return true;
        }
    }
    return false;
}
