/*
 * emu/c64/c64_prg.c - PRG files (see c64_prg.h).
 */
#include "emu/c64/c64_prg.h"

#include <string.h>

#define KEYS_WAITING 0xC6u
#define KEY_BUFFER   0x0277u

/* A pointer of two bytes, low first. */
static void put_word(C64Machine *m, uint16_t at, uint16_t value)
{
    m->ram[at] = (uint8_t)(value & 0xFFu);
    m->ram[at + 1u] = (uint8_t)(value >> 8);
}

bool c64_prg_put(C64Machine *m, const uint8_t *data, size_t size, uint16_t *start,
                 uint16_t *end)
{
    size_t from, length;
    if (size < 3u) {
        return false;
    }
    from = data[0] | (size_t)data[1] << 8;
    length = size - 2u;
    if (from + length > C64_RAM_SIZE) {
        return false;
    }
    memcpy(m->ram + from, data + 2, length);
    *start = (uint16_t)from;
    *end = (uint16_t)(from + length);
    put_word(m, 0xAEu, *end);
    if (from == C64_BASIC_START) {
        put_word(m, 0x2Du, *end);
        put_word(m, 0x2Fu, *end);
        put_word(m, 0x31u, *end);
    }
    return true;
}

size_t c64_type(C64Machine *m, const char *codes)
{
    size_t n = 0;
    while (n < C64_KEY_BUFFER && codes[n] != '\0' && (n == 0 || codes[n - 1] != '\r')) {
        n++;
    }
    memcpy(m->ram + KEY_BUFFER, codes, n);
    m->ram[KEYS_WAITING] = (uint8_t)n;
    return n;
}

unsigned c64_typed_waiting(const C64Machine *m)
{
    return m->ram[KEYS_WAITING];
}
