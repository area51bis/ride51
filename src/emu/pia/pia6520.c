/*
 * emu/pia/pia6520.c - The MOS 6520 PIA (see pia6520.h).
 */
#include "emu/pia/pia6520.h"

#include <string.h>

/* C2's modes: CR bits 3-5. */
#define C2_OUTPUT    0x20u
#define C2_MANUAL    0x10u
#define C2_LEVEL     0x08u   /* manual: its level; an input: its IRQ enabled */
#define C2_EDGE      0x10u   /* an input: rising (1) or falling (0) sets its flag */
#define C1_IRQ       0x01u
#define C1_EDGE      0x02u   /* rising (1) or falling (0) sets C1's flag */
#define C2_MODE_MASK 0x38u
#define C2_HANDSHAKE 0x20u   /* output, not manual, bit 3 clear */
#define C2_PULSE     0x28u   /* output, not manual, bit 3 set */

/* What a C2 mode written (CR bits 3-5) does to a pending rise, by side (Acid800's). */
enum { RISE_KEEP, RISE_DROP, RISE_SET, RISE_SET_IF_LOW, RISE_TO_FLAG };
typedef struct C2Write {
    uint8_t rise;
    int8_t  held_low;    /* B's C2 held low after it: 1, 0, or -1 as it was */
} C2Write;
static const C2Write C2_WRITE[2][8] = {
    {   /* A: rises seen by the rising-edge inputs only */
        { RISE_DROP, -1 }, { RISE_DROP, -1 }, { RISE_TO_FLAG, -1 }, { RISE_TO_FLAG, -1 },
        { RISE_KEEP, -1 }, { RISE_DROP, -1 }, { RISE_SET, -1 }, { RISE_KEEP, -1 },
    },
    {   /* B: low then high (the handshake between), seen by any input */
        { RISE_TO_FLAG, 0 }, { RISE_TO_FLAG, 0 }, { RISE_TO_FLAG, 0 }, { RISE_TO_FLAG, 0 },
        { RISE_DROP, -1 }, { RISE_DROP, 0 }, { RISE_DROP, 1 }, { RISE_SET_IF_LOW, 0 },
    },
};

/* C2's mode written on side `port`: its pending rise. */
static void c2_mode(PiaSide *s, unsigned port, uint8_t value)
{
    const C2Write *w = &C2_WRITE[port][(value & C2_MODE_MASK) >> 3];
    bool flag = false;
    switch (w->rise) {
    case RISE_DROP: s->c2_rise = false; break;
    case RISE_SET: s->c2_rise = true; break;
    case RISE_SET_IF_LOW: s->c2_rise = s->c2_rise || s->c2_held_low; break;
    case RISE_TO_FLAG: flag = s->c2_rise; s->c2_rise = false; break;
    default: break;
    }
    if (w->held_low >= 0) {
        s->c2_held_low = w->held_low != 0;
    }
    if (flag) {
        s->cr |= PIA_CR_IRQ2;
    }
}

void pia_reset(Pia6520 *pia)
{
    unsigned i;
    memset(pia, 0, sizeof *pia);
    for (i = 0; i < 2; i++) {
        pia->side[i].c1 = true;
        pia->side[i].c2 = true;
        pia->side[i].pulse_at = EMU_TIME_NEVER;
    }
}

static uint8_t port_value(const PiaSide *s, unsigned port, uint8_t pins)
{
    if (port == PIA_PORT_A) {
        return (uint8_t)(pins & (s->out | (uint8_t)~s->ddr));
    }
    return (uint8_t)((s->out & s->ddr) | (pins & (uint8_t)~s->ddr));
}

/* What the port's address reads: the port, or its directions. */
static uint8_t data_register(const PiaSide *s, unsigned port, uint8_t pins)
{
    return (s->cr & PIA_CR_OUTPUT) ? port_value(s, port, pins) : s->ddr;
}

/* The port's access (A's read, B's write) for C2's handshake or pulse. */
static void c2_access(PiaSide *s, EmuTime now)
{
    if ((s->cr & C2_MODE_MASK) == C2_HANDSHAKE) {
        s->c2_low = true;
    } else if ((s->cr & C2_MODE_MASK) == C2_PULSE) {
        s->pulse_at = now + 1u;
    }
}

uint8_t pia_peek(const Pia6520 *pia, unsigned reg, uint8_t pins)
{
    const PiaSide *s = &pia->side[(reg >> 1) & 1u];
    return (reg & 1u) ? s->cr : data_register(s, (reg >> 1) & 1u, pins);
}

uint8_t pia_read(Pia6520 *pia, unsigned reg, uint8_t pins, EmuTime now)
{
    unsigned port = (reg >> 1) & 1u;
    PiaSide *s = &pia->side[port];
    uint8_t value = pia_peek(pia, reg, pins);
    if (!(reg & 1u) && (s->cr & PIA_CR_OUTPUT)) {
        s->cr &= (uint8_t)~(PIA_CR_IRQ1 | PIA_CR_IRQ2);
        if (port == PIA_PORT_A) {
            c2_access(s, now);
        }
    }
    return value;
}

void pia_write(Pia6520 *pia, unsigned reg, uint8_t value, EmuTime now)
{
    unsigned port = (reg >> 1) & 1u;
    PiaSide *s = &pia->side[port];
    if (reg & 1u) {
        s->cr = (uint8_t)((s->cr & (PIA_CR_IRQ1 | PIA_CR_IRQ2)) | (value & 0x3Fu));
        if (s->cr & C2_OUTPUT) {
            s->cr &= (uint8_t)~PIA_CR_IRQ2;   /* no C2 flag while it is an output */
        }
        c2_mode(s, port, value);
        s->c2_low = false;
        s->pulse_at = EMU_TIME_NEVER;
        return;
    }
    if (s->cr & PIA_CR_OUTPUT) {
        s->out = value;
        if (port == PIA_PORT_B) {
            c2_access(s, now);
        }
    } else {
        s->ddr = value;
    }
}

uint8_t pia_port_out(const Pia6520 *pia, unsigned port)
{
    const PiaSide *s = &pia->side[port];
    return (uint8_t)((s->out & s->ddr) | (uint8_t)~s->ddr);
}

void pia_set_line(Pia6520 *pia, unsigned port, bool c2, bool high)
{
    PiaSide *s = &pia->side[port];
    if (!c2) {
        bool active = high != s->c1 && high == ((s->cr & C1_EDGE) != 0);
        s->c1 = high;
        if (active) {
            s->cr |= PIA_CR_IRQ1;
            if ((s->cr & C2_MODE_MASK) == C2_HANDSHAKE) {
                s->c2_low = false;
            }
        }
        return;
    }
    if (high != s->c2 && !(s->cr & C2_OUTPUT) && high == ((s->cr & C2_EDGE) != 0)) {
        s->cr |= PIA_CR_IRQ2;
    }
    s->c2 = high;
}

bool pia_c2_out(const Pia6520 *pia, unsigned port, EmuTime now)
{
    const PiaSide *s = &pia->side[port];
    if (!(s->cr & C2_OUTPUT)) {
        return true;
    }
    if (s->cr & C2_MANUAL) {
        return (s->cr & C2_LEVEL) != 0;
    }
    if (s->cr & C2_LEVEL) {   /* the pulse: low in the cycle after the access */
        return now != s->pulse_at;
    }
    return !s->c2_low;
}

bool pia_irq(const Pia6520 *pia, unsigned port)
{
    uint8_t cr = pia->side[port].cr;
    return ((cr & PIA_CR_IRQ1) && (cr & C1_IRQ)) ||
           ((cr & PIA_CR_IRQ2) && (cr & (C2_OUTPUT | C2_LEVEL)) == C2_LEVEL);
}
