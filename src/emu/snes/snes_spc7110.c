/*
 * emu/snes/snes_spc7110.c - The SPC7110's boards (see snes_spc7110.h).
 */
#include "emu/snes/snes_spc7110.h"

#include "emu/snes/snes_cart.h"

#include <string.h>

#define NEVER EMU_TIME_NEVER

/* The registers' indices (4800h + this). */
enum {
    R_DATA = 0x00, R_TABLE = 0x01, R_INDEX = 0x04, R_LENGTH = 0x05, R_STRIDE = 0x07,
    R_COUNTER = 0x09, R_DCU_MODE = 0x0B, R_DCU_STATUS = 0x0C,
    R_PORT = 0x10, R_OFFSET = 0x11, R_ADJUST = 0x14, R_PORT_STRIDE = 0x16, R_PORT_MODE = 0x18,
    R_SEEK = 0x1A,
    R_OPERAND = 0x20, R_MULTIPLIER = 0x24, R_DIVISOR = 0x26, R_RESULT = 0x28,
    R_REMAINDER = 0x2C, R_SIGNED = 0x2E, R_ALU_STATUS = 0x2F,
    R_BANK = 0x30, R_SIZE = 0x34
};

#define DCU_TIME 21u   /* master clocks: the unit's next clock, then its work */
#define MUL_TIME 31u
#define DIV_TIME 41u

/* The model's states: the most probable symbol's probability, the next after each symbol. */
static const uint8_t EVOLUTION[53][3] = {
    { 0x5A, 1, 1 },   { 0x25, 2, 6 },   { 0x11, 3, 8 },   { 0x08, 4, 10 },  { 0x03, 5, 12 },
    { 0x01, 5, 15 },  { 0x5A, 7, 7 },   { 0x3F, 8, 19 },  { 0x2C, 9, 21 },  { 0x20, 10, 22 },
    { 0x17, 11, 23 }, { 0x11, 12, 25 }, { 0x0C, 13, 26 }, { 0x09, 14, 28 }, { 0x07, 15, 29 },
    { 0x05, 16, 31 }, { 0x04, 17, 32 }, { 0x03, 18, 34 }, { 0x02, 5, 35 },  { 0x5A, 20, 20 },
    { 0x48, 21, 39 }, { 0x3A, 22, 40 }, { 0x2E, 23, 42 }, { 0x26, 24, 44 }, { 0x1F, 25, 45 },
    { 0x19, 26, 46 }, { 0x15, 27, 25 }, { 0x11, 28, 26 }, { 0x0E, 29, 26 }, { 0x0B, 30, 27 },
    { 0x09, 31, 28 }, { 0x08, 32, 29 }, { 0x07, 33, 30 }, { 0x05, 34, 31 }, { 0x04, 35, 33 },
    { 0x04, 36, 33 }, { 0x03, 37, 34 }, { 0x02, 38, 35 }, { 0x02, 5, 36 },  { 0x58, 40, 39 },
    { 0x4D, 41, 47 }, { 0x43, 42, 48 }, { 0x3B, 43, 49 }, { 0x34, 44, 50 }, { 0x2E, 45, 51 },
    { 0x29, 46, 44 }, { 0x25, 24, 45 }, { 0x56, 48, 47 }, { 0x4F, 49, 47 }, { 0x47, 50, 48 },
    { 0x41, 51, 49 }, { 0x3C, 52, 50 }, { 0x37, 43, 51 },
};

#define HALF 0x55u
#define MAX  0xFFu

static uint32_t reg24(const SnesSpc7110 *s, unsigned at)
{
    return s->r[at] | (uint32_t)s->r[at + 1u] << 8 | (uint32_t)s->r[at + 2u] << 16;
}

static uint16_t reg16(const SnesSpc7110 *s, unsigned at)
{
    return (uint16_t)(s->r[at] | s->r[at + 1u] << 8);
}

static void set16(SnesSpc7110 *s, unsigned at, uint32_t value)
{
    s->r[at] = (uint8_t)value;
    s->r[at + 1u] = (uint8_t)(value >> 8);
}

/* The data port's offset: 23 bits. */
static void set_offset(SnesSpc7110 *s, uint32_t value)
{
    set16(s, R_OFFSET, value);
    s->r[R_OFFSET + 2u] = (uint8_t)(value >> 16 & 0x7Fu);
}

/* ---- The data ROM ----------------------------------------------------------------------- */

/* Its offset at `address` by 4834h's size; -1 where it reads 0. */
static int64_t data_offset(const SnesSpc7110 *s, uint32_t address)
{
    unsigned size = s->r[R_SIZE] & 3u;
    if (size != 3u && (address & 0x400000u)) {
        return -1;
    }
    return emu_rom_mirror(address & ((0x100000u << size) - 1u), s->data_size);
}

static uint8_t data_read(const SnesSpc7110 *s, uint32_t address)
{
    int64_t at = data_offset(s, address & 0xFFFFFFu);
    return at < 0 || s->data_size == 0 ? 0 : s->data[at];
}

/* ---- The decompressor ------------------------------------------------------------------- */

/* The inverse Morton transform: the packed pixels' odd bits low, their even bits high. */
static uint32_t deinterleave(uint64_t data, unsigned bits)
{
    data &= (1ull << bits) - 1u;
    data = 0x5555555555555555ull & (data << bits | data >> 1);
    data = 0x3333333333333333ull & (data | data >> 1);
    data = 0x0F0F0F0F0F0F0F0Full & (data | data >> 2);
    data = 0x00FF00FF00FF00FFull & (data | data >> 4);
    data = 0x0000FFFF0000FFFFull & (data | data >> 8);
    return (uint32_t)(data | data >> 16);
}

/* The list with `nibble` moved to its front. */
static uint64_t move_to_front(uint64_t list, unsigned nibble)
{
    uint64_t mask = ~(uint64_t)15;
    unsigned n;
    for (n = 0; n < 64u; n += 4u, mask <<= 4) {
        if ((list >> n & 15u) == nibble) {
            return (list & mask) + (list << 4 & ~mask) + nibble;
        }
    }
    return list;
}

static uint8_t next_input(const SnesSpc7110 *s, SnesSpc7110Decoder *d)
{
    return data_read(s, d->offset++);
}

static void decoder_start(const SnesSpc7110 *s, SnesSpc7110Decoder *d, unsigned mode,
                          uint32_t origin)
{
    memset(d->prediction, 0, sizeof d->prediction);
    memset(d->swap, 0, sizeof d->swap);
    d->bpp = 1u << mode;
    d->offset = origin;
    d->bits = 8;
    d->range = MAX + 1u;
    d->input = next_input(s, d);
    d->input = (uint16_t)(d->input << 8 | next_input(s, d));
    d->output = 0;
    d->pixels = 0;
    d->colormap = 0xFEDCBA9876543210ull;
}

/* One plane's bit of a pixel: the arithmetic decoder in context `set`, `node`. */
static void decode_bit(const SnesSpc7110 *s, SnesSpc7110Decoder *d, unsigned set, unsigned node)
{
    uint8_t *prediction = &d->prediction[set][node], *swap = &d->swap[set][node];
    const uint8_t *model = EVOLUTION[*prediction];
    uint8_t lps_offset = (uint8_t)(d->range - model[0]);
    unsigned symbol = d->input >= (unsigned)(lps_offset << 8);
    d->output = (uint8_t)(d->output << 1 | (symbol ^ *swap));
    if (symbol == 0) {
        d->range = lps_offset;
    } else {
        d->range = (uint16_t)(d->range - lps_offset);
        d->input = (uint16_t)(d->input - (lps_offset << 8));
    }
    while (d->range <= MAX / 2u) {
        *prediction = model[1u + symbol];
        d->range = (uint16_t)(d->range << 1);
        d->input = (uint16_t)(d->input << 1);
        if (--d->bits == 0) {
            d->bits = 8;
            d->input = (uint16_t)(d->input + next_input(s, d));
        }
    }
    if (symbol == 1u && model[0] > HALF) {
        *swap ^= 1u;
    }
}

/* Eight pixels: `result` their planes. */
static void decode(const SnesSpc7110 *s, SnesSpc7110Decoder *d)
{
    unsigned pixel, plane;
    for (pixel = 0; pixel < 8u; pixel++) {
        uint64_t map = d->colormap;
        unsigned diff = 0, index;
        if (d->bpp > 1u) {
            unsigned pa = d->bpp == 2u ? (unsigned)(d->pixels >> 2 & 3u)
                                       : (unsigned)(d->pixels & 15u);
            unsigned pb = d->bpp == 2u ? (unsigned)(d->pixels >> 14 & 3u)
                                       : (unsigned)(d->pixels >> 28 & 15u);
            unsigned pc = d->bpp == 2u ? (unsigned)(d->pixels >> 16 & 3u)
                                       : (unsigned)(d->pixels >> 32 & 15u);
            if (pa != pb || pb != pc) {
                unsigned match = pa ^ pb ^ pc;
                diff = 4;
                if ((match ^ pc) == 0) {
                    diff = 3;
                }
                if ((match ^ pb) == 0) {
                    diff = 2;
                }
                if ((match ^ pa) == 0) {
                    diff = 1;
                }
            }
            d->colormap = move_to_front(d->colormap, pa);
            map = move_to_front(map, pc);
            map = move_to_front(map, pb);
            map = move_to_front(map, pa);
        }
        for (plane = 0; plane < d->bpp; plane++) {
            unsigned bit = d->bpp > 1u ? 1u << plane : 1u << (pixel & 3u);
            unsigned history = (bit - 1u) & d->output, set = 0;
            if (d->bpp == 1u) {
                set = pixel >= 4u;
            }
            if (d->bpp == 2u) {
                set = diff;
            }
            if (plane >= 2u && history <= 1u) {
                set = diff;
            }
            decode_bit(s, d, set, bit + history - 1u);
        }
        index = d->output & ((1u << d->bpp) - 1u);
        if (d->bpp == 1u) {
            index ^= (unsigned)(d->pixels >> 15 & 1u);
        }
        d->pixels = d->pixels << d->bpp | (map >> (4u * index) & 15u);
    }
    if (d->bpp == 1u) {
        d->result = (uint32_t)d->pixels;
    } else if (d->bpp == 2u) {
        d->result = deinterleave(d->pixels, 16);
    } else {
        d->result = deinterleave(deinterleave(d->pixels, 32), 32);
    }
}

/* ---- The units ---------------------------------------------------------------------------- */

/* The table's entry by 4804h: the mode and the data's address. */
static void dcu_load(SnesSpc7110 *s)
{
    uint32_t at = (reg24(s, R_TABLE) & 0x7FFFFFu) + ((uint32_t)s->r[R_INDEX] << 2);
    s->dcu_mode = data_read(s, at) & 3u;
    s->dcu_address = ((uint32_t)data_read(s, at + 1u) << 16 | (uint32_t)data_read(s, at + 2u) << 8 |
                      data_read(s, at + 3u)) & 0x7FFFFFu;
}

static void dcu_begin(SnesSpc7110 *s)
{
    unsigned seek;
    if (s->dcu_mode == 3u) {
        return;
    }
    decoder_start(s, &s->decoder, s->dcu_mode, s->dcu_address);
    decode(s, &s->decoder);
    for (seek = (s->r[R_DCU_MODE] & 2u) ? reg16(s, R_LENGTH) : 0; seek > 0; seek--) {
        decode(s, &s->decoder);
    }
    s->r[R_DCU_STATUS] |= 0x80u;
    s->dcu_offset = 0;
}

/* The next byte of the tile; a tile decoded when one starts. */
static uint8_t dcu_read(SnesSpc7110 *s)
{
    SnesSpc7110Decoder *d = &s->decoder;
    uint8_t value;
    if (!(s->r[R_DCU_STATUS] & 0x80u)) {
        return 0;
    }
    if (s->dcu_offset == 0) {
        unsigned row, seek;
        for (row = 0; row < 8u; row++) {
            if (d->bpp == 1u) {
                s->tile[row] = (uint8_t)d->result;
            } else {
                s->tile[row * 2u] = (uint8_t)d->result;
                s->tile[row * 2u + 1u] = (uint8_t)(d->result >> 8);
                if (d->bpp == 4u) {
                    s->tile[row * 2u + 16u] = (uint8_t)(d->result >> 16);
                    s->tile[row * 2u + 17u] = (uint8_t)(d->result >> 24);
                }
            }
            seek = (s->r[R_DCU_MODE] & 1u) ? s->r[R_STRIDE] : 1u;
            for (; seek > 0; seek--) {
                decode(s, d);
            }
        }
    }
    value = s->tile[s->dcu_offset++];
    s->dcu_offset &= 8u * d->bpp - 1u;
    return value;
}

static void port_read(SnesSpc7110 *s)
{
    uint32_t adjust = (s->r[R_PORT_MODE] & 2u) ? reg16(s, R_ADJUST) : 0;
    if (s->r[R_PORT_MODE] & 8u) {
        adjust = (uint32_t)(int32_t)(int16_t)adjust;
    }
    s->r[R_PORT] = data_read(s, reg24(s, R_OFFSET) + adjust);
}

static uint32_t port_adjust(const SnesSpc7110 *s)
{
    uint32_t adjust = reg16(s, R_ADJUST);
    return (s->r[R_PORT_MODE] & 8u) ? (uint32_t)(int32_t)(int16_t)adjust : adjust;
}

/* 4810h read: the offset (or the adjust) on by the stride. */
static void port_step(SnesSpc7110 *s)
{
    uint32_t stride = (s->r[R_PORT_MODE] & 1u) ? reg16(s, R_PORT_STRIDE) : 1u;
    if (s->r[R_PORT_MODE] & 4u) {
        stride = (uint32_t)(int32_t)(int16_t)stride;
    }
    if (s->r[R_PORT_MODE] & 16u) {
        set16(s, R_ADJUST, port_adjust(s) + stride);
    } else {
        set_offset(s, reg24(s, R_OFFSET) + stride);
    }
    port_read(s);
}

/* 4814h, 4815h written or 481Ah read (`which` 1-3): the offset on by the adjust when
 * 4818h's bits 5-6 say so. */
static void port_seek(SnesSpc7110 *s, unsigned which)
{
    if ((unsigned)(s->r[R_PORT_MODE] >> 5) == which) {
        set_offset(s, reg24(s, R_OFFSET) + port_adjust(s));
        port_read(s);
    }
}

static void multiply(SnesSpc7110 *s)
{
    uint32_t result;
    if (s->r[R_SIGNED] & 1u) {
        result = (uint32_t)((int32_t)(int16_t)reg16(s, R_MULTIPLIER) *
                            (int32_t)(int16_t)reg16(s, R_OPERAND));
    } else {
        result = (uint32_t)reg16(s, R_MULTIPLIER) * reg16(s, R_OPERAND);
    }
    set16(s, R_RESULT, result);
    set16(s, R_RESULT + 2u, result >> 16);
    s->r[R_ALU_STATUS] &= 0x7Fu;
}

static void divide(SnesSpc7110 *s)
{
    uint32_t dividend = reg24(s, R_OPERAND) | (uint32_t)s->r[R_OPERAND + 3u] << 24;
    uint16_t divisor = reg16(s, R_DIVISOR);
    uint32_t quotient = 0, remainder = dividend;
    if (s->r[R_SIGNED] & 1u) {
        int32_t a = (int32_t)dividend, b = (int16_t)divisor;
        if (b != 0 && !(a == INT32_MIN && b == -1)) {
            quotient = (uint32_t)(a / b);
            remainder = (uint32_t)(a % b);
        } else if (b == -1) {
            quotient = (uint32_t)a;
            remainder = 0;
        }
    } else if (divisor != 0) {
        quotient = dividend / divisor;
        remainder = dividend % divisor;
    }
    set16(s, R_RESULT, quotient);
    set16(s, R_RESULT + 2u, quotient >> 16);
    set16(s, R_REMAINDER, remainder);
    s->r[R_ALU_STATUS] &= 0x7Fu;
}

/* The units' work done by `now`. */
static void service(SnesSpc7110 *s, EmuTime now)
{
    if (s->dcu_at <= now) {
        s->dcu_at = NEVER;
        dcu_begin(s);
    }
    if (s->mul_at <= now) {
        s->mul_at = NEVER;
        multiply(s);
    }
    if (s->div_at <= now) {
        s->div_at = NEVER;
        divide(s);
    }
}

/* ---- The board ---------------------------------------------------------------------------- */

void snes_spc7110_init(SnesSpc7110 *s, const uint8_t *rom, uint32_t data_size, uint8_t *ram,
                       uint32_t ram_size)
{
    memset(s, 0, sizeof *s);
    s->program = rom;
    s->program_size = SNES_SPC7110_PROGRAM;
    s->data = rom + SNES_SPC7110_PROGRAM;
    s->data_size = data_size;
    s->ram = ram_size != 0 ? ram : NULL;
    s->ram_size = ram_size;
    snes_spc7110_reset(s);
}

void snes_spc7110_reset(SnesSpc7110 *s)
{
    memset(s->r, 0, sizeof s->r);
    s->r[R_BANK + 2u] = 1;
    s->r[R_BANK + 3u] = 2;
    s->dcu_mode = 0;
    s->dcu_address = 0;
    s->dcu_offset = 0;
    s->dcu_at = s->mul_at = s->div_at = NEVER;
    s->map_changed = true;
}

uint8_t snes_spc7110_read(SnesSpc7110 *s, unsigned reg, uint8_t bus, EmuTime now)
{
    uint8_t value;
    reg &= 0x3Fu;
    service(s, now);
    switch (reg) {
    case R_DATA:
        set16(s, R_COUNTER, reg16(s, R_COUNTER) - 1u);
        return dcu_read(s);
    case 0x08: return 0;
    case R_PORT:
        value = s->r[R_PORT];
        port_step(s);
        return value;
    case R_SEEK:
        port_seek(s, 3);
        return 0;
    default:
        if (reg <= 0x0Cu || (reg >= 0x11u && reg <= 0x18u) || (reg >= 0x20u && reg <= R_SIZE)) {
            return s->r[reg];
        }
        return bus;
    }
}

void snes_spc7110_write(SnesSpc7110 *s, unsigned reg, uint8_t value, EmuTime now)
{
    reg &= 0x3Fu;
    service(s, now);
    switch (reg) {
    case 0x01: case 0x02: case 0x05: case 0x07: case 0x09: case 0x0A:
    case 0x11: case 0x12: case 0x16: case 0x17:
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x26:
        s->r[reg] = value;
        break;
    case 0x03: s->r[reg] = value & 0x7Fu; break;
    case R_INDEX: s->r[reg] = value; dcu_load(s); break;
    case 0x06:
        s->r[reg] = value;
        s->r[R_DCU_STATUS] &= 0x7Fu;
        s->dcu_at = now + DCU_TIME;
        break;
    case R_DCU_MODE: s->r[reg] = value & 3u; break;
    case 0x13: s->r[reg] = value & 0x7Fu; port_read(s); break;
    case 0x14: s->r[reg] = value; port_seek(s, 1); break;
    case 0x15:
        s->r[reg] = value;
        if (s->r[R_PORT_MODE] & 2u) {
            port_read(s);
        }
        port_seek(s, 2);
        break;
    case R_PORT_MODE: s->r[reg] = value & 0x7Fu; port_read(s); break;
    case 0x25:
        s->r[reg] = value;
        s->r[R_ALU_STATUS] |= 0x81u;
        s->mul_at = now + MUL_TIME;
        break;
    case 0x27:
        s->r[reg] = value;
        s->r[R_ALU_STATUS] |= 0x80u;
        s->div_at = now + DIV_TIME;
        break;
    case R_SIGNED: s->r[reg] = value & 1u; break;
    case R_BANK: s->r[reg] = value & 0x87u; s->map_changed = true; break;
    case 0x31: case 0x32: case 0x33: case R_SIZE:
        s->r[reg] = value & 7u;
        s->map_changed = true;
        break;
    default: break;
    }
}

uint8_t snes_spc7110_read_ram(const SnesSpc7110 *s, uint32_t offset)
{
    if (!(s->r[R_BANK] & 0x80u) || s->ram == NULL) {
        return 0;
    }
    return s->ram[emu_rom_mirror(offset, s->ram_size)];
}

void snes_spc7110_write_ram(SnesSpc7110 *s, uint32_t offset, uint8_t value)
{
    if ((s->r[R_BANK] & 0x80u) && s->ram != NULL) {
        s->ram[emu_rom_mirror(offset, s->ram_size)] = value;
    }
}

/* The ROM's byte at `address`: -1 the data ROM's zeros; else its index in `*rom`. */
static int64_t rom_index(const SnesSpc7110 *s, uint32_t address, const uint8_t **rom)
{
    uint32_t a = address & 0x3FFFFFu, low = a & 0xFFFFFu;
    unsigned window = a >> 20;
    if (window == 0 || (window == 1u && (s->r[R_SIZE] & 4u))) {
        *rom = s->program;
        return emu_rom_mirror(window << 20 | low, s->program_size);
    }
    *rom = s->data;
    if (s->data_size == 0) {
        return -1;
    }
    return data_offset(s, (uint32_t)(s->r[R_BANK + window] & 7u) << 20 | low);
}

const uint8_t *snes_spc7110_rom_page(const SnesSpc7110 *s, uint32_t address)
{
    const uint8_t *rom;
    int64_t at = rom_index(s, address & ~(uint32_t)0xFFFu, &rom);
    return at < 0 ? NULL : rom + at;
}

uint8_t snes_spc7110_read_rom(const SnesSpc7110 *s, uint32_t address)
{
    const uint8_t *rom;
    int64_t at = rom_index(s, address, &rom);
    return at < 0 ? 0 : rom[at];
}
