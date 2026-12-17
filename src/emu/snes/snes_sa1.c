/*
 * emu/snes/snes_sa1.c - The SA-1's boards (see snes_sa1.h).
 *
 * The registers, the memories' maps, the DMA, the arithmetic and the bit reader as ares's
 * SA-1; its bus conflicts with the CPU are not counted.
 */
#include "emu/snes/snes_sa1.h"

#include "emu/snes/snes_cart.h"

#include <string.h>

#define NEVER EMU_TIME_NEVER

#define ACCESS  2u        /* master clocks: the ROM, the I-RAM, the registers, internal */
#define BWRAM   4u
#define REBASE  0x20000000u
#define CHUNK   0x40000000u
#define HV_LINE 1364u
#define LINEAR_LINE  2048u
#define LINEAR_LINES 512u

static EmuTime now_of(const SnesSa1 *s)
{
    return s->base + s->cpu.t;
}

static uint32_t rel(const SnesSa1 *s, EmuTime when)
{
    if (when == NEVER) {
        return W65816_NEVER;
    }
    if (when <= s->base) {
        return 0;
    }
    return when - s->base >= W65816_NEVER ? W65816_NEVER - 1u : (uint32_t)(when - s->base);
}

/* ---- The ROM through the MMC ----------------------------------------------------------- */

/* 00h-3Fh, 80h-BFh 8000h-FFFFh as LoROM's halves (80h-BFh after 00h-3Fh), C0h-FFh whole;
 * each 1 MB window its bank when its mode or the bank says so. */
static uint32_t rom_offset(const SnesSa1 *s, uint32_t address)
{
    bool lo;
    unsigned window;
    if ((address & 0x408000u) == 0x008000u) {
        address = (address & 0x800000u) >> 2 | (address & 0x3F0000u) >> 1 | (address & 0x7FFFu);
    }
    lo = address < 0x400000u;
    address &= 0x3FFFFFu;
    window = address >> 20;
    if (!lo || s->mmc_mode[window]) {
        address = (uint32_t)s->mmc[window] << 20 | (address & 0xFFFFFu);
    }
    return emu_rom_mirror(address, s->rom_size);
}

static bool is_rom(uint32_t address)
{
    return (address & 0x408000u) == 0x008000u || (address & 0xC00000u) == 0xC00000u;
}

const uint8_t *snes_sa1_rom_page(const SnesSa1 *s, uint32_t address)
{
    return s->rom + rom_offset(s, address & ~(uint32_t)W65816_PAGE_MASK);
}

/* ---- The BW-RAM and the I-RAM ------------------------------------------------------------ */

static uint8_t bw_read(const SnesSa1 *s, uint32_t offset)
{
    return s->bwram[offset & (s->bwram_size - 1u)];
}

/* A write, unless protected: below 256 << BWPA's bytes while neither side enables it. */
static void bw_write(SnesSa1 *s, uint32_t offset, uint8_t value)
{
    if (!s->swen && !s->cwen && (offset & 0x3FFFFu) < (0x100u << s->bwp)) {
        return;
    }
    s->bwram[offset & (s->bwram_size - 1u)] = value;
}

/* The bitmap view: a 4-bit (BBF clear) or 2-bit pixel a byte, the low first. */
static unsigned bitmap_shift(const SnesSa1 *s, uint32_t address, uint32_t *byte)
{
    unsigned per = s->bbf ? 2u : 1u;   /* log2 of pixels a byte */
    *byte = (address & 0xFFFFFu) >> per;
    return (address & ((1u << per) - 1u)) << (3u - per);
}

static uint8_t bitmap_read(const SnesSa1 *s, uint32_t address)
{
    uint32_t byte;
    unsigned shift = bitmap_shift(s, address, &byte);
    return (uint8_t)((bw_read(s, byte) >> shift) & (s->bbf ? 3u : 15u));
}

static void bitmap_write(SnesSa1 *s, uint32_t address, uint8_t value)
{
    uint32_t byte;
    unsigned shift = bitmap_shift(s, address, &byte), mask = (s->bbf ? 3u : 15u) << shift;
    bw_write(s, byte, (uint8_t)((bw_read(s, byte) & ~mask) | ((value << shift) & mask)));
}

/* I-RAM writes by 256-byte blocks, as `protect`'s bits allow. */
static void iram_write(SnesSa1 *s, uint32_t address, uint8_t value, uint8_t protect)
{
    if ((protect >> ((address >> 8) & 7u)) & 1u) {
        s->iram[address & (SNES_SA1_IRAM - 1u)] = value;
    }
}

/* Type 1 character conversion: the CPU's read of the BW-RAM gives a character converted
 * into the I-RAM, a character's first byte converting it. */
static uint8_t cc1_read(SnesSa1 *s, uint32_t address)
{
    uint32_t charmask = (1u << (6u - s->dmacb)) - 1u;
    if ((address & charmask) == 0) {
        unsigned bpp = 2u << (2u - s->dmacb), y, x, n;
        uint32_t bpl = (8u << s->dmasize) >> s->dmacb, bwmask = s->bwram_size - 1u;
        uint32_t tile = ((address - s->dsa) & bwmask) >> (6u - s->dmacb);
        uint32_t ty = tile >> s->dmasize, tx = tile & ((1u << s->dmasize) - 1u);
        uint32_t bw = s->dsa + ty * 8u * bpl + tx * bpp;
        for (y = 0; y < 8u; y++, bw += bpl) {
            uint64_t data = 0;
            uint8_t out[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
            for (n = 0; n < bpp; n++) {
                data |= (uint64_t)bw_read(s, (bw + n) & bwmask) << (n << 3);
            }
            for (x = 0; x < 8u; x++) {
                for (n = 0; n < bpp; n++) {
                    out[n] = (uint8_t)(out[n] | (data & 1u) << (7u - x));
                    data >>= 1;
                }
            }
            for (n = 0; n < bpp; n++) {
                uint32_t p = s->dda + (y << 1) + ((n & 6u) << 3) + (n & 1u);
                s->iram[p & (SNES_SA1_IRAM - 1u)] = out[n];
            }
        }
    }
    return s->iram[(s->dda + (address & charmask)) & (SNES_SA1_IRAM - 1u)];
}

/* Type 2: a line of eight pixels from the bitmap registers into the I-RAM. */
static void cc2(SnesSa1 *s)
{
    const uint8_t *brf = &s->brf[(s->cc2_line & 1u) << 3];
    unsigned bpp = 2u << (2u - s->dmacb), n, bit;
    uint32_t address = s->dda & (SNES_SA1_IRAM - 1u);
    address &= ~((1u << (7u - s->dmacb)) - 1u);
    address += (s->cc2_line & 8u) * bpp + (s->cc2_line & 7u) * 2u;
    for (n = 0; n < bpp; n++) {
        uint8_t out = 0;
        for (bit = 0; bit < 8u; bit++) {
            out = (uint8_t)(out | ((brf[bit] >> n) & 1u) << (7u - bit));
        }
        s->iram[(address + ((n & 6u) << 3) + (n & 1u)) & (SNES_SA1_IRAM - 1u)] = out;
    }
    s->cc2_line = (s->cc2_line + 1u) & 15u;
}

/* ---- Interrupts and the timer --------------------------------------------------------- */

/* The timer's first event at or after `from`: its count (in master clocks from its
 * origin; H/V: 1364 a line, `lines` a frame; linear: 2048 and 512) at HCNT x 4, VCNT. */
static EmuTime timer_after(const SnesSa1 *s, EmuTime from)
{
    uint64_t line = s->hvselb ? LINEAR_LINE : HV_LINE;
    uint64_t lines = s->hvselb ? LINEAR_LINES : s->lines, offset, period, c, k;
    if ((!s->hen && !s->ven) || (s->hen && s->hcnt * 4u >= line) ||
        (s->ven && s->vcnt >= lines)) {
        return NEVER;
    }
    offset = (s->hen ? s->hcnt * 4u : 0) + (s->ven ? s->vcnt * line : 0);
    period = s->ven ? line * lines : line;
    if (from <= s->timer_origin) {
        from = s->timer_origin + 1u;
    }
    c = from - s->timer_origin;
    k = c <= offset ? 0 : (c - offset + period - 1u) / period;
    return s->timer_origin + offset + k * period;
}

static void timer_update(SnesSa1 *s, EmuTime now)
{
    if (s->timer_next <= now) {
        s->timer_irqfl = true;
        if (s->timer_irqen) {
            s->timer_irqcl = false;
        }
        s->timer_next = timer_after(s, now + 1u);
    }
}

/* The SA-1's NMI (once a request while not cleared) and IRQ line (now, or the timer's). */
static void follow_sa1(SnesSa1 *s)
{
    bool level = (s->timer_irqen && !s->timer_irqcl) || (s->dma_irqen && !s->dma_irqcl) ||
                 (s->sa1_irq && !s->sa1_irqcl);
    if (s->sa1_nmi && !s->sa1_nmicl) {
        w65816_nmi(&s->cpu, s->cpu.t);
        s->sa1_nmifl = true;
        s->sa1_nmicl = true;
    }
    if (level) {
        w65816_set_irq(&s->cpu, 0);
    } else {
        w65816_set_irq(&s->cpu, s->timer_irqen ? rel(s, s->timer_next) : W65816_NEVER);
    }
}

/* The CPU's IRQ: the SA-1's request or the type 1 conversion's, each enabled. */
static void follow_cpu(SnesSa1 *s, EmuTime now)
{
    bool level = (s->cpu_irqfl && s->cpu_irqen) || (s->chdma_irqfl && s->chdma_irqen);
    if (!level) {
        s->cpu_irq_at = NEVER;
    } else if (s->cpu_irq_at == NEVER) {
        s->cpu_irq_at = now;
    }
}

/* ---- DMA, the arithmetic, the bit reader ---------------------------------------------- */

/* The SA-1's view of the ROM, the BW-RAM's offsets and the I-RAM's. */
static uint8_t dma_read(SnesSa1 *s, uint32_t address)
{
    switch (s->sd) {
    case 0: return s->rom[rom_offset(s, address)];
    case 1: return s->bwram != NULL ? bw_read(s, address) : 0;
    default: return s->iram[address & (SNES_SA1_IRAM - 1u)];
    }
}

/* ROM to the I-RAM or BW-RAM, the BW-RAM to the I-RAM, the I-RAM to the BW-RAM: at once,
 * the SA-1 halted for its time. */
static void dma_normal(SnesSa1 *s)
{
    bool valid = s->sd < 3u && (s->sd != (s->dd ? 1u : 2u)) && (s->dd ? s->bwram != NULL : true);
    unsigned cost = s->sd == 0 && !s->dd ? ACCESS : BWRAM;
    while (s->dtc != 0) {
        uint32_t source = s->dsa, target = s->dda;
        s->dtc--;
        s->dsa = (s->dsa + 1u) & 0xFFFFFFu;
        s->dda = (s->dda + 1u) & 0xFFFFFFu;
        if (valid) {
            uint8_t v = dma_read(s, source);
            if (s->dd) {
                s->bwram[target & (s->bwram_size - 1u)] = v;
            } else {
                s->iram[target & (SNES_SA1_IRAM - 1u)] = v;
            }
            s->cpu.t += cost;
        }
    }
    s->dma_irqfl = true;
    if (s->dma_irqen) {
        s->dma_irqcl = false;
    }
}

static void arithmetic(SnesSa1 *s)
{
    if (s->acm) {   /* cumulative sum: 40 bits, the overflow out */
        s->mr += (uint64_t)(int64_t)((int32_t)(int16_t)s->ma * (int16_t)s->mb);
        s->overflow = (s->mr >> 40) != 0;
        s->mr &= 0xFFFFFFFFFFull;
        s->mb = 0;
    } else if (!s->md) {   /* signed multiply */
        s->mr = (uint32_t)((int32_t)(int16_t)s->ma * (int16_t)s->mb);
        s->mb = 0;
    } else {   /* signed dividend, unsigned divisor */
        if (s->mb == 0) {
            s->mr = 0;
        } else {
            int32_t dividend = (int16_t)s->ma, divisor = s->mb;
            int32_t remainder = dividend >= 0 ? dividend % divisor
                                              : (dividend % divisor + divisor) % divisor;
            uint32_t quotient = (uint16_t)((dividend - remainder) / divisor);
            s->mr = (uint64_t)(uint16_t)remainder << 16 | quotient;
        }
        s->ma = 0;
        s->mb = 0;
    }
}

/* The bit reader's bus: the ROM, the BW-RAM (00h-3Fh 6000h, 40h-4Fh) and the I-RAM; FFh
 * elsewhere (never the registers). */
static uint8_t vbr_read(const SnesSa1 *s, uint32_t address)
{
    address &= 0xFFFFFFu;
    if (is_rom(address)) {
        return s->rom[rom_offset(s, address)];
    }
    if ((address & 0x40E000u) == 0x006000u || (address & 0xF00000u) == 0x400000u) {
        return s->bwram != NULL ? bw_read(s, address) : 0xFF;
    }
    if ((address & 0x40F800u) == 0x000000u || (address & 0x40F800u) == 0x003000u) {
        return s->iram[address & (SNES_SA1_IRAM - 1u)];
    }
    return 0xFF;
}

static uint32_t vbr_data(const SnesSa1 *s)
{
    uint32_t data = vbr_read(s, s->va) | (uint32_t)vbr_read(s, s->va + 1u) << 8 |
                    (uint32_t)vbr_read(s, s->va + 2u) << 16;
    return data >> s->vbit;
}

static void vbr_advance(SnesSa1 *s)
{
    s->vbit = (uint8_t)(s->vbit + s->vb);
    s->va = (s->va + (s->vbit >> 3)) & 0xFFFFFFu;
    s->vbit &= 7u;
}

/* ---- The SA-1's own map ----------------------------------------------------------------- */

static void map_sa1(SnesSa1 *s)
{
    bool protect = !s->swen && !s->cwen, bw = s->bwram != NULL && s->bwram_size >= W65816_PAGE_SIZE;
    unsigned page;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        uint32_t address = (uint32_t)page << W65816_PAGE_SHIFT;
        unsigned bank = address >> 16, block = (address >> 12) & 15u;
        const uint8_t *read = NULL;
        uint8_t speed = ACCESS;
        bool ram = false;
        if (!(bank & 0x40u)) {
            if (block == 0 || block == 3) {
                read = s->iram;
            } else if (block == 6 || block == 7) {
                speed = BWRAM;
                if (bw && !s->sw46) {
                    uint32_t at = (s->cbm & 0x1Fu) * 0x2000u + (block & 1u) * 0x1000u;
                    read = s->bwram + emu_rom_mirror(at, s->bwram_size);
                    ram = true;
                }
            } else if (block >= 8) {
                read = snes_sa1_rom_page(s, address);
            }
        } else if (bank >= 0xC0u) {
            read = snes_sa1_rom_page(s, address);
        } else if (bank < 0x70u) {
            speed = BWRAM;
            if (bw && bank < 0x60u) {
                read = s->bwram + emu_rom_mirror(address, s->bwram_size);
                ram = true;
            }
        }
        w65816_map(&s->cpu, page, read, ram && !protect ? (uint8_t *)read : NULL, speed);
    }
}

/* ---- Registers ------------------------------------------------------------------------- */

/* CDMA, SDA, DDA: either side's; DDA's high bytes start a DMA. */
static void write_shared(SnesSa1 *s, unsigned address, uint8_t value)
{
    switch (address) {
    case 0x2231:
        s->dmacb = (uint8_t)CORE_MIN(value & 3u, 2u);
        s->dmasize = (uint8_t)CORE_MIN((value >> 2) & 7u, 5u);
        s->chdend = (value & 0x80u) != 0;
        if (s->chdend) {
            s->cc1 = false;
        }
        break;
    case 0x2232: s->dsa = (s->dsa & 0xFFFF00u) | value; break;
    case 0x2233: s->dsa = (s->dsa & 0xFF00FFu) | (uint32_t)value << 8; break;
    case 0x2234: s->dsa = (s->dsa & 0x00FFFFu) | (uint32_t)value << 16; break;
    case 0x2235: s->dda = (s->dda & 0xFFFF00u) | value; break;
    case 0x2236:
        s->dda = (s->dda & 0xFF00FFu) | (uint32_t)value << 8;
        if (s->dmaen && !s->cden && !s->dd) {
            dma_normal(s);
        } else if (s->dmaen && s->cden && s->cdsel) {
            s->cc1 = true;
            s->chdma_irqfl = true;
        }
        break;
    case 0x2237:
        s->dda = (s->dda & 0x00FFFFu) | (uint32_t)value << 16;
        if (s->dmaen && !s->cden && s->dd) {
            dma_normal(s);
        }
        break;
    default: break;
    }
}

static void set_mmc(SnesSa1 *s, unsigned window, uint8_t value)
{
    s->mmc[window] = value & 7u;
    s->mmc_mode[window] = (value & 0x80u) != 0;
    s->map_changed = true;
    map_sa1(s);
}

static void write_ccnt(SnesSa1 *s, uint8_t value)
{
    bool resb = (value & 0x20u) != 0;
    if (s->sa1_resb && !resb) {   /* out of reset: from CRV */
        w65816_reset(&s->cpu);
        s->cpu.stopped = s->cpu.waiting = false;
        s->ciwp = 0;
    }
    s->smeg = value & 15u;
    s->sa1_nmi = (value & 0x10u) != 0;
    s->sa1_resb = resb;
    s->sa1_rdyb = (value & 0x40u) != 0;
    s->sa1_irq = (value & 0x80u) != 0;
    if (s->sa1_irq) {
        s->sa1_irqfl = true;
        if (s->sa1_irqen) {
            s->sa1_irqcl = false;
        }
    }
    if (s->sa1_nmi) {
        s->sa1_nmifl = true;
        if (s->sa1_nmien) {
            s->sa1_nmicl = false;
        }
    }
}

static void write_io_cpu(SnesSa1 *s, unsigned address, uint8_t value, EmuTime now)
{
    switch (address) {
    case 0x2200: write_ccnt(s, value); break;
    case 0x2201:
        s->chdma_irqen = (value & 0x20u) != 0;
        s->cpu_irqen = (value & 0x80u) != 0;
        break;
    case 0x2202:
        if (value & 0x20u) {
            s->chdma_irqfl = false;
        }
        if (value & 0x80u) {
            s->cpu_irqfl = false;
        }
        break;
    case 0x2203: s->crv = (uint16_t)((s->crv & 0xFF00u) | value); break;
    case 0x2204: s->crv = (uint16_t)((s->crv & 0x00FFu) | value << 8); break;
    case 0x2205: s->cnv = (uint16_t)((s->cnv & 0xFF00u) | value); break;
    case 0x2206: s->cnv = (uint16_t)((s->cnv & 0x00FFu) | value << 8); break;
    case 0x2207: s->civ = (uint16_t)((s->civ & 0xFF00u) | value); break;
    case 0x2208: s->civ = (uint16_t)((s->civ & 0x00FFu) | value << 8); break;
    case 0x2220: case 0x2221: case 0x2222: case 0x2223: set_mmc(s, address - 0x2220u, value); break;
    case 0x2224: s->sbm = value & 0x1Fu; break;
    case 0x2226: s->swen = (value & 0x80u) != 0; map_sa1(s); break;
    case 0x2228: s->bwp = value & 15u; break;
    case 0x2229: s->siwp = value; break;
    default: write_shared(s, address, value); break;
    }
    follow_sa1(s);
    follow_cpu(s, now);
}

static uint8_t read_io_cpu(const SnesSa1 *s, unsigned address, uint8_t bus)
{
    if (address != 0x2300u) {
        return bus;
    }
    return (uint8_t)(s->cmeg | (s->cpu_nvsw ? 0x10u : 0) | (s->chdma_irqfl ? 0x20u : 0) |
                     (s->cpu_ivsw ? 0x40u : 0) | (s->cpu_irqfl ? 0x80u : 0));
}

static void write_timer(SnesSa1 *s, unsigned address, uint8_t value, EmuTime now)
{
    switch (address) {
    case 0x2210:
        s->hen = (value & 1u) != 0;
        s->ven = (value & 2u) != 0;
        s->hvselb = (value & 0x80u) != 0;
        break;
    case 0x2211: s->timer_origin = now; break;
    case 0x2212: s->hcnt = (uint16_t)((s->hcnt & 0xFF00u) | value); break;
    case 0x2213: s->hcnt = (uint16_t)((s->hcnt & 0x00FFu) | value << 8); break;
    case 0x2214: s->vcnt = (uint16_t)((s->vcnt & 0xFF00u) | value); break;
    default: s->vcnt = (uint16_t)((s->vcnt & 0x00FFu) | value << 8); break;
    }
    s->timer_next = timer_after(s, now + 1u);
}

static void write_cie(SnesSa1 *s, uint8_t value)
{
    bool nmi = (value & 0x10u) != 0, dma = (value & 0x20u) != 0, timer = (value & 0x40u) != 0;
    bool irq = (value & 0x80u) != 0;
    if (!s->sa1_nmien && nmi && s->sa1_nmifl) {
        s->sa1_nmicl = false;
    }
    if (!s->dma_irqen && dma && s->dma_irqfl) {
        s->dma_irqcl = false;
    }
    if (!s->timer_irqen && timer && s->timer_irqfl) {
        s->timer_irqcl = false;
    }
    if (!s->sa1_irqen && irq && s->sa1_irqfl) {
        s->sa1_irqcl = false;
    }
    s->sa1_nmien = nmi;
    s->dma_irqen = dma;
    s->timer_irqen = timer;
    s->sa1_irqen = irq;
}

static void write_cic(SnesSa1 *s, uint8_t value)
{
    s->sa1_nmicl = (value & 0x10u) != 0;
    s->dma_irqcl = (value & 0x20u) != 0;
    s->timer_irqcl = (value & 0x40u) != 0;
    s->sa1_irqcl = (value & 0x80u) != 0;
    s->sa1_nmifl = s->sa1_nmifl && !s->sa1_nmicl;
    s->dma_irqfl = s->dma_irqfl && !s->dma_irqcl;
    s->timer_irqfl = s->timer_irqfl && !s->timer_irqcl;
    s->sa1_irqfl = s->sa1_irqfl && !s->sa1_irqcl;
}

static void write_io_sa1(SnesSa1 *s, unsigned address, uint8_t value, EmuTime now)
{
    timer_update(s, now);
    switch (address) {
    case 0x2209:
        s->cmeg = value & 15u;
        s->cpu_nvsw = (value & 0x10u) != 0;
        s->cpu_ivsw = (value & 0x40u) != 0;
        if (value & 0x80u) {
            s->cpu_irqfl = true;
        }
        break;
    case 0x220A: write_cie(s, value); break;
    case 0x220B: write_cic(s, value); break;
    case 0x220C: s->snv = (uint16_t)((s->snv & 0xFF00u) | value); break;
    case 0x220D: s->snv = (uint16_t)((s->snv & 0x00FFu) | value << 8); break;
    case 0x220E: s->siv = (uint16_t)((s->siv & 0xFF00u) | value); break;
    case 0x220F: s->siv = (uint16_t)((s->siv & 0x00FFu) | value << 8); break;
    case 0x2210: case 0x2211: case 0x2212: case 0x2213: case 0x2214: case 0x2215:
        write_timer(s, address, value, now);
        break;
    case 0x2225:
        s->cbm = value & 0x7Fu;
        s->sw46 = (value & 0x80u) != 0;
        map_sa1(s);
        break;
    case 0x2227: s->cwen = (value & 0x80u) != 0; map_sa1(s); break;
    case 0x222A: s->ciwp = value; break;
    case 0x2230:
        s->sd = value & 3u;
        s->dd = (value & 4u) != 0;
        s->cdsel = (value & 0x10u) != 0;
        s->cden = (value & 0x20u) != 0;
        s->dmaen = (value & 0x80u) != 0;
        if (!s->dmaen) {
            s->cc2_line = 0;
        }
        break;
    case 0x2238: s->dtc = (uint16_t)((s->dtc & 0xFF00u) | value); break;
    case 0x2239: s->dtc = (uint16_t)((s->dtc & 0x00FFu) | value << 8); break;
    case 0x223F: s->bbf = (value & 0x80u) != 0; break;
    case 0x2250:
        s->md = (value & 1u) != 0;
        s->acm = (value & 2u) != 0;
        if (s->acm) {
            s->mr = 0;
        }
        break;
    case 0x2251: s->ma = (uint16_t)((s->ma & 0xFF00u) | value); break;
    case 0x2252: s->ma = (uint16_t)((s->ma & 0x00FFu) | value << 8); break;
    case 0x2253: s->mb = (uint16_t)((s->mb & 0xFF00u) | value); break;
    case 0x2254: s->mb = (uint16_t)((s->mb & 0x00FFu) | value << 8); arithmetic(s); break;
    case 0x2258:
        s->vb = value & 15u ? value & 15u : 16u;
        s->hl = (value & 0x80u) != 0;
        if (!s->hl) {
            vbr_advance(s);
        }
        break;
    case 0x2259: s->va = (s->va & 0xFFFF00u) | value; break;
    case 0x225A: s->va = (s->va & 0xFF00FFu) | (uint32_t)value << 8; break;
    case 0x225B: s->va = (s->va & 0x00FFFFu) | (uint32_t)value << 16; s->vbit = 0; break;
    default:
        if (address >= 0x2240u && address <= 0x224Fu) {   /* BRF: a line at 2247h, 224Fh */
            s->brf[address & 15u] = value;
            if ((address & 7u) == 7u && s->dmaen && s->cden && !s->cdsel) {
                cc2(s);
            }
        } else {
            write_shared(s, address, value);
        }
        break;
    }
    follow_sa1(s);
    follow_cpu(s, now);
}

static uint8_t read_io_sa1(SnesSa1 *s, unsigned address, EmuTime now)
{
    timer_update(s, now);
    switch (address) {
    case 0x2301:
        return (uint8_t)(s->smeg | (s->sa1_nmifl ? 0x10u : 0) | (s->dma_irqfl ? 0x20u : 0) |
                         (s->timer_irqfl ? 0x40u : 0) | (s->sa1_irqfl ? 0x80u : 0));
    case 0x2302: {   /* the counters latched */
        uint64_t c = now - s->timer_origin;
        uint64_t line = s->hvselb ? LINEAR_LINE : HV_LINE;
        uint64_t lines = s->hvselb ? LINEAR_LINES : s->lines;
        s->hcr = (uint16_t)((c % line) >> 2);
        s->vcr = (uint16_t)((c / line) % lines);
        return (uint8_t)s->hcr;
    }
    case 0x2303: return (uint8_t)(s->hcr >> 8);
    case 0x2304: return (uint8_t)s->vcr;
    case 0x2305: return (uint8_t)(s->vcr >> 8);
    case 0x2306: case 0x2307: case 0x2308: case 0x2309: case 0x230A:
        return (uint8_t)(s->mr >> ((address - 0x2306u) * 8u));
    case 0x230B: return s->overflow ? 0x80u : 0;
    case 0x230C: return (uint8_t)vbr_data(s);
    case 0x230D: {
        uint8_t v = (uint8_t)(vbr_data(s) >> 8);
        if (s->hl) {
            vbr_advance(s);
        }
        return v;
    }
    default: return 0xFF;
    }
}

/* ---- The SA-1's bus --------------------------------------------------------------------- */

static bool in_io(uint32_t address)
{
    return (address & 0x40FE00u) == 0x002200u;
}

static uint8_t on_read(void *user, W65816 *c, uint32_t address)
{
    SnesSa1 *s = (SnesSa1 *)user;
    unsigned bank = address >> 16;
    if (in_io(address)) {
        return read_io_sa1(s, 0x2200u | (address & 0x1FFu), now_of(s));
    }
    if (s->bwram == NULL) {
        return c->data;
    }
    if (!(bank & 0x40u) && (address & 0xE000u) == 0x6000u) {
        uint32_t at = (s->sw46 ? s->cbm : s->cbm & 0x1Fu) * 0x2000u + (address & 0x1FFFu);
        return s->sw46 ? bitmap_read(s, at) : bw_read(s, at);
    }
    if ((bank & 0xF0u) == 0x60u) {
        return bitmap_read(s, address);
    }
    if ((bank & 0xE0u) == 0x40u) {
        return bw_read(s, address);
    }
    return c->data;
}

static void on_write(void *user, W65816 *c, uint32_t address, uint8_t value)
{
    SnesSa1 *s = (SnesSa1 *)user;
    unsigned bank = address >> 16;
    CORE_UNUSED(c);
    if (!(bank & 0x40u) && ((address & 0xF800u) == 0 || (address & 0xF800u) == 0x3000u)) {
        iram_write(s, address, value, s->ciwp);
    } else if (in_io(address)) {
        write_io_sa1(s, 0x2200u | (address & 0x1FFu), value, now_of(s));
    } else if (s->bwram == NULL) {
        return;
    } else if (!(bank & 0x40u) && (address & 0xE000u) == 0x6000u) {
        if (s->sw46) {
            bitmap_write(s, s->cbm * 0x2000u + (address & 0x1FFFu), value);
        } else {
            bw_write(s, (s->cbm & 0x1Fu) * 0x2000u + (address & 0x1FFFu), value);
        }
    } else if ((bank & 0xF0u) == 0x60u) {
        bitmap_write(s, address, value);
    } else if ((bank & 0xE0u) == 0x40u) {
        bw_write(s, address, value);
    }
}

/* Its vectors: the reset's from CRV, NMI's from CNV, IRQ's from CIV. */
static uint8_t on_vector(void *user, W65816 *c, uint16_t address, uint8_t value)
{
    const SnesSa1 *s = (const SnesSa1 *)user;
    uint16_t v;
    CORE_UNUSED(c);
    switch (address & 0xFFFEu) {
    case W65816_VECTOR_RESET: v = s->crv; break;
    case W65816_VECTOR_NMI: case W65816_VECTOR_NMI_NATIVE: v = s->cnv; break;
    case W65816_VECTOR_IRQ: case W65816_VECTOR_IRQ_NATIVE: v = s->civ; break;
    default: return value;
    }
    return (uint8_t)(address & 1u ? v >> 8 : v);
}

/* ---- Running ---------------------------------------------------------------------------- */

void snes_sa1_init(SnesSa1 *s, const uint8_t *rom, uint32_t rom_size, uint8_t *bwram,
                   uint32_t bwram_size, unsigned lines)
{
    W65816Bus bus;
    memset(s, 0, sizeof *s);
    s->rom = rom;
    s->rom_size = rom_size;
    s->bwram = bwram_size != 0 ? bwram : NULL;
    s->bwram_size = bwram_size;
    s->lines = lines;
    memset(&bus, 0, sizeof bus);
    bus.user = s;
    bus.read = on_read;
    bus.write = on_write;
    bus.vector = on_vector;
    w65816_init(&s->cpu, &bus);
    s->cpu.io_cycles = ACCESS;
}

void snes_sa1_reset(SnesSa1 *s, EmuTime now)
{
    static const uint8_t MMC[4] = { 0, 1, 2, 3 };
    w65816_rebase(&s->cpu, s->cpu.t);
    w65816_reset(&s->cpu);
    w65816_nmi(&s->cpu, W65816_NEVER);
    s->cpu.stopped = s->cpu.waiting = false;
    s->base = now;
    memset(s->iram, 0, sizeof s->iram);
    s->sa1_irq = s->sa1_rdyb = s->sa1_nmi = false;
    s->sa1_resb = true;
    s->smeg = s->cmeg = 0;
    s->cpu_irqen = s->chdma_irqen = false;
    s->crv = s->cnv = s->civ = s->snv = s->siv = 0;
    s->cpu_ivsw = s->cpu_nvsw = false;
    s->sa1_irqen = s->timer_irqen = s->dma_irqen = s->sa1_nmien = false;
    s->sa1_irqcl = s->timer_irqcl = s->dma_irqcl = s->sa1_nmicl = false;
    s->cpu_irqfl = s->chdma_irqfl = false;
    s->sa1_irqfl = s->timer_irqfl = s->dma_irqfl = s->sa1_nmifl = false;
    s->hvselb = s->ven = s->hen = false;
    s->hcnt = s->vcnt = s->hcr = s->vcr = 0;
    s->timer_origin = now;
    s->timer_next = NEVER;
    memcpy(s->mmc, MMC, sizeof MMC);
    memset(s->mmc_mode, 0, sizeof s->mmc_mode);
    s->sbm = s->cbm = 0;
    s->bwp = 0x0F;
    s->siwp = s->ciwp = 0;
    s->sw46 = s->swen = s->cwen = false;
    s->dmaen = s->cden = s->cdsel = s->dd = s->chdend = s->cc1 = false;
    s->sd = s->dmasize = s->dmacb = 0;
    s->dsa = s->dda = 0;
    s->dtc = 0;
    s->bbf = false;
    memset(s->brf, 0, sizeof s->brf);
    s->cc2_line = 0;
    s->acm = s->md = s->overflow = false;
    s->ma = s->mb = 0;
    s->mr = 0;
    s->hl = false;
    s->vb = 16;
    s->vbit = 0;
    s->va = 0;
    s->cpu_irq_at = NEVER;
    s->map_changed = true;
    map_sa1(s);
    follow_sa1(s);
}

bool snes_sa1_running(const SnesSa1 *s)
{
    return !s->sa1_resb && !s->sa1_rdyb && !s->cpu.stopped;
}

void snes_sa1_catch_up(SnesSa1 *s, EmuTime now)
{
    while (now > now_of(s)) {
        EmuTime to = CORE_MIN(now, s->base + CHUNK);
        if (snes_sa1_running(s)) {
            w65816_run(&s->cpu, (uint32_t)(to - s->base));
        } else {
            s->cpu.t = (uint32_t)(to - s->base);
        }
        if (s->cpu.t >= REBASE) {
            uint32_t done = s->cpu.t;
            w65816_rebase(&s->cpu, done);
            s->base += done;
            follow_sa1(s);
        }
    }
}

uint8_t snes_sa1_read(SnesSa1 *s, uint32_t address, uint8_t bus, EmuTime now)
{
    unsigned offset = address & 0xFFFFu;
    snes_sa1_catch_up(s, now);
    if (is_rom(address)) {
        return s->rom[rom_offset(s, address)];
    }
    if (offset >= 0x2200u && offset < 0x2400u) {
        return read_io_cpu(s, 0x2200u | (offset & 0x1FFu), bus);
    }
    if (offset >= 0x3000u && offset < 0x3800u) {
        return s->iram[offset & (SNES_SA1_IRAM - 1u)];
    }
    if (offset >= 0x6000u && offset < 0x8000u && s->bwram != NULL) {
        uint32_t at = s->sbm * 0x2000u + (offset & 0x1FFFu);
        return s->cc1 ? cc1_read(s, at) : bw_read(s, at);
    }
    return bus;
}

void snes_sa1_write(SnesSa1 *s, uint32_t address, uint8_t value, EmuTime now)
{
    unsigned offset = address & 0xFFFFu;
    snes_sa1_catch_up(s, now);
    if (offset >= 0x2200u && offset < 0x2400u) {
        write_io_cpu(s, 0x2200u | (offset & 0x1FFu), value, now);
    } else if (offset >= 0x3000u && offset < 0x3800u) {
        iram_write(s, offset, value, s->siwp);
    } else if (offset >= 0x6000u && offset < 0x8000u && s->bwram != NULL) {
        bw_write(s, s->sbm * 0x2000u + (offset & 0x1FFFu), value);
    }
}

uint8_t snes_sa1_read_bwram(SnesSa1 *s, uint32_t offset, EmuTime now)
{
    snes_sa1_catch_up(s, now);
    return s->cc1 ? cc1_read(s, offset) : bw_read(s, offset);
}

void snes_sa1_write_bwram(SnesSa1 *s, uint32_t offset, uint8_t value, EmuTime now)
{
    snes_sa1_catch_up(s, now);
    bw_write(s, offset, value);
}

uint8_t snes_sa1_cpu_vector(SnesSa1 *s, uint16_t address, uint8_t value, EmuTime now)
{
    snes_sa1_catch_up(s, now);
    if (s->cpu_nvsw && (address & 0xFFFEu) == W65816_VECTOR_NMI_NATIVE) {
        return (uint8_t)(address & 1u ? s->snv >> 8 : s->snv);
    }
    if (s->cpu_ivsw && (address & 0xFFFEu) == W65816_VECTOR_IRQ_NATIVE) {
        return (uint8_t)(address & 1u ? s->siv >> 8 : s->siv);
    }
    return value;
}
