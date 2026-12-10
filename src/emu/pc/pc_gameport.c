/*
 * emu/pc/pc_gameport.c - The game port (see pc_gameport.h).
 */
#include "emu/pc/pc_gameport.h"

#include <string.h>

/* The one-shot's time: 24.2 us + 0.011 us an ohm, the potentiometer 0-100 kohm across the
 * axis (in nanoseconds: 24200 + 11 ns an ohm, 100 kohm 1.1 ms). */
static uint64_t axis_ns(int16_t axis)
{
    int64_t ohms = ((int64_t)axis + PC_GAMEPORT_AXIS_MAX) * 100000 / (2 * PC_GAMEPORT_AXIS_MAX);
    return (uint64_t)(24200 + 11 * ohms);
}

unsigned pc_gameport_axis_us(int16_t axis)
{
    return (unsigned)(axis_ns(axis) / 1000u);
}

void pc_gameport_init(PcGameport *p, uint64_t cpu_hz)
{
    memset(p, 0, sizeof *p);
    p->hz = cpu_hz;
}

void pc_gameport_reset(PcGameport *p)
{
    p->fired = 0;
}

uint8_t pc_gameport_read(const PcGameport *p, uint64_t now)
{
    uint64_t since = now - p->fired;
    uint64_t since_ns = since < p->hz / 100u ? since * 1000000000u / p->hz : 10000000u;
    uint8_t v = 0xF0;
    unsigned s;
    for (s = 0; s < PC_GAMEPORT_STICKS; s++) {
        const PcGameStick *j = &p->stick[s];
        if (!j->connected) {
            v |= (uint8_t)(3u << (s * 2));   /* never over */
            continue;
        }
        if (p->fired != 0 && since_ns < axis_ns(j->x)) {
            v |= (uint8_t)(1u << (s * 2));
        }
        if (p->fired != 0 && since_ns < axis_ns(j->y)) {
            v |= (uint8_t)(2u << (s * 2));
        }
        v &= (uint8_t)~((j->buttons & 3u) << (4 + s * 2));
    }
    return v;
}

void pc_gameport_write(PcGameport *p, uint64_t now)
{
    p->fired = now != 0 ? now : 1;   /* 0 is "never fired" */
}
