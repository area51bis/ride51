/*
 * emu/nes/nes_konami.c - Konami's mappers: the VRC2 and VRC4 (21, 22, 23, 25) and the VRC6
 * (24, 26), with the VRCs' IRQ and the VRC6's sound (D-111).
 *
 * Sources: NESdev's "VRC2 and VRC4", "VRC6", "VRC6 audio" and "VRC IRQ" pages; Mesen's
 * (the IRQ's prescaler, the sound's channels).
 *
 * The boards wire their registers' two address bits to different CPU lines: the variants
 * are data (VARIANTS: the mapper, NES 2.0's submapper, the lines; an iNES file's both
 * boards' lines at once, as other emulators do).
 */
#include "emu/nes/nes_mapper.h"

#include <string.h>

#define NEVER     NES_CART_NEVER
#define PRESCALER 341               /* thirds of a CPU cycle: a line */

static const NesMirroring MIRRORS[4] = {
    NES_MIRROR_VERTICAL, NES_MIRROR_HORIZONTAL, NES_MIRROR_SINGLE_A, NES_MIRROR_SINGLE_B,
};

/* ---- The VRCs' IRQ -------------------------------------------------------------- */

/* The clocks of its counter in the `cycles` cycles after its state's. */
static uint64_t irq_clocks(const NesVrcIrq *q, uint64_t cycles)
{
    if (q->cycles) {
        return cycles;
    }
    return 3u * cycles >= (uint64_t)q->prescaler
               ? (3u * cycles - (uint64_t)q->prescaler) / PRESCALER + 1u
               : 0u;
}

/* The cycles after its state's of its counter's `n`th clock (from 1). */
static uint64_t irq_clock_at(const NesVrcIrq *q, uint64_t n)
{
    return q->cycles ? n : ((uint64_t)q->prescaler + PRESCALER * (n - 1u) + 2u) / 3u;
}

void nes_vrc_irq_sync(NesVrcIrq *q, uint64_t cycle, bool *line)
{
    uint64_t cycles = cycle > q->at ? cycle - q->at : 0u, clocks, first;
    q->at = CORE_MAX(q->at, cycle);
    if (!q->enabled || cycles == 0) {
        return;
    }
    clocks = irq_clocks(q, cycles);
    if (!q->cycles) {
        q->prescaler = (int32_t)((int64_t)q->prescaler - 3 * (int64_t)cycles +
                                 PRESCALER * (int64_t)clocks);
    }
    first = 0x100u - q->counter;
    if (clocks < first) {
        q->counter = (uint8_t)(q->counter + clocks);
        return;
    }
    *line = true;
    q->counter = (uint8_t)(q->latch + (clocks - first) % (0x100u - q->latch));
}

void nes_vrc_irq_control(NesVrcIrq *q, uint64_t cycle, uint8_t value, bool *line)
{
    nes_vrc_irq_sync(q, cycle, line);
    q->after_ack = (value & 1u) != 0;
    q->enabled = (value & 2u) != 0;
    q->cycles = (value & 4u) != 0;
    if (q->enabled) {
        q->counter = q->latch;
        q->prescaler = PRESCALER;
    }
    *line = false;
}

void nes_vrc_irq_ack(NesVrcIrq *q, bool *line)
{
    q->enabled = q->after_ack;
    *line = false;
}

uint64_t nes_vrc_irq_at(const NesVrcIrq *q)
{
    return q->enabled ? q->at + irq_clock_at(q, 0x100u - q->counter) : NEVER;
}

/* ---- The registers' address lines ------------------------------------------------ */

/* A board: its mapper, NES 2.0's submapper (0: an iNES file's, both lines), the lines of its
 * registers' bits 0 and 1, whether it is a VRC2. */
static const struct Variant {
    uint16_t number;
    uint8_t  submapper, a0, a1;
    bool     vrc2;
} VARIANTS[] = {
    { 21, 0, 0x42, 0x84, false }, { 21, 1, 0x02, 0x04, false },   /* VRC4a */
    { 21, 2, 0x40, 0x80, false },                                   /* VRC4c */
    { 22, 0, 0x02, 0x01, true },                                    /* VRC2a */
    { 23, 0, 0x05, 0x0A, false }, { 23, 1, 0x01, 0x02, false },   /* VRC4f */
    { 23, 2, 0x04, 0x08, false }, { 23, 3, 0x01, 0x02, true },    /* VRC4e, VRC2b */
    { 25, 0, 0x0A, 0x05, false }, { 25, 1, 0x02, 0x01, false },   /* VRC4b */
    { 25, 2, 0x08, 0x04, false }, { 25, 3, 0x02, 0x01, true },    /* VRC4d, VRC2c */
    { 24, 0, 0x01, 0x02, false }, { 26, 0, 0x02, 0x01, false },   /* VRC6a, VRC6b */
};

static void take_variant(NesCart *c)
{
    NesVrc *v = &c->state.vrc;
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(VARIANTS); i++) {
        if (VARIANTS[i].number == c->number &&
            (VARIANTS[i].submapper == c->submapper || VARIANTS[i].submapper == 0)) {
            v->a0 = VARIANTS[i].a0;
            v->a1 = VARIANTS[i].a1;
            v->vrc2 = VARIANTS[i].vrc2;
            if (VARIANTS[i].submapper == c->submapper) {
                return;
            }
        }
    }
}

/* A write's register: its 4 KB and the two bits its board wires. */
static unsigned reg_of(const NesVrc *v, uint16_t address)
{
    return (address & 0xF000u) | ((address & v->a1) ? 2u : 0u) | ((address & v->a0) ? 1u : 0u);
}

/* ---- VRC2 and VRC4 ---------------------------------------------------------------- */

/* Two 8 KB banks, the second last and the last fixed, the first two swapped by 9002h's bit 1
 * (the VRC4's); eight 1 KB CHR banks (the VRC2a's without their low bit). */
static void vrc4_update(NesCart *c)
{
    const NesVrc *v = &c->state.vrc;
    unsigned last = nes_prg_last(c, NES_PRG_BANK), swap = (v->control & 2u) ? 2u : 0u, i;
    nes_prg_8k(c, 0 ^ swap, v->prg[0]);
    nes_prg_8k(c, 1, v->prg[1]);
    nes_prg_8k(c, 2 ^ swap, last - 1u);
    nes_prg_8k(c, 3, last);
    for (i = 0; i < 8u; i++) {
        nes_chr_banks(c, i, 1, c->number == 22u ? v->chr[i] >> 1 : v->chr[i]);
    }
    c->mirroring = MIRRORS[v->mirroring & (v->vrc2 ? 1u : 3u)];
}

static void vrc4_reset(NesCart *c)
{
    nes_mapper_start(c);
    take_variant(c);
    vrc4_update(c);
}

/* B000h-E003h: a CHR bank's low 4 bits, or its high 4 (VRC2) or 5. */
static void chr_write(NesVrc *v, unsigned reg, uint8_t value)
{
    uint16_t *bank = &v->chr[((reg >> 12) - 0xBu) * 2u + ((reg >> 1) & 1u)];
    if (reg & 1u) {
        *bank = (uint16_t)((*bank & 0x0Fu) | (value & (v->vrc2 ? 0x0Fu : 0x1Fu)) << 4);
    } else {
        *bank = (uint16_t)((*bank & 0x1F0u) | (value & 0x0Fu));
    }
}

static unsigned vrc4_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesVrc *v = &c->state.vrc;
    unsigned reg = reg_of(v, address);
    if (address < 0x8000u) {
        return 0;
    }
    switch (reg >> 12) {
    case 0x8:
        v->prg[0] = value & 0x1Fu;
        break;
    case 0x9:
        if (v->vrc2 || (reg & 3u) < 2u) {
            v->mirroring = value;
        } else {
            v->control = value;   /* 9002h and 9003h */
        }
        break;
    case 0xA:
        v->prg[1] = value & 0x1Fu;
        break;
    case 0xF:
        if (v->vrc2) {
            return 0;
        }
        switch (reg & 3u) {
        case 0:
            v->irq.latch = (uint8_t)((v->irq.latch & 0xF0u) | (value & 0x0Fu));
            return 0;
        case 1:
            v->irq.latch = (uint8_t)((v->irq.latch & 0x0Fu) | value << 4);
            return 0;
        case 2:
            nes_vrc_irq_control(&v->irq, cycle, value, &c->irq);
            return NES_CART_IRQ;
        default:
            nes_vrc_irq_ack(&v->irq, &c->irq);
            return NES_CART_IRQ;
        }
    default:
        chr_write(v, reg, value);
        break;
    }
    vrc4_update(c);
    return NES_CART_BANKS;
}

static void vrc_sync(NesCart *c, uint64_t cycle)
{
    nes_vrc_irq_sync(&c->state.vrc.irq, cycle, &c->irq);
}

static uint64_t vrc_irq_at(const NesCart *c)
{
    return nes_vrc_irq_at(&c->state.vrc.irq);
}

/* ---- The VRC6's sound ------------------------------------------------------------- */

#define PULSE_STEPS 16u
#define SAW_STEPS   14u
#define VRC6_LEVEL  (NES_APU_SQUARE / 15)   /* a step: its pulse at 15 as loud as the APU's */
#define NO_STEP     UINT64_MAX

static NesVrc *vrc_of(const void *user)
{
    return &((NesCart *)user)->state.vrc;
}

/* The cycles between a channel's steps: its period, shifted by 9003h's bits 1-2, plus 1. */
static uint32_t channel_cycles(const NesVrc *v, uint16_t period)
{
    unsigned shift = (v->sound & 4u) ? 8u : (v->sound & 2u) ? 4u : 0u;
    return (uint32_t)(period >> shift) + 1u;
}

static uint64_t left_of(uint32_t left)
{
    return left != 0 ? left : 1u;
}

static int32_t vrc6_out(const NesVrc *v)
{
    int32_t out = v->saw.on ? v->saw.acc >> 3 : 0;
    unsigned i;
    for (i = 0; i < 2u; i++) {
        const NesVrcPulse *p = &v->pulse[i];
        if (p->on && (p->constant || p->step <= p->duty)) {
            out += p->volume;
        }
    }
    return out;
}

/* The cycles before the one where a channel steps (NO_STEP: none will). */
static uint64_t vrc6_quiet(const NesVrc *v)
{
    uint64_t at = NO_STEP;
    unsigned i;
    if (v->sound & 1u) {
        return NO_STEP;   /* halted */
    }
    for (i = 0; i < 2u; i++) {
        if (v->pulse[i].on) {
            at = CORE_MIN(at, left_of(v->pulse[i].left));
        }
    }
    if (v->saw.on) {
        at = CORE_MIN(at, left_of(v->saw.left));
    }
    return at == NO_STEP ? NO_STEP : at - 1u;
}

static void vrc6_advance(NesVrc *v, uint64_t cycles)
{
    unsigned i;
    if (v->sound & 1u) {
        return;
    }
    for (i = 0; i < 2u; i++) {
        if (v->pulse[i].on) {
            v->pulse[i].left -= (uint32_t)cycles;
        }
    }
    if (v->saw.on) {
        v->saw.left -= (uint32_t)cycles;
    }
}

/* A cycle where a channel steps. */
static void vrc6_cycle(NesVrc *v)
{
    unsigned i;
    for (i = 0; i < 2u; i++) {
        NesVrcPulse *p = &v->pulse[i];
        if (p->on && (p->left <= 1u)) {
            p->step = (uint8_t)((p->step + 1u) & (PULSE_STEPS - 1u));
            p->left = channel_cycles(v, p->period);
        } else if (p->on) {
            p->left--;
        }
    }
    if (v->saw.on && v->saw.left <= 1u) {
        NesVrcSaw *s = &v->saw;
        s->step = (uint8_t)((s->step + 1u) % SAW_STEPS);
        s->left = channel_cycles(v, s->period);
        if (s->step == 0) {
            s->acc = 0;
        } else if ((s->step & 1u) == 0) {
            s->acc = (uint8_t)(s->acc + s->rate);
        }
    } else if (v->saw.on) {
        v->saw.left--;
    }
}

static uint64_t vrc6_next(const void *user)
{
    uint64_t quiet = vrc6_quiet(vrc_of(user));
    return quiet == NO_STEP ? NES_APU_NEVER : quiet;
}

static void vrc6_steps(void *user, NesApuPass *pass, uint64_t start, uint64_t stop)
{
    NesVrc *v = vrc_of(user);
    uint64_t at = start;
    int32_t out = vrc6_out(v);
    while (at < stop) {
        uint64_t quiet = vrc6_quiet(v);
        int32_t now;
        if (quiet >= stop - at) {
            vrc6_advance(v, stop - at);
            break;
        }
        vrc6_advance(v, quiet);
        at += quiet;
        vrc6_cycle(v);
        now = vrc6_out(v);
        if (now != out && pass != NULL) {
            nes_apu_record(pass, (uint32_t)(at - start), (now - out) * VRC6_LEVEL);
        }
        out = now;
        at++;
    }
}

static int32_t vrc6_level(const void *user)
{
    return vrc6_out(vrc_of(user)) * VRC6_LEVEL;
}

static const NesApuSound VRC6_SOUND = { vrc6_next, vrc6_steps, vrc6_level, 0 };

/* 9000h-9003h, A000h-A002h, B000h-B002h. */
static void vrc6_sound_write(NesVrc *v, unsigned reg, uint8_t value)
{
    unsigned which = (reg >> 12) - 9u, part = reg & 3u;
    uint16_t *period = which < 2u ? &v->pulse[which].period : &v->saw.period;
    if (reg == 0x9003u) {
        v->sound = value;
        return;
    }
    if (part == 0) {
        if (which < 2u) {
            v->pulse[which].volume = value & 0x0Fu;
            v->pulse[which].duty = (value >> 4) & 7u;
            v->pulse[which].constant = (value & 0x80u) != 0;
        } else {
            v->saw.rate = value & 0x3Fu;
        }
    } else if (part == 1u) {
        *period = (uint16_t)((*period & 0x0F00u) | value);
    } else if (part == 2u) {
        bool on = (value & 0x80u) != 0;
        *period = (uint16_t)((*period & 0x00FFu) | (value & 0x0Fu) << 8);
        if (which < 2u) {
            v->pulse[which].on = on;
            v->pulse[which].step = on ? v->pulse[which].step : 0u;
        } else {
            v->saw.on = on;
            if (!on) {
                v->saw.acc = 0;
                v->saw.step = 0;
            }
        }
    }
}

/* ---- VRC6 ------------------------------------------------------------------------- */

/* B003h's CHR modes: each 1 KB page's register (8 x 1 KB; 4 x 2 KB; 4 x 1 KB and 2 x 2 KB),
 * and the pages paired in 2 KB. */
static const uint8_t CHR_REGS[4][8] = {
    { 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 0, 1, 1, 2, 2, 3, 3 },
    { 0, 1, 2, 3, 4, 4, 5, 5 }, { 0, 1, 2, 3, 4, 4, 5, 5 },
};
static const uint8_t CHR_PAIRED[4] = { 0x00, 0xFF, 0xF0, 0xF0 };

/* 16 KB at 8000h, 8 KB at C000h, the last at E000h; the CHR by B003h's mode (a pair's second
 * page its register's bank with bit 0 set when B003h's bit 5 says the PPU's A10 picks it, else
 * the same bank), its mirroring, the PRG RAM's enable. */
static void vrc6_update(NesCart *c)
{
    const NesVrc *v = &c->state.vrc;
    unsigned mode = v->control & 3u, a10 = (v->control & 0x20u) ? 1u : 0u, i;
    nes_prg_banks(c, 0, 2, v->prg[0] & 0x0Fu);
    nes_prg_8k(c, 2, v->prg[1] & 0x1Fu);
    nes_prg_8k(c, 3, nes_prg_last(c, NES_PRG_BANK));
    for (i = 0; i < 8u; i++) {
        unsigned bank = v->chr[CHR_REGS[mode][i]];
        if (CHR_PAIRED[mode] & (1u << i)) {
            bank = (bank & ~a10) | (a10 & i);
        }
        nes_chr_banks(c, i, 1, bank);
    }
    c->mirroring = MIRRORS[(v->control >> 2) & 3u];
    c->ram_on = (v->control & 0x80u) != 0;
}

static void vrc6_reset(NesCart *c)
{
    nes_mapper_start(c);
    take_variant(c);
    vrc6_update(c);
}

static unsigned vrc6_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesVrc *v = &c->state.vrc;
    unsigned reg = reg_of(v, address);
    if (address < 0x8000u) {
        return 0;
    }
    switch (reg >> 12) {
    case 0x8:
        v->prg[0] = value;
        break;
    case 0xC:
        v->prg[1] = value;
        break;
    case 0xD:
    case 0xE:
        v->chr[((reg >> 12) - 0xDu) * 4u + (reg & 3u)] = value;
        break;
    case 0xF:
        if (reg == 0xF000u) {
            v->irq.latch = value;
            return 0;
        }
        if (reg == 0xF001u) {
            nes_vrc_irq_control(&v->irq, cycle, value, &c->irq);
        } else if (reg == 0xF002u) {
            nes_vrc_irq_ack(&v->irq, &c->irq);
        }
        return NES_CART_IRQ;
    default:   /* 9000h-B003h */
        if (reg != 0xB003u) {
            vrc6_sound_write(v, reg, value);
            return 0;
        }
        v->control = value;
        break;
    }
    vrc6_update(c);
    return NES_CART_BANKS;
}

#define VRC4_ROW(n, name, subs) \
    { n, name, subs, 0, 0, vrc4_reset, vrc4_write, NULL, vrc_sync, vrc_irq_at, NULL, NULL, NULL }

const NesMapper nes_mapper_vrc4_21 = VRC4_ROW(21, "VRC4", NES_SUB(0) | NES_SUB(1) | NES_SUB(2));
const NesMapper nes_mapper_vrc2_22 = VRC4_ROW(22, "VRC2", NES_SUB(0));
const NesMapper nes_mapper_vrc4_23 =
    VRC4_ROW(23, "VRC2/VRC4", NES_SUB(0) | NES_SUB(1) | NES_SUB(2) | NES_SUB(3));
const NesMapper nes_mapper_vrc4_25 =
    VRC4_ROW(25, "VRC2/VRC4", NES_SUB(0) | NES_SUB(1) | NES_SUB(2) | NES_SUB(3));
const NesMapper nes_mapper_vrc6_24 = {
    24, "VRC6", NES_SUB(0), 0, 0, vrc6_reset, vrc6_write, NULL, vrc_sync, vrc_irq_at, NULL, NULL,
    &VRC6_SOUND,
};
const NesMapper nes_mapper_vrc6_26 = {
    26, "VRC6", NES_SUB(0), 0, 0, vrc6_reset, vrc6_write, NULL, vrc_sync, vrc_irq_at, NULL, NULL,
    &VRC6_SOUND,
};
