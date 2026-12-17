/*
 * emu/snes/snes_dma.c - DMA and HDMA (see snes_dma.h).
 *
 * A byte is a read and a write in 8 master cycles: the read 4 cycles in,
 * the data bus (the CPU's open bus) holding it. HDMA on a line: 8 cycles,
 * the transfers of the channels with one due, then each active channel's
 * next table byte (8 cycles; a new line counter there when it ran out,
 * and an indirect address after it, 16 more), as bsnes runs them.
 */
#include "emu/snes/snes_dma.h"

#include "emu/snes/snes_machine.h"

#include <string.h>

#define BYTE_CYCLES 8u

/* The bytes a unit of each pattern moves, and each byte's B address (added to BBAD). */
static const uint8_t UNIT[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
static const uint8_t PATTERN[8][4] = {
    { 0, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 0, 0, 0 }, { 0, 0, 1, 1 },
    { 0, 1, 2, 3 }, { 0, 1, 0, 1 }, { 0, 0, 0, 0 }, { 0, 0, 1, 1 },
};

static void step(SnesMachine *m, unsigned cycles)
{
    m->cpu.t += cycles;
}

/* The A bus reaches neither the B bus nor the 5A22's registers. */
static bool valid_a(uint32_t address)
{
    return (address & 0x40FF00u) != 0x2100u && (address & 0x40FE00u) != 0x4000u &&
           (address & 0x40FFE0u) != 0x4200u && (address & 0x40FF80u) != 0x4300u;
}

/* The work RAM, through the A bus. */
static bool is_wram(uint32_t address)
{
    return (address & 0xFE0000u) == 0x7E0000u || (address & 0x40E000u) == 0x0000u;
}

static uint8_t read_a(SnesMachine *m, uint32_t address)
{
    if (valid_a(address)) {
        m->cpu.data = snes_machine_read(m, address);
    }
    return m->cpu.data;
}

static void write_a(SnesMachine *m, uint32_t address, uint8_t value)
{
    if (valid_a(address)) {
        snes_machine_write(m, address, value);
    }
}

/* One byte between `a` and the channel's B register for byte `index` of a unit. */
static void transfer(SnesMachine *m, SnesDmaChannel *ch, uint32_t a, unsigned index)
{
    uint8_t b = (uint8_t)(ch->b_address + PATTERN[ch->control & SNES_DMA_MODE][index & 3u]);
    bool valid = b != 0x80u || !is_wram(a);
    step(m, BYTE_CYCLES / 2u);
    if (!(ch->control & SNES_DMA_B_TO_A)) {
        uint8_t v = read_a(m, a);
        step(m, BYTE_CYCLES / 2u);
        if (valid) {
            snes_machine_bus_write(m, b, v, snes_machine_now(m));
        }
    } else {
        if (valid) {
            m->cpu.data = snes_machine_bus_read(m, b, snes_machine_now(m));
        }
        step(m, BYTE_CYCLES / 2u);
        if (valid) {
            write_a(m, a, m->cpu.data);
        }
    }
}

void snes_dma_run(SnesMachine *m)
{
    unsigned n;
    step(m, 8);
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        SnesDmaChannel *ch = &m->dma[n];
        uint8_t bit = (uint8_t)(1u << n);
        unsigned index = 0;
        if (!(m->mdmaen & bit)) {
            continue;
        }
        snes_machine_dma_service(m);
        step(m, 8);
        do {
            snes_machine_dma_service(m);
            if (!(m->mdmaen & bit)) {
                break;   /* an HDMA on this channel stopped it */
            }
            transfer(m, ch, (uint32_t)ch->a_bank << 16 | ch->a_address, index++);
            if (!(ch->control & SNES_DMA_FIXED)) {
                ch->a_address = (uint16_t)(ch->a_address +
                                           ((ch->control & SNES_DMA_DECREMENT) ? -1 : 1));
            }
        } while (--ch->count != 0);
        m->mdmaen &= (uint8_t)~bit;
    }
}

bool snes_dma_hdma_active(const SnesMachine *m)
{
    unsigned n;
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        if ((m->hdmaen >> n) & 1u && !m->dma[n].hdma_done) {
            return true;
        }
    }
    return false;
}

static bool active(const SnesMachine *m, unsigned n)
{
    return (m->hdmaen >> n) & 1u && !m->dma[n].hdma_done;
}

/* No channel after `n` active: the last indirect address's second byte is not read. */
static bool last_active(const SnesMachine *m, unsigned n)
{
    for (n++; n < SNES_DMA_CHANNELS; n++) {
        if (active(m, n)) {
            return false;
        }
    }
    return true;
}

/* The table's next byte (8 cycles); a new line counter if the last ran out, and an
 * indirect address after it. */
static void reload(SnesMachine *m, unsigned n)
{
    SnesDmaChannel *ch = &m->dma[n];
    uint32_t bank = (uint32_t)ch->a_bank << 16;
    uint8_t v = read_a(m, bank | ch->table);
    step(m, BYTE_CYCLES);
    if ((ch->line_counter & 0x7Fu) != 0) {
        return;
    }
    ch->line_counter = v;
    ch->table++;
    ch->hdma_done = v == 0;
    ch->hdma_transfer = !ch->hdma_done;
    if (ch->control & SNES_DMA_INDIRECT) {
        v = read_a(m, bank | ch->table++);
        step(m, BYTE_CYCLES);
        ch->count = (uint16_t)(v << 8);
        if (ch->hdma_done && last_active(m, n)) {
            return;
        }
        v = read_a(m, bank | ch->table++);
        step(m, BYTE_CYCLES);
        ch->count = (uint16_t)(v << 8 | ch->count >> 8);
    }
}

void snes_dma_hdma_reset(SnesMachine *m)
{
    unsigned n;
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        m->dma[n].hdma_done = false;
        m->dma[n].hdma_transfer = false;
    }
}

void snes_dma_hdma_setup(SnesMachine *m)
{
    unsigned n;
    step(m, 8);
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        SnesDmaChannel *ch = &m->dma[n];
        ch->hdma_transfer = true;
        ch->hdma_done = false;
        if (!((m->hdmaen >> n) & 1u)) {
            continue;
        }
        m->mdmaen &= (uint8_t)~(1u << n);
        ch->table = ch->a_address;
        ch->line_counter = 0;
        reload(m, n);
    }
}

void snes_dma_hdma_line(SnesMachine *m)
{
    unsigned n, i;
    step(m, 8);
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        SnesDmaChannel *ch = &m->dma[n];
        if (!active(m, n)) {
            continue;
        }
        m->mdmaen &= (uint8_t)~(1u << n);
        if (!ch->hdma_transfer) {
            continue;
        }
        for (i = 0; i < UNIT[ch->control & SNES_DMA_MODE]; i++) {
            uint32_t a;
            if (ch->control & SNES_DMA_INDIRECT) {
                a = (uint32_t)ch->indirect_bank << 16 | ch->count++;
            } else {
                a = (uint32_t)ch->a_bank << 16 | ch->table++;
            }
            transfer(m, ch, a, i);
        }
    }
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        SnesDmaChannel *ch = &m->dma[n];
        if (!active(m, n)) {
            continue;
        }
        ch->line_counter--;
        ch->hdma_transfer = (ch->line_counter & 0x80u) != 0;
        reload(m, n);
    }
}

uint8_t snes_dma_read(const SnesMachine *m, unsigned reg, uint8_t open_bus)
{
    const SnesDmaChannel *ch = &m->dma[(reg >> 4) & 7u];
    switch (reg & 0x0Fu) {
    case 0x0: return ch->control;
    case 0x1: return ch->b_address;
    case 0x2: return (uint8_t)ch->a_address;
    case 0x3: return (uint8_t)(ch->a_address >> 8);
    case 0x4: return ch->a_bank;
    case 0x5: return (uint8_t)ch->count;
    case 0x6: return (uint8_t)(ch->count >> 8);
    case 0x7: return ch->indirect_bank;
    case 0x8: return (uint8_t)ch->table;
    case 0x9: return (uint8_t)(ch->table >> 8);
    case 0xA: return ch->line_counter;
    case 0xB: case 0xF: return ch->unused;
    default: return open_bus;
    }
}

void snes_dma_write(SnesMachine *m, unsigned reg, uint8_t value)
{
    SnesDmaChannel *ch = &m->dma[(reg >> 4) & 7u];
    switch (reg & 0x0Fu) {
    case 0x0: ch->control = value; break;
    case 0x1: ch->b_address = value; break;
    case 0x2: ch->a_address = (uint16_t)((ch->a_address & 0xFF00u) | value); break;
    case 0x3: ch->a_address = (uint16_t)((ch->a_address & 0x00FFu) | value << 8); break;
    case 0x4: ch->a_bank = value; break;
    case 0x5: ch->count = (uint16_t)((ch->count & 0xFF00u) | value); break;
    case 0x6: ch->count = (uint16_t)((ch->count & 0x00FFu) | value << 8); break;
    case 0x7: ch->indirect_bank = value; break;
    case 0x8: ch->table = (uint16_t)((ch->table & 0xFF00u) | value); break;
    case 0x9: ch->table = (uint16_t)((ch->table & 0x00FFu) | value << 8); break;
    case 0xA: ch->line_counter = value; break;
    case 0xB: case 0xF: ch->unused = value; break;
    default: break;
    }
}

void snes_dma_power_on(SnesMachine *m)
{
    unsigned n;
    for (n = 0; n < SNES_DMA_CHANNELS; n++) {
        SnesDmaChannel *ch = &m->dma[n];
        memset(ch, 0, sizeof *ch);
        ch->control = 0xFF;
        ch->b_address = 0xFF;
        ch->a_address = 0xFFFF;
        ch->a_bank = 0xFF;
        ch->count = 0xFFFF;
        ch->indirect_bank = 0xFF;
        ch->table = 0xFFFF;
        ch->line_counter = 0xFF;
        ch->unused = 0xFF;
    }
}
