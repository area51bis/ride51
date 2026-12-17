/*
 * emu/md/md_pad.c - The pads (see md_pad.h).
 */
#include "emu/md/md_machine.h"

#define PAD_STEPS   8u           /* TH's changes the six-button pad counts, high first */
#define STEP_ZEROS  5u           /* the third low: pins 0-3 read 0 */
#define STEP_EXTRA  6u           /* the high after it: Z Y X Mode */
#define STEP_ONES   7u           /* the fourth low: pins 0-3 read 1 */

/* Its count starts again this long after TH last changed. */
static EmuTime timeout(const MdMachine *m)
{
    return m->model->master_hz * 3u / 2000u;
}

static unsigned step_at(const MdMachine *m, const MdPad *p, EmuTime now)
{
    return now - p->edge > timeout(m) ? 0u : p->step;
}

/* Pins 0-5: low where button b[i] is held. */
static uint8_t pins(unsigned held, const unsigned b[6])
{
    unsigned i, out = 0;
    for (i = 0; i < 6u; i++) {
        out |= (held & b[i]) ? 0u : 1u << i;
    }
    return (uint8_t)out;
}

uint8_t md_pad_pins(const MdMachine *m, unsigned port, bool th, EmuTime now)
{
    static const unsigned HIGH[6] = {
        MD_PAD_UP, MD_PAD_DOWN, MD_PAD_LEFT, MD_PAD_RIGHT, MD_PAD_B, MD_PAD_C
    };
    static const unsigned LOW[6] = { MD_PAD_UP, MD_PAD_DOWN, 0, 0, MD_PAD_A, MD_PAD_START };
    static const unsigned EXTRA[6] = {
        MD_PAD_Z, MD_PAD_Y, MD_PAD_X, MD_PAD_MODE, MD_PAD_B, MD_PAD_C
    };
    const MdPad *p = &m->pads[port];
    unsigned step;
    uint8_t out;
    if (p->type == MD_PAD_NONE) {
        return MD_PAD_PINS;
    }
    step = p->type == MD_PAD_SIX ? step_at(m, p, now) : 0u;
    if (th) {
        out = pins(p->held, step == STEP_EXTRA ? EXTRA : HIGH);
    } else {
        out = pins(p->held, LOW);
        out = (uint8_t)(step == STEP_ZEROS ? out & 0x30u
                        : step == STEP_ONES ? out | 0x0Fu : out & 0x33u);
    }
    return (uint8_t)(out | 0x40u);                     /* TH itself pulled up */
}

void md_pad_th(MdMachine *m, unsigned port, bool th, EmuTime now)
{
    MdPad *p = &m->pads[port];
    if (now - p->edge > timeout(m)) {
        p->step = th ? 0u : 1u;                        /* counting again */
    } else {
        p->step = (uint8_t)((p->step + 1u) % PAD_STEPS);
    }
    p->edge = now;
}

void md_machine_set_pad_type(MdMachine *m, unsigned port, MdPadType type)
{
    m->pads[port].type = (uint8_t)type;
    m->pads[port].step = 0;
}

void md_machine_set_pad(MdMachine *m, unsigned port, unsigned held)
{
    m->pads[port].held = (uint16_t)held;
}
