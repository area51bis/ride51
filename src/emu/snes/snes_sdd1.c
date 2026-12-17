/*
 * emu/snes/snes_sdd1.c - The S-DD1's board (see snes_sdd1.h).
 */
#include "emu/snes/snes_sdd1.h"

#include "emu/snes/snes_cart.h"

#include <string.h>

/* The Golomb codes' run lengths by their code word. */
static const uint8_t RUN_COUNT[256] = {
    0x00, 0x00, 0x01, 0x00, 0x03, 0x01, 0x02, 0x00, 0x07, 0x03, 0x05, 0x01, 0x06, 0x02, 0x04, 0x00,
    0x0F, 0x07, 0x0B, 0x03, 0x0D, 0x05, 0x09, 0x01, 0x0E, 0x06, 0x0A, 0x02, 0x0C, 0x04, 0x08, 0x00,
    0x1F, 0x0F, 0x17, 0x07, 0x1B, 0x0B, 0x13, 0x03, 0x1D, 0x0D, 0x15, 0x05, 0x19, 0x09, 0x11, 0x01,
    0x1E, 0x0E, 0x16, 0x06, 0x1A, 0x0A, 0x12, 0x02, 0x1C, 0x0C, 0x14, 0x04, 0x18, 0x08, 0x10, 0x00,
    0x3F, 0x1F, 0x2F, 0x0F, 0x37, 0x17, 0x27, 0x07, 0x3B, 0x1B, 0x2B, 0x0B, 0x33, 0x13, 0x23, 0x03,
    0x3D, 0x1D, 0x2D, 0x0D, 0x35, 0x15, 0x25, 0x05, 0x39, 0x19, 0x29, 0x09, 0x31, 0x11, 0x21, 0x01,
    0x3E, 0x1E, 0x2E, 0x0E, 0x36, 0x16, 0x26, 0x06, 0x3A, 0x1A, 0x2A, 0x0A, 0x32, 0x12, 0x22, 0x02,
    0x3C, 0x1C, 0x2C, 0x0C, 0x34, 0x14, 0x24, 0x04, 0x38, 0x18, 0x28, 0x08, 0x30, 0x10, 0x20, 0x00,
    0x7F, 0x3F, 0x5F, 0x1F, 0x6F, 0x2F, 0x4F, 0x0F, 0x77, 0x37, 0x57, 0x17, 0x67, 0x27, 0x47, 0x07,
    0x7B, 0x3B, 0x5B, 0x1B, 0x6B, 0x2B, 0x4B, 0x0B, 0x73, 0x33, 0x53, 0x13, 0x63, 0x23, 0x43, 0x03,
    0x7D, 0x3D, 0x5D, 0x1D, 0x6D, 0x2D, 0x4D, 0x0D, 0x75, 0x35, 0x55, 0x15, 0x65, 0x25, 0x45, 0x05,
    0x79, 0x39, 0x59, 0x19, 0x69, 0x29, 0x49, 0x09, 0x71, 0x31, 0x51, 0x11, 0x61, 0x21, 0x41, 0x01,
    0x7E, 0x3E, 0x5E, 0x1E, 0x6E, 0x2E, 0x4E, 0x0E, 0x76, 0x36, 0x56, 0x16, 0x66, 0x26, 0x46, 0x06,
    0x7A, 0x3A, 0x5A, 0x1A, 0x6A, 0x2A, 0x4A, 0x0A, 0x72, 0x32, 0x52, 0x12, 0x62, 0x22, 0x42, 0x02,
    0x7C, 0x3C, 0x5C, 0x1C, 0x6C, 0x2C, 0x4C, 0x0C, 0x74, 0x34, 0x54, 0x14, 0x64, 0x24, 0x44, 0x04,
    0x78, 0x38, 0x58, 0x18, 0x68, 0x28, 0x48, 0x08, 0x70, 0x30, 0x50, 0x10, 0x60, 0x20, 0x40, 0x00,
};

/* The probability estimation's states: the bit generator, the next state after the most
 * probable bit's run and after the less probable bit. */
static const uint8_t EVOLUTION[33][3] = {
    { 0, 25, 25 }, { 0, 2, 1 },   { 0, 3, 1 },   { 0, 4, 2 },   { 0, 5, 3 },   { 1, 6, 4 },
    { 1, 7, 5 },   { 1, 8, 6 },   { 1, 9, 7 },   { 2, 10, 8 },  { 2, 11, 9 },  { 2, 12, 10 },
    { 2, 13, 11 }, { 3, 14, 12 }, { 3, 15, 13 }, { 3, 16, 14 }, { 3, 17, 15 }, { 4, 18, 16 },
    { 4, 19, 17 }, { 5, 20, 18 }, { 5, 21, 19 }, { 6, 22, 20 }, { 6, 23, 21 }, { 7, 24, 22 },
    { 7, 24, 23 }, { 0, 26, 1 },  { 1, 27, 2 },  { 2, 28, 4 },  { 3, 29, 8 },  { 4, 30, 12 },
    { 5, 31, 16 }, { 6, 32, 18 }, { 7, 24, 22 },
};

/* The context's bits by the context bits' mode: the previous bits' mask above bit 0's, and
 * bit 0's (and 1's). */
static const uint16_t CONTEXT_HIGH[4] = { 0x01C0u, 0x0180u, 0x00C0u, 0x0180u };
static const uint16_t CONTEXT_LOW[4] = { 0x0001u, 0x0001u, 0x0001u, 0x0003u };

uint32_t snes_sdd1_rom_offset(const SnesSdd1 *s, uint32_t address)
{
    uint32_t offset;
    if (address & 0x400000u) {   /* C0h-FFh: the windows */
        offset = (uint32_t)(s->bank[(address >> 20) & 3u] & 15u) << 20 | (address & 0xFFFFFu);
    } else {
        if ((address & 0x200000u) && (s->bank[(address & 0x800000u) ? 3 : 1] & 0x80u)) {
            address &= ~0x200000u;
        }
        offset = (address & 0x3F0000u) >> 1 | (address & 0x7FFFu);
    }
    return emu_rom_mirror(offset, s->rom_size);
}

static uint8_t window(const SnesSdd1 *s, uint32_t address)
{
    return s->rom[snes_sdd1_rom_offset(s, 0xC00000u | (address & 0x3FFFFFu))];
}

/* ---- The decompressor ----------------------------------------------------------------- */

static uint8_t code_word(const SnesSdd1 *s, SnesSdd1Decoder *d, unsigned length)
{
    uint8_t word = (uint8_t)(window(s, d->offset) << d->bits);
    d->bits++;
    if (word & 0x80u) {
        word = (uint8_t)(word | window(s, d->offset + 1u) >> (9u - d->bits));
        d->bits += length;
    }
    if (d->bits & 8u) {
        d->offset++;
        d->bits &= 7u;
    }
    return word;
}

/* Bit generator `n`'s next bit; `end` its run's last. */
static unsigned generator_bit(const SnesSdd1 *s, SnesSdd1Decoder *d, unsigned n, bool *end)
{
    unsigned bit;
    if (d->mps[n] == 0 && !d->lps[n]) {
        uint8_t word = code_word(s, d, n);
        if (word & 0x80u) {
            d->lps[n] = true;
            d->mps[n] = RUN_COUNT[word >> (n ^ 7u)];
        } else {
            d->mps[n] = (uint8_t)(1u << n);
        }
    }
    if (d->mps[n] != 0) {
        bit = 0;
        d->mps[n]--;
    } else {
        bit = 1;
        d->lps[n] = false;
    }
    *end = d->mps[n] == 0 && !d->lps[n];
    return bit;
}

static unsigned estimated_bit(const SnesSdd1 *s, SnesSdd1Decoder *d, unsigned context)
{
    uint8_t status = d->status[context], sense = d->sense[context];
    const uint8_t *state = EVOLUTION[status];
    bool end;
    unsigned bit = generator_bit(s, d, state[0], &end);
    if (end) {
        if (bit) {
            if (!(status & 0xFEu)) {
                d->sense[context] ^= 1u;
            }
            d->status[context] = state[2];
        } else {
            d->status[context] = state[1];
        }
    }
    return bit ^ sense;
}

static unsigned model_bit(const SnesSdd1 *s, SnesSdd1Decoder *d)
{
    uint16_t *bits;
    unsigned context, bit;
    switch (d->planes) {
    case 0x00: d->plane ^= 1u; break;
    case 0x40:
        d->plane ^= 1u;
        if (!(d->bit_number & 0x7Fu)) {
            d->plane = (uint8_t)((d->plane + 2u) & 7u);
        }
        break;
    case 0x80:
        d->plane ^= 1u;
        if (!(d->bit_number & 0x7Fu)) {
            d->plane ^= 2u;
        }
        break;
    default: d->plane = d->bit_number & 7u; break;
    }
    bits = &d->previous[d->plane];
    context = (d->plane & 1u) << 4 | (*bits & CONTEXT_HIGH[d->context_bits >> 4]) >> 5 |
              (*bits & CONTEXT_LOW[d->context_bits >> 4]);
    bit = estimated_bit(s, d, context);
    *bits = (uint16_t)(*bits << 1 | bit);
    d->bit_number++;
    return bit;
}

static void decoder_start(const SnesSdd1 *s, SnesSdd1Decoder *d, uint32_t offset)
{
    static const uint8_t FIRST_PLANE[4] = { 1, 7, 3, 0 };
    uint8_t header = window(s, offset);
    memset(d, 0, sizeof *d);
    d->offset = offset;
    d->bits = 4;
    d->planes = header & 0xC0u;
    d->context_bits = header & 0x30u;
    d->plane = FIRST_PLANE[d->planes >> 6];
    d->r0 = 1;
}

/* The next byte: two bitplanes' (2, 4 or 8 bits a pixel: the second's byte the next time),
 * or a pixel's eight bits (mode 3). */
static uint8_t decoder_byte(const SnesSdd1 *s, SnesSdd1Decoder *d)
{
    if (d->planes == 0xC0u) {
        for (d->r0 = 1, d->r1 = 0; d->r0 != 0; d->r0 = (uint8_t)(d->r0 << 1)) {
            if (model_bit(s, d)) {
                d->r1 |= d->r0;
            }
        }
        return d->r1;
    }
    if (d->r0 == 0) {
        d->r0 = 0xFF;
        return d->r2;
    }
    for (d->r0 = 0x80, d->r1 = 0, d->r2 = 0; d->r0 != 0; d->r0 >>= 1) {
        if (model_bit(s, d)) {
            d->r1 |= d->r0;
        }
        if (model_bit(s, d)) {
            d->r2 |= d->r0;
        }
    }
    return d->r1;
}

/* ---- The board ----------------------------------------------------------------------- */

void snes_sdd1_init(SnesSdd1 *s, const uint8_t *rom, uint32_t rom_size)
{
    memset(s, 0, sizeof *s);
    s->rom = rom;
    s->rom_size = rom_size;
    snes_sdd1_reset(s);
}

void snes_sdd1_reset(SnesSdd1 *s)
{
    unsigned i;
    s->enable = s->transfer = 0;
    for (i = 0; i < 4u; i++) {
        s->bank[i] = (uint8_t)i;
    }
    s->streaming = false;
    s->left = 0;
}

uint8_t snes_sdd1_read_register(const SnesSdd1 *s, unsigned reg)
{
    reg &= 15u;
    switch (reg) {
    case 0: return s->enable;
    case 1: return s->transfer;
    case 4: case 5: case 6: case 7: return s->bank[reg - 4u];
    default: return s->rom[emu_rom_mirror(0x4800u | reg, s->rom_size)];
    }
}

void snes_sdd1_write_register(SnesSdd1 *s, unsigned reg, uint8_t value)
{
    reg &= 15u;
    switch (reg) {
    case 0: s->enable = value; break;
    case 1: s->transfer = value; break;
    case 4: case 5: case 6: case 7: s->bank[reg - 4u] = value & 0x8Fu; break;
    default: break;
    }
}

bool snes_sdd1_armed(const SnesSdd1 *s)
{
    return (s->enable & s->transfer) != 0;
}

uint8_t snes_sdd1_read(SnesSdd1 *s, uint32_t address, int channel, unsigned count)
{
    uint8_t value;
    if (channel < 0 || !((s->enable & s->transfer) >> channel & 1u)) {
        return s->rom[snes_sdd1_rom_offset(s, address)];
    }
    if (!s->streaming) {
        decoder_start(s, &s->decoder, address);
        s->streaming = true;
        s->left = count == 0 ? 0x10000u : count;
    }
    value = decoder_byte(s, &s->decoder);
    if (--s->left == 0) {
        s->streaming = false;
        s->transfer &= (uint8_t)~(1u << channel);
    }
    return value;
}
