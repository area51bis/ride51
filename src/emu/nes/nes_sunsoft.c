/*
 * emu/nes/nes_sunsoft.c - Sunsoft's FME-7, 5A and 5B (69, D-111).
 *
 * Source: NESdev's "Sunsoft FME-7" and "Sunsoft 5B audio".
 *
 * 8000h chooses a command, A000h gives it its value: 0-7 the CHR's 1 KB banks; 8 6000h's
 * 8 KB (its bank, ROM or RAM, the RAM on); 9-B the 8 KB banks at 8000h-DFFFh (the last
 * fixed at E000h); C the mirroring; D the IRQ (bit 0 its IRQ, bit 7 the counting; written,
 * the IRQ taken away); E and F the counter's bytes. The counter counts down each CPU cycle,
 * its IRQ when it goes from 0 to FFFFh (lazy, foreseen). The 5B's YM2149: C000h chooses a
 * register (above 15: none), E000h writes it, to the machine's PSG.
 */
#include "emu/nes/nes_mapper.h"

#define NEVER NES_CART_NEVER

static const NesMirroring MIRRORS[4] = {
    NES_MIRROR_VERTICAL, NES_MIRROR_HORIZONTAL, NES_MIRROR_SINGLE_A, NES_MIRROR_SINGLE_B,
};

#define LOW_RAM 0x40u   /* command 8: RAM, not ROM */
#define LOW_ON  0x80u   /* the RAM enabled */

static void fme7_update(NesCart *c)
{
    const NesFme7 *f = &c->state.fme7;
    unsigned i;
    for (i = 0; i < 3u; i++) {
        nes_prg_8k(c, i, f->prg[i + 1u] & 0x3Fu);
    }
    nes_prg_8k(c, 3, nes_prg_last(c, NES_PRG_BANK));
    for (i = 0; i < 8u; i++) {
        nes_chr_banks(c, i, 1, f->chr[i]);
    }
    c->low_rom = (f->prg[0] & LOW_RAM) == 0;
    c->low_bank = (uint32_t)(f->prg[0] & 0x3Fu) * NES_PRG_BANK;
    c->ram_on = (f->prg[0] & LOW_ON) != 0;
    c->mirroring = MIRRORS[f->mirroring & 3u];
}

static void fme7_reset(NesCart *c)
{
    nes_mapper_start(c);
    fme7_update(c);
}

static void fme7_sync(NesCart *c, uint64_t cycle)
{
    NesFme7 *f = &c->state.fme7;
    uint64_t cycles = cycle > f->at ? cycle - f->at : 0u;
    f->at = CORE_MAX(f->at, cycle);
    if (!f->counting || cycles == 0) {
        return;
    }
    if (f->irq_on && cycles > f->counter) {
        c->irq = true;
    }
    f->counter = (uint16_t)(f->counter - cycles);
}

static uint64_t fme7_irq_at(const NesCart *c)
{
    const NesFme7 *f = &c->state.fme7;
    return f->counting && f->irq_on && !c->irq ? f->at + f->counter + 1u : NEVER;
}

/* A000h: the command chosen given its value. */
static unsigned command(NesCart *c, uint8_t value)
{
    NesFme7 *f = &c->state.fme7;
    unsigned which = f->command & 0x0Fu;
    if (which < 8u) {
        f->chr[which] = value;
    } else if (which < 12u) {
        f->prg[which - 8u] = value;
    } else if (which == 12u) {
        f->mirroring = value;
    } else {
        if (which == 13u) {
            f->irq_on = (value & 1u) != 0;
            f->counting = (value & 0x80u) != 0;
            c->irq = false;
        } else if (which == 14u) {
            f->counter = (uint16_t)((f->counter & 0xFF00u) | value);
        } else {
            f->counter = (uint16_t)((f->counter & 0x00FFu) | value << 8);
        }
        return NES_CART_IRQ;
    }
    fme7_update(c);
    return NES_CART_BANKS;
}

static unsigned fme7_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesFme7 *f = &c->state.fme7;
    switch (address >> 13) {
    case 4:   /* 8000h */
        f->command = value;
        return 0;
    case 5:   /* A000h */
        return command(c, value);
    case 6:   /* C000h */
        f->psg_reg = value;
        return 0;
    case 7:   /* E000h */
        if (f->psg_reg < 16u && c->psg_write != NULL) {
            c->psg_write(c->psg_user, cycle, f->psg_reg, value);
        }
        return 0;
    default:
        return 0;
    }
}

const NesMapper nes_mapper_fme7 = {
    69, "FME-7", NES_SUB(0), 0, 0, fme7_reset, fme7_write, NULL, fme7_sync, fme7_irq_at, NULL,
    NULL, NULL,
};
