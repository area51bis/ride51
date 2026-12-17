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

uint32_t emu_rom_mirror(uint32_t offset, uint32_t size)
{
    uint32_t base = 0, mask = 0x80000000u;
    if (size == 0) {
        return 0;
    }
    while (offset >= size) {
        while (!(offset & mask)) {
            mask >>= 1;
        }
        offset -= mask;
        if (size > mask) {
            size -= mask;
            base += mask;
        }
        mask >>= 1;
    }
    return base + offset;
}
