/*
 * emu/snes/snes_pad.c - The SNES's controller ports and the auto-read (see snes_pad.h).
 */
#include "snes_pad.h"

#include <string.h>

#define EDGE_CYCLES 128u   /* the auto-read's divider: an edge each */
#define DONE        34u    /* `step` past the last edge (33: the sixteenth bit written) */

#define BIT(b) (1u << (b))

/* ---- The devices (a row each) ---------------------------------------------------------- */

typedef struct DeviceOps {
    void    (*latch)(SnesPort *port, bool on);
    uint8_t (*data)(SnesPort *port);   /* the two data lines, the next bit shifted */
} DeviceOps;

static void none_latch(SnesPort *port, bool on)
{
    CORE_UNUSED(port);
    CORE_UNUSED(on);
}

static uint8_t none_data(SnesPort *port)
{
    CORE_UNUSED(port);
    return 0;
}

/* A pair of opposite directions as the latch takes them (the pad's cross cannot press both;
 * a keyboard can): both held, the one pressed last (the two swapped when the second came),
 * until one is let go. */
static void resolve(uint16_t held, unsigned first, bool *both, uint16_t *ways)
{
    uint16_t pair = (uint16_t)(BIT(first) | BIT(first + 1u)), w = *ways & pair;
    if ((held & pair) != pair) {
        *both = false;
        w = held & pair;
    } else if (!*both) {
        *both = true;
        w = (uint16_t)((w >> 1 | w << 1) & pair);
    }
    *ways = (uint16_t)((*ways & ~pair) | w);
}

static void pad_latch(SnesPort *port, bool on)
{
    if (port->latched == on) {
        return;
    }
    port->latched = on;
    port->count = 0;
    if (!on) {   /* the buttons taken as the latch falls */
        uint16_t ways = (uint16_t)(0xFu << SNES_PAD_UP);
        resolve(port->held, SNES_PAD_UP, &port->up_down, &port->ways);
        resolve(port->held, SNES_PAD_LEFT, &port->left_right, &port->ways);
        port->shifted = (uint16_t)((port->held & 0x0FFFu & ~ways) | port->ways);
    }
}

static uint8_t pad_data(SnesPort *port)
{
    if (port->latched) {
        return (uint8_t)(port->held & 1u);
    }
    if (port->count >= 16u) {
        return 1;
    }
    return (uint8_t)((port->shifted >> port->count++) & 1u);
}

static const DeviceOps DEVICES[SNES_PORT_DEVICES] = {
    { none_latch, none_data },
    { pad_latch, pad_data },
};

/* ---- The ports ------------------------------------------------------------------------- */

static void latch_ports(SnesPads *p)
{
    bool on = p->cpu_latch || p->auto_latch;
    unsigned i;
    for (i = 0; i < SNES_PORTS; i++) {
        DEVICES[p->port[i].device].latch(&p->port[i], on);
    }
}

void snes_pads_init(SnesPads *p)
{
    memset(p, 0, sizeof *p);
    p->step = DONE;
}

void snes_pads_reset(SnesPads *p)
{
    SnesPort ports[SNES_PORTS];
    unsigned i;
    memcpy(ports, p->port, sizeof ports);
    snes_pads_init(p);
    for (i = 0; i < SNES_PORTS; i++) {
        p->port[i].held = ports[i].held;
        snes_pads_connect(p, i, ports[i].device);
    }
}

void snes_pads_connect(SnesPads *p, unsigned port, SnesPortDevice device)
{
    SnesPort *s = &p->port[port];
    uint16_t held = s->held;
    memset(s, 0, sizeof *s);
    s->device = device;
    s->held = held;
    DEVICES[device].latch(s, p->cpu_latch || p->auto_latch);
}

void snes_pads_hold(SnesPads *p, unsigned port, uint16_t held)
{
    p->port[port].held = held;
}

uint8_t snes_pads_read(SnesPads *p, unsigned port)
{
    return DEVICES[p->port[port].device].data(&p->port[port]);
}

void snes_pads_write_latch(SnesPads *p, uint8_t value)
{
    p->cpu_latch = (value & 1u) != 0;
    latch_ports(p);
}

void snes_pads_set_poll(SnesPads *p, bool on)
{
    p->poll = on;
    if (p->step == 1u) {            /* the latch follows it until the second edge */
        p->auto_latch = on;
        latch_ports(p);
    } else if (!on && p->step >= 3u && p->step < DONE) {
        p->step = DONE;             /* stopped mid-read */
    }
}

bool snes_pads_busy(const SnesPads *p)
{
    return p->poll && p->step >= 1u && p->step < DONE;   /* edge 0 done, 33 not yet */
}

/* ---- The auto-read ----------------------------------------------------------------------- */

/* Edge `step` (0-33) of the auto-read; `step` then the next one. */
static void edge(SnesPads *p)
{
    unsigned s = p->step, i;
    if (s == 0) {                   /* the pads latched, JOY1-4 cleared */
        p->auto_latch = p->poll;
        latch_ports(p);
        if (p->poll) {
            memset(p->joy, 0, sizeof p->joy);
        }
    } else if (s == 1u) {           /* released: reading from the next edge */
        p->auto_latch = false;
        latch_ports(p);
    }
    if (s != 1u && !p->poll) {
        p->step = DONE;
        return;
    }
    if (s >= 2u) {
        if ((s & 1u) == 0) {        /* the lines read on one edge, shifted in on the next */
            for (i = 0; i < SNES_PORTS; i++) {
                p->data[i] = snes_pads_read(p, i);
            }
        } else {
            for (i = 0; i < SNES_PORTS; i++) {
                p->joy[i] = (uint16_t)(p->joy[i] << 1 | (p->data[i] & 1u));
                p->joy[i + 2u] = (uint16_t)(p->joy[i + 2u] << 1 | (p->data[i] >> 1 & 1u));
            }
        }
    }
    p->step = s + 1u;
}

void snes_pads_start(SnesPads *p, EmuTime at)
{
    p->step = 0;
    p->next = at;
}

void snes_pads_run(SnesPads *p, EmuTime now)
{
    while (p->step < DONE && p->next <= now) {
        edge(p);
        p->next += EDGE_CYCLES;
    }
}
