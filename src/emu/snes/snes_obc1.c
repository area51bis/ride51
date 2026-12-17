/*
 * emu/snes/snes_obc1.c - The OBC1's board (see snes_obc1.h).
 */
#include "emu/snes/snes_obc1.h"

#define MASK (SNES_OBC1_RAM - 1u)

static void select_base(SnesObc1 *o, uint8_t value)
{
    o->base = (value & 1u) ? 0x1800u : 0x1C00u;
}

static void select_index(SnesObc1 *o, uint8_t value)
{
    o->index = value & 0x7Fu;
    o->shift = (uint8_t)((value & 3u) << 1);
}

void snes_obc1_init(SnesObc1 *o, uint8_t *ram)
{
    o->ram = ram;
    snes_obc1_reset(o);
}

void snes_obc1_reset(SnesObc1 *o)
{
    select_base(o, o->ram[0x1FF5]);
    select_index(o, o->ram[0x1FF6]);
}

/* 1FF0h-1FF3h: the sprite's bytes; 1FF4h: the byte of its high bits; else as it is. */
static unsigned target(const SnesObc1 *o, unsigned offset)
{
    offset &= MASK;
    if (offset >= 0x1FF0u && offset <= 0x1FF3u) {
        return (o->base + ((unsigned)o->index << 2) + (offset & 3u)) & MASK;
    }
    if (offset == 0x1FF4u) {
        return (o->base + (o->index >> 2) + 0x200u) & MASK;
    }
    return offset;
}

uint8_t snes_obc1_read(const SnesObc1 *o, unsigned offset)
{
    return o->ram[target(o, offset)];
}

void snes_obc1_write(SnesObc1 *o, unsigned offset, uint8_t value)
{
    unsigned at = target(o, offset);
    offset &= MASK;
    if (offset == 0x1FF4u) {
        unsigned mask = 3u << o->shift;
        value = (uint8_t)((o->ram[at] & ~mask) | ((value << o->shift) & mask));
    } else if (offset == 0x1FF5u) {
        select_base(o, value);
    } else if (offset == 0x1FF6u) {
        select_index(o, value);
    }
    o->ram[at] = value;
}
