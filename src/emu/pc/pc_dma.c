/*
 * emu/pc/pc_dma.c - The two 8237A controllers.
 */
#include "emu/pc/pc_dma.h"

#include "core/assert.h"

#include <string.h>

enum { VERIFY = 0, TO_MEMORY = 1, FROM_MEMORY = 2 };
enum { MODE_AUTO = 0x10, MODE_DECREMENT = 0x20, MODE_CASCADE = 0xC0, COMMAND_DISABLE = 0x04 };

/* The page register of each channel (an index into ports 80h-8Fh). */
static const uint8_t PAGE_OF[PC_DMA_CHANNELS] = { 0x7, 0x3, 0x1, 0x2, 0xF, 0xB, 0x9, 0xA };

static void sync(PcDma *d, unsigned ctrl)
{
    unsigned i;
    for (i = ctrl * 4; i < ctrl * 4 + 4; i++) {
        if (d->channel[i].sync != NULL) {
            d->channel[i].sync(d->channel[i].user);
        }
    }
}

/* The controller of a port and its register (0-15). */
static unsigned controller(uint16_t port, unsigned *reg)
{
    if (port < 0x10) {
        *reg = port;
        return 0;
    }
    *reg = ((unsigned)port - 0xC0) >> 1;
    return 1;
}

/* A byte of a 16-bit register, low first, by the flip-flop. */
static bool next_high(PcDma *d, unsigned ctrl, bool take)
{
    bool high = d->high_byte[ctrl];
    d->high_byte[ctrl] = take ? !high : high;
    return high;
}

static void master_clear(PcDma *d, unsigned ctrl)
{
    unsigned i;
    d->command[ctrl] = 0;
    d->temp[ctrl] = 0;
    d->high_byte[ctrl] = false;
    for (i = ctrl * 4; i < ctrl * 4 + 4; i++) {
        d->channel[i].masked = true;
        d->channel[i].terminal = false;
    }
}

/* ---- Ports --------------------------------------------------------------- */

static uint8_t read_status(PcDma *d, unsigned ctrl, bool take)
{
    uint8_t v = 0;
    unsigned i;
    for (i = 0; i < 4; i++) {
        PcDmaChannel *c = &d->channel[ctrl * 4 + i];
        v |= (uint8_t)((c->terminal ? 1u << i : 0) | (c->request ? 0x10u << i : 0));
        c->terminal = c->terminal && !take;
    }
    return v;
}

static uint8_t read_masks(const PcDma *d, unsigned ctrl)
{
    uint8_t v = 0xF0;
    unsigned i;
    for (i = 0; i < 4; i++) {
        v |= d->channel[ctrl * 4 + i].masked ? (uint8_t)(1u << i) : 0;
    }
    return v;
}

uint8_t pc_dma_read(PcDma *d, uint16_t port, bool take)
{
    unsigned reg, ctrl = controller(port, &reg);
    sync(d, ctrl);
    if (reg < 8) {
        PcDmaChannel *c = &d->channel[ctrl * 4 + reg / 2];
        uint16_t v = reg & 1 ? c->count : c->address;
        return (uint8_t)(next_high(d, ctrl, take) ? v >> 8 : v);
    }
    switch (reg) {
    case 0x8: return read_status(d, ctrl, take);
    case 0xD: return d->temp[ctrl];
    case 0xF: return read_masks(d, ctrl);
    default:  return 0xFF;
    }
}

static void write_word(PcDma *d, unsigned ctrl, unsigned reg, uint8_t v)
{
    PcDmaChannel *c = &d->channel[ctrl * 4 + reg / 2];
    uint16_t *base = reg & 1 ? &c->base_count : &c->base_address;
    uint16_t *current = reg & 1 ? &c->count : &c->address;
    *base = next_high(d, ctrl, true) ? (uint16_t)((*base & 0x00FF) | v << 8)
                               : (uint16_t)((*base & 0xFF00) | v);
    *current = *base;
}

static void write_masks(PcDma *d, unsigned ctrl, unsigned bits)
{
    unsigned i;
    for (i = 0; i < 4; i++) {
        d->channel[ctrl * 4 + i].masked = (bits >> i & 1) != 0;
    }
}

void pc_dma_write(PcDma *d, uint16_t port, uint8_t v)
{
    unsigned reg, ctrl = controller(port, &reg);
    PcDmaChannel *c = &d->channel[ctrl * 4 + (v & 3)];
    sync(d, ctrl);
    if (reg < 8) {
        write_word(d, ctrl, reg, v);
    } else {
        switch (reg) {
        case 0x8: d->command[ctrl] = v; break;
        case 0x9: c->request = (v & 0x04) != 0; break;
        case 0xA: c->masked = (v & 0x04) != 0; break;
        case 0xB: c->mode = v; break;
        case 0xC: d->high_byte[ctrl] = false; break;
        case 0xD: master_clear(d, ctrl); break;
        case 0xE: write_masks(d, ctrl, 0); break;
        default:  write_masks(d, ctrl, v); break;   /* 0Fh: all four masks */
        }
    }
    sync(d, ctrl);
}

uint8_t pc_dma_page_read(PcDma *d, uint16_t port)
{
    return d->page[port & 0xF];
}

void pc_dma_page_write(PcDma *d, uint16_t port, uint8_t v)
{
    sync(d, 0);
    sync(d, 1);
    d->page[port & 0xF] = v;
    sync(d, 0);
    sync(d, 1);
}

/* ---- Devices ------------------------------------------------------------- */

void pc_dma_init(PcDma *d, X86MemMap *memory)
{
    memset(d, 0, sizeof(*d));
    d->memory = memory;
    pc_dma_reset(d);
}

void pc_dma_reset(PcDma *d)
{
    unsigned i;
    for (i = 0; i < PC_DMA_CHANNELS; i++) {
        PcDmaChannel *c = &d->channel[i];
        c->base_address = c->base_count = c->address = c->count = 0;
        c->mode = 0;
        c->request = false;
    }
    memset(d->page, 0, sizeof(d->page));
    master_clear(d, 0);
    master_clear(d, 1);
}

void pc_dma_attach(PcDma *d, unsigned channel, PcDmaSync fn, void *user)
{
    CORE_ASSERT(channel < PC_DMA_CHANNELS);
    d->channel[channel].sync = fn;
    d->channel[channel].user = user;
}

void pc_dma_set_remap(PcDma *d, uint32_t (*fn)(void *user, uint32_t address), void *user)
{
    d->remap = fn;
    d->remap_user = user;
}

void pc_dma_request(PcDma *d, unsigned channel, bool on)
{
    d->channel[channel].request = on;
}

uint32_t pc_dma_address(const PcDma *d, unsigned channel)
{
    const PcDmaChannel *c = &d->channel[channel];
    uint32_t page = d->page[PAGE_OF[channel]];
    return channel < 4 ? page << 16 | c->address : (page & 0xFE) << 16 | (uint32_t)c->address << 1;
}

size_t pc_dma_transfer(PcDma *d, unsigned channel, uint8_t *data, size_t size)
{
    PcDmaChannel *c = &d->channel[channel];
    unsigned unit = channel < 4 ? 1 : 2, type = (c->mode >> 2) & 3, i;
    size_t done = 0;
    if (c->masked || (c->mode & MODE_CASCADE) == MODE_CASCADE ||
        (d->command[channel / 4] & COMMAND_DISABLE)) {
        return 0;
    }
    while (done + unit <= size) {
        uint32_t at = pc_dma_address(d, channel);
        if (d->remap != NULL) {
            at = d->remap(d->remap_user, at);   /* a word never crosses a page */
        }
        for (i = 0; i < unit; i++) {
            if (type == FROM_MEMORY) {
                data[done + i] = x86_memmap_read8(d->memory, at + i);
            } else if (type == TO_MEMORY) {
                x86_memmap_write8(d->memory, at + i, data[done + i]);
            }
        }
        done += unit;
        c->address = (uint16_t)(c->mode & MODE_DECREMENT ? c->address - 1 : c->address + 1);
        if (c->count-- == 0) {   /* terminal count */
            c->terminal = true;
            if (!(c->mode & MODE_AUTO)) {
                c->masked = true;
                break;
            }
            c->address = c->base_address;
            c->count = c->base_count;
        }
    }
    return done;
}
