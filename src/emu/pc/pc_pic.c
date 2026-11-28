/*
 * emu/pc/pc_pic.c - The 8259A interrupt controllers.
 */
#include "emu/pc/pc_pic.h"

#include "core/assert.h"

#include <string.h>

#define MASTER 0
#define SLAVE  1
#define CASCADE_IR 2
#define NONE   8

/* The IR in `bits` with the highest priority (the one after `lowest`),
 * or NONE. */
static unsigned highest(const PcPicChip *c, uint8_t bits)
{
    unsigned i;
    for (i = 1; i <= 8; i++) {
        unsigned ir = (c->lowest + i) & 7;
        if (bits & (1u << ir)) {
            return ir;
        }
    }
    return NONE;
}

/* Priority rank of `ir`: 0 is the highest. */
static unsigned rank(const PcPicChip *c, unsigned ir)
{
    return (ir - c->lowest - 1) & 7;
}

/* The request this chip would send to the CPU, or NONE. */
static unsigned pending(const PcPicChip *c)
{
    uint8_t in_service = c->special_mask ? (uint8_t)(c->isr & ~c->imr) : c->isr;
    unsigned req = highest(c, (uint8_t)(c->irr & ~c->imr & ~(c->special_mask ? c->isr : 0)));
    unsigned busy = highest(c, in_service);
    if (req == NONE) {
        return NONE;
    }
    if (c->special_mask) {
        return req;   /* any request not in service, whatever its priority */
    }
    return busy == NONE || rank(c, req) < rank(c, busy) ? req : NONE;
}

static void set_line(PcPicChip *c, unsigned ir, bool level)
{
    uint8_t bit = (uint8_t)(1u << ir);
    if (level) {
        if (!(c->lines & bit) || c->level) {
            c->irr |= bit;   /* a rising edge, or a high level */
        }
        c->lines |= bit;
    } else {
        c->lines &= (uint8_t)~bit;
        c->irr &= (uint8_t)~bit;   /* the request is withdrawn */
    }
}

/* Recomputes the slave's output (the master's IR2) and the master's. */
static void update(PcPic *p)
{
    PcPicChip *m = &p->chip[MASTER];
    set_line(m, CASCADE_IR, pending(&p->chip[SLAVE]) != NONE);
    p->intr(p->user, pending(m) != NONE);
}

void pc_pic_init(PcPic *p, void (*intr)(void *user, bool asserted), void *user)
{
    CORE_ASSERT(intr != NULL);
    memset(p, 0, sizeof(*p));
    p->intr = intr;
    p->user = user;
    pc_pic_reset(p);
}

void pc_pic_reset(PcPic *p)
{
    unsigned i;
    for (i = 0; i < 2; i++) {
        PcPicChip *c = &p->chip[i];
        uint8_t lines = c->lines;
        memset(c, 0, sizeof(*c));
        c->lines = lines;
        c->lowest = 7;
        c->imr = 0xFF;   /* nothing gets through before the BIOS sets it up */
    }
    update(p);
}

void pc_pic_set_irq(PcPic *p, unsigned irq, bool level)
{
    CORE_ASSERT(irq < 16);
    set_line(&p->chip[irq >> 3], irq & 7, level);
    update(p);
}

/* Takes the request `ir` of chip `c` into service. */
static void take(PcPicChip *c, unsigned ir)
{
    uint8_t bit = (uint8_t)(1u << ir);
    c->irr &= (uint8_t)~bit;
    if (c->level) {
        c->irr |= c->lines & bit;   /* still requested while the level holds */
    }
    if (c->auto_eoi) {
        if (c->rotate_on_aeoi) {
            c->lowest = (uint8_t)ir;
        }
    } else {
        c->isr |= bit;
    }
}

/* Acknowledges chip `c`; NONE gives the spurious IR7. */
static uint8_t ack_chip(PcPicChip *c)
{
    unsigned ir = pending(c);
    if (ir == NONE) {
        return (uint8_t)(c->vector_base + 7);
    }
    take(c, ir);
    return (uint8_t)(c->vector_base + ir);
}

uint8_t pc_pic_ack(PcPic *p)
{
    PcPicChip *m = &p->chip[MASTER];
    unsigned ir = pending(m);
    uint8_t vector;
    if (ir == CASCADE_IR && !m->single && (m->icw3 & (1u << CASCADE_IR))) {
        take(m, ir);
        vector = ack_chip(&p->chip[SLAVE]);
        /* The slave's INT drops during the acknowledge: another request
         * of it makes a new edge on IR2. */
        m->lines &= (uint8_t)~(1u << CASCADE_IR);
    } else {
        vector = ack_chip(m);
    }
    update(p);
    return vector;
}

/* OCW2: end of interrupt and rotation (bits 7-5 R, SL, EOI; 2-0 level). */
static void ocw2(PcPicChip *c, uint8_t v)
{
    unsigned level = v & 7;
    unsigned ir;
    switch (v >> 5) {
    case 1:   /* non-specific EOI */
    case 5:   /* rotate on non-specific EOI */
        ir = highest(c, c->isr);
        if (ir != NONE) {
            c->isr &= (uint8_t)~(1u << ir);
            if ((v >> 5) == 5) {
                c->lowest = (uint8_t)ir;
            }
        }
        break;
    case 3:   /* specific EOI */
    case 7:   /* rotate on specific EOI */
        c->isr &= (uint8_t)~(1u << level);
        if ((v >> 5) == 7) {
            c->lowest = (uint8_t)level;
        }
        break;
    case 4: c->rotate_on_aeoi = true; break;
    case 0: c->rotate_on_aeoi = false; break;
    case 6: c->lowest = (uint8_t)level; break;   /* set priority */
    default: break;                              /* 2: no operation */
    }
}

/* OCW3: special mask mode, poll, which register a read gives. */
static void ocw3(PcPicChip *c, uint8_t v)
{
    if (v & 0x40) {
        c->special_mask = (v & 0x20) != 0;
    }
    if (v & 0x04) {
        c->poll = true;
    }
    if (v & 0x02) {
        c->read_isr = (v & 0x01) != 0;
    }
}

static void icw1(PcPicChip *c, uint8_t v)
{
    c->init_step = 2;
    c->need_icw4 = (v & 0x01) != 0;
    c->single = (v & 0x02) != 0;
    c->level = (v & 0x08) != 0;
    c->imr = 0;
    c->isr = 0;
    c->irr = c->level ? c->lines : 0;   /* the edge latches are cleared */
    c->lowest = 7;
    c->special_mask = false;
    c->read_isr = false;
    c->poll = false;
    c->auto_eoi = false;
    c->rotate_on_aeoi = false;
}

/* The ICW after ICW2 that comes next, or 0 when initialization ends. */
static uint8_t step_after(const PcPicChip *c, uint8_t step)
{
    if (step == 2 && !c->single) {
        return 3;
    }
    return step < 4 && c->need_icw4 ? 4 : 0;
}

void pc_pic_write(PcPic *p, unsigned chip, unsigned a0, uint8_t v)
{
    PcPicChip *c = &p->chip[chip];
    if (!a0) {
        if (v & 0x10) {
            icw1(c, v);
        } else if (v & 0x08) {
            ocw3(c, v);
        } else {
            ocw2(c, v);
        }
    } else {
        switch (c->init_step) {
        case 2: c->vector_base = v & 0xF8; c->init_step = step_after(c, 2); break;
        case 3: c->icw3 = v; c->init_step = step_after(c, 3); break;
        case 4: c->auto_eoi = (v & 0x02) != 0; c->init_step = 0; break;
        default: c->imr = v; break;
        }
    }
    update(p);
}

uint8_t pc_pic_read(PcPic *p, unsigned chip, unsigned a0, bool take_it)
{
    PcPicChip *c = &p->chip[chip];
    if (c->poll) {
        /* Poll: the highest request, taken into service as by an INTA. */
        unsigned ir = pending(c);
        if (!take_it) {
            return ir == NONE ? 0 : (uint8_t)(0x80 | ir);
        }
        c->poll = false;
        if (ir == NONE) {
            return 0;
        }
        take(c, ir);
        update(p);
        return (uint8_t)(0x80 | ir);
    }
    if (a0) {
        return c->imr;
    }
    return c->read_isr ? c->isr : c->irr;
}
