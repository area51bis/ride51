/*
 * emu/nes/nes_cart.c - Cartridges and mappers (see nes_cart.h).
 */
#include "emu/nes/nes_cart.h"
#include "emu/nes/nes_mapper.h"

#include "core/alloc.h"

#include <string.h>

#define PRG_UNIT     0x4000u
#define CHR_UNIT     0x2000u
#define INES_RAM     0x2000u   /* iNES's PRG RAM */
#define CHR_RAM      0x2000u   /* CHR RAM when the header has no CHR ROM (iNES) */
#define FOUR_SIZE    0x0800u

/* Header bytes and bits. */
#define F6_VERTICAL  0x01u
#define F6_BATTERY   0x02u
#define F6_TRAINER   0x04u
#define F6_FOUR      0x08u
#define F7_NES2_MASK 0x0Cu
#define F7_NES2      0x08u

/* ---- Banks ---------------------------------------------------------------------- */

#define PRG_8K  NES_PRG_BANK
#define PRG_16K (2u * NES_PRG_BANK)

/* The PRG's 8 KB slot `slot` (0-3: 8000h-E000h) shows 8 KB bank `bank`. */
void nes_prg_8k(NesCart *c, unsigned slot, unsigned bank)
{
    c->prg_bank[slot] = (bank * PRG_8K) & c->prg_mask;
}

/* `count` slots from `slot` show the bank of that many slots `bank`. */
void nes_prg_banks(NesCart *c, unsigned slot, unsigned count, unsigned bank)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        nes_prg_8k(c, slot + i, bank * count + i);
    }
}

/* `count` CHR pages (1 KB) from `page` show the bank of that many pages `bank`. */
void nes_chr_banks(NesCart *c, unsigned page, unsigned count, unsigned bank)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        c->chr_bank[page + i] = ((bank * count + i) * NES_CHR_BANK) & c->chr_mask;
    }
}

/* The last bank of `size` bytes. */
unsigned nes_prg_last(const NesCart *c, uint32_t size)
{
    return c->prg_size / size - 1u;
}

/* A write to ROM that the ROM's own output fights (bus conflicts): the bits both drive. */
uint8_t nes_cart_conflict(const NesCart *c, uint16_t address, uint8_t value)
{
    if (c->conflicts) {
        value &= nes_cart_prg(c, (address >> 13) & 3u)[address & (PRG_8K - 1u)];
    }
    return value;
}

/* ---- The mappers ---------------------------------------------------------------- */

/* NROM, and every mapper's start: the PRG and CHR as they come, the header's mirroring, the
 * RAM on. */
void nes_mapper_start(NesCart *c)
{
    nes_prg_banks(c, 0, 4, 0);
    nes_chr_banks(c, 0, 8, 0);
    c->prg_ram = 0;
    c->mirroring = c->wired;
    c->low_bank = 0;
    c->low_rom = false;
    c->low_locked = 0;
    c->chr_vram = 0;
    c->chr_latched = false;
    c->spr_split = false;
    c->ex_attr = false;
    c->ram_on = true;
    c->ram_writable = true;
    c->irq = false;
}

/* MMC1: the 256 KB half and the RAM's bank in the CHR register in use (its bits 4, and 2-3
 * or 3), the PRG's 16 KB mode with the first or the last fixed, or 32 KB. */
static void mmc1_update(NesCart *c)
{
    static const NesMirroring MIRRORS[4] = {
        NES_MIRROR_SINGLE_A, NES_MIRROR_SINGLE_B, NES_MIRROR_VERTICAL, NES_MIRROR_HORIZONTAL,
    };
    const NesMmc1 *s = &c->state.mmc1;
    bool four_k = (s->control & 0x10u) != 0;
    unsigned outer = s->chr[s->chr_last && four_k ? 1 : 0];
    unsigned half = c->prg_size > 0x40000u ? outer & 0x10u : 0u, bank = half | (s->prg & 0x0Fu);
    unsigned mode = (s->control >> 2) & 3u;
    if (mode < 2u) {
        nes_prg_banks(c, 0, 4, bank >> 1);
    } else {
        nes_prg_banks(c, 0, 2, mode == 2u ? half : bank);
        nes_prg_banks(c, 2, 2, mode == 2u ? bank : half | 0x0Fu);
    }
    if (four_k) {
        nes_chr_banks(c, 0, 4, s->chr[0]);
        nes_chr_banks(c, 4, 4, s->chr[1]);
    } else {
        nes_chr_banks(c, 0, 8, s->chr[0] >> 1);
    }
    c->mirroring = MIRRORS[s->control & 3u];
    c->ram_on = (s->prg & 0x10u) == 0;
    c->low_bank = c->ram_size > 0x4000u   ? ((outer >> 2) & 3u) * 0x2000u
                  : c->ram_size > 0x2000u ? ((outer >> 3) & 1u) * 0x2000u
                                          : 0u;
}

static void mmc1_reset(NesCart *c)
{
    nes_mapper_start(c);
    c->state.mmc1.control = 0x0C;   /* 16 KB, the last fixed */
    c->state.mmc1.written = UINT64_MAX;
    mmc1_update(c);
}

static unsigned mmc1_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesMmc1 *s = &c->state.mmc1;
    uint64_t since = cycle - s->written;
    unsigned reg;
    s->written = cycle;
    if (address < 0x8000u || since < 2u) {
        return 0;
    }
    if (value & 0x80u) {
        s->shift = 0;
        s->writes = 0;
        s->control |= 0x0Cu;
        mmc1_update(c);
        return NES_CART_BANKS;
    }
    s->shift = (uint8_t)(s->shift >> 1 | (value & 1u) << 4);
    if (++s->writes < 5u) {
        return 0;
    }
    reg = (address >> 13) & 3u;
    if (reg == 0) {
        s->control = s->shift;
    } else if (reg == 3u) {
        s->prg = s->shift;
    } else {
        s->chr[reg - 1u] = s->shift;
        s->chr_last = reg == 2u;
    }
    s->shift = 0;
    s->writes = 0;
    mmc1_update(c);
    return NES_CART_BANKS;
}

/* UxROM: 16 KB at 8000h, the last at C000h. */
static void uxrom_reset(NesCart *c)
{
    nes_mapper_start(c);
    nes_prg_banks(c, 2, 2, nes_prg_last(c, PRG_16K));
}

static unsigned uxrom_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    CORE_UNUSED(cycle);
    if (address < 0x8000u) {
        return 0;
    }
    nes_prg_banks(c, 0, 2, nes_cart_conflict(c, address, value));
    return NES_CART_BANKS;
}

/* CNROM: 8 KB of CHR. */
static unsigned cnrom_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    CORE_UNUSED(cycle);
    if (address < 0x8000u) {
        return 0;
    }
    nes_chr_banks(c, 0, 8, nes_cart_conflict(c, address, value));
    return NES_CART_BANKS;
}

/* MMC3: R6 at 8000h or C000h (the other the second last), R7 at A000h, the last at E000h;
 * R0-R1 2 KB and R2-R5 1 KB of CHR, the halves swapped by 8000h's bit 7. */
static void mmc3_update(NesCart *c)
{
    const NesMmc3 *s = &c->state.mmc3;
    unsigned swap = (s->select & 0x40u) ? 2u : 0u, flip = (s->select & 0x80u) ? 4u : 0u, i;
    nes_prg_8k(c, 0 ^ swap, s->banks[6]);
    nes_prg_8k(c, 1, s->banks[7]);
    nes_prg_8k(c, 2 ^ swap, nes_prg_last(c, PRG_8K) - 1u);
    nes_prg_8k(c, 3, nes_prg_last(c, PRG_8K));
    nes_chr_banks(c, 0 ^ flip, 2, s->banks[0] >> 1);
    nes_chr_banks(c, 2 ^ flip, 2, s->banks[1] >> 1);
    for (i = 0; i < 4; i++) {
        nes_chr_banks(c, (4u + i) ^ flip, 1, s->banks[2 + i]);
    }
    if (c->wired != NES_MIRROR_FOUR) {
        c->mirroring = (s->mirroring & 1u) ? NES_MIRROR_HORIZONTAL : NES_MIRROR_VERTICAL;
    }
    c->ram_on = (s->protect & 0x80u) != 0;
    c->ram_writable = (s->protect & 0x40u) == 0;
}

static void mmc3_reset(NesCart *c)
{
    static const uint8_t BANKS[8] = { 0, 2, 4, 5, 6, 7, 0, 1 };
    NesMmc3 *s = &c->state.mmc3;
    nes_mapper_start(c);
    memcpy(s->banks, BANKS, sizeof BANKS);
    s->protect = 0x80;   /* the RAM on: not every game turns it on */
    mmc3_update(c);
}

static unsigned mmc3_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesMmc3 *s = &c->state.mmc3;
    CORE_UNUSED(cycle);
    switch (address & 0xE001u) {
    case 0x8000:
        s->select = value;
        break;
    case 0x8001:
        s->banks[s->select & 7u] = value;
        break;
    case 0xA000:
        s->mirroring = value;
        break;
    case 0xA001:
        s->protect = value;
        break;
    case 0xC000:
        s->latch = value;
        return NES_CART_IRQ;
    case 0xC001:
        s->counter = 0;
        s->reload = true;
        return NES_CART_IRQ;
    case 0xE000:
        s->enabled = false;
        c->irq = false;
        return NES_CART_IRQ;
    case 0xE001:
        s->enabled = true;
        return NES_CART_IRQ;
    default:
        return 0;   /* 4020h-7FFFh */
    }
    mmc3_update(c);
    return NES_CART_BANKS;
}

/* The counter clocked: reloaded at 0 or when asked, else counted down; the IRQ at 0 (the
 * MMC3A's: not after a reload unasked). */
static void mmc3_a12_rise(NesCart *c)
{
    NesMmc3 *s = &c->state.mmc3;
    unsigned before = s->counter;
    bool reload = s->reload;
    s->counter = before == 0 || reload ? s->latch : (uint8_t)(before - 1u);
    s->reload = false;
    if (s->counter == 0 && s->enabled && (!c->old_irq || before > 0 || reload)) {
        c->irq = true;
    }
}

static unsigned mmc3_irq_rises(const NesCart *c)
{
    const NesMmc3 *s = &c->state.mmc3;
    if (!s->enabled || c->irq) {
        return 0;
    }
    if (s->counter > 0 && !s->reload) {
        return s->counter;
    }
    if (s->latch > 0) {
        return s->latch + 1u;
    }
    return !c->old_irq || s->reload ? 1u : 0u;   /* the MMC3A: 0 reloaded unasked, none */
}

/* MMC2 and MMC4: A000h the PRG bank (8 KB with the last three fixed, or 16 KB with the last
 * fixed), B000h-E000h the CHR's 4 KB banks (the first half's FDh and FEh, the second's),
 * F000h the mirroring; the latches the PPU's (the MMC2's first half by row 0 only). */
static void mmc2_update(NesCart *c)
{
    const NesMmc2 *s = &c->state.mmc2;
    unsigned half, which;
    if (c->number == 9u) {
        unsigned last = nes_prg_last(c, PRG_8K), slot;
        nes_prg_8k(c, 0, s->prg & 0x0Fu);
        for (slot = 1; slot < 4u; slot++) {
            nes_prg_8k(c, slot, last - 3u + slot);
        }
    } else {
        nes_prg_banks(c, 0, 2, s->prg & 0x0Fu);
        nes_prg_banks(c, 2, 2, nes_prg_last(c, PRG_16K));
    }
    for (half = 0; half < 2u; half++) {
        for (which = 0; which < 2u; which++) {
            c->chr_latch[half][which] = (s->chr[half][which] & 0x1Fu) * 0x1000u & c->chr_mask;
        }
    }
    c->chr_latched = true;
    c->latch_rows = c->number == 9u ? 2u : 3u;
    c->mirroring = (s->mirroring & 1u) ? NES_MIRROR_HORIZONTAL : NES_MIRROR_VERTICAL;
}

static void mmc2_reset(NesCart *c)
{
    nes_mapper_start(c);
    mmc2_update(c);
}

static unsigned mmc2_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesMmc2 *s = &c->state.mmc2;
    unsigned reg = address >> 12;
    CORE_UNUSED(cycle);
    if (reg < 0xAu) {
        return 0;
    }
    if (reg == 0xAu) {
        s->prg = value;
    } else if (reg == 0xFu) {
        s->mirroring = value;
    } else {
        s->chr[(reg - 0xBu) >> 1][(reg - 0xBu) & 1u] = value;
    }
    mmc2_update(c);
    return NES_CART_BANKS;
}

/* AxROM: 32 KB of PRG, the first or the second screen. */
static void axrom_reset(NesCart *c)
{
    nes_mapper_start(c);
    c->mirroring = NES_MIRROR_SINGLE_A;
}

static unsigned axrom_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    CORE_UNUSED(cycle);
    if (address < 0x8000u) {
        return 0;
    }
    value = nes_cart_conflict(c, address, value);
    nes_prg_banks(c, 0, 4, value & 0x0Fu);
    c->mirroring = (value & 0x10u) ? NES_MIRROR_SINGLE_B : NES_MIRROR_SINGLE_A;
    return NES_CART_BANKS;
}

#define DISCRETE (NES_SUB(0) | NES_SUB(1) | NES_SUB(2))   /* 2: bus conflicts, 1: none */
#define NO_TIMER NULL, NULL, NULL   /* read, sync, IRQ at */
#define NO_A12   NULL, NULL         /* A12 rise, IRQ rises */
#define NO_SOUND NULL

/* number, name, submappers, conflicts, old IRQ, reset, write, read, sync, IRQ at, A12 rise,
 * IRQ rises, sound. */
static const NesMapper NROM = {
    0, "NROM", NES_SUB(0), 0, 0, nes_mapper_start, NULL, NO_TIMER, NO_A12, NO_SOUND,
};
static const NesMapper MMC1 = {
    1, "MMC1", NES_SUB(0), 0, 0, mmc1_reset, mmc1_write, NO_TIMER, NO_A12, NO_SOUND,
};
static const NesMapper UXROM = {
    2, "UxROM", DISCRETE, 2, 0, uxrom_reset, uxrom_write, NO_TIMER, NO_A12, NO_SOUND,
};
static const NesMapper CNROM = {
    3, "CNROM", DISCRETE, 2, 0, nes_mapper_start, cnrom_write, NO_TIMER, NO_A12, NO_SOUND,
};
static const NesMapper MMC3 = {
    4, "MMC3", NES_SUB(0) | NES_SUB(4), 0, 4, mmc3_reset, mmc3_write, NO_TIMER, mmc3_a12_rise,
    mmc3_irq_rises, NO_SOUND,
};
static const NesMapper MMC2 = {
    9, "MMC2", NES_SUB(0), 0, 0, mmc2_reset, mmc2_write, NO_TIMER, NO_A12, NO_SOUND,
};
static const NesMapper MMC4 = {
    10, "MMC4", NES_SUB(0), 0, 0, mmc2_reset, mmc2_write, NO_TIMER, NO_A12, NO_SOUND,
};
static const NesMapper AXROM = {
    7, "AxROM", DISCRETE, 2, 0, axrom_reset, axrom_write, NO_TIMER, NO_A12, NO_SOUND,
};

/* Every mapper: this file's, then the other files'. */
const NesMapper *const nes_mappers[] = {
    &NROM, &MMC1, &UXROM, &CNROM, &MMC3, &AXROM, &MMC2, &MMC4,
    &nes_mapper_vrc4_21, &nes_mapper_vrc2_22, &nes_mapper_vrc4_23, &nes_mapper_vrc4_25,
    &nes_mapper_vrc6_24, &nes_mapper_vrc6_26, &nes_mapper_fme7, &nes_mapper_n163,
    &nes_mapper_mmc5,
};
const unsigned nes_mapper_count = CORE_ARRAY_COUNT(nes_mappers);

const NesMapper *nes_mapper_find(unsigned number)
{
    unsigned i;
    for (i = 0; i < nes_mapper_count; i++) {
        if (nes_mappers[i]->number == number) {
            return nes_mappers[i];
        }
    }
    return NULL;
}

/* ---- Files ---------------------------------------------------------------------- */

static uint32_t power_of_two(uint64_t size, uint32_t least)
{
    uint32_t p = least;
    while (p < size) {
        p <<= 1;
    }
    return p;
}

/* A ROM's size: NES 2.0's MSB nibble 0Fh says 2^E * (MM * 2 + 1) with the LSB EEEEEEMM. */
static uint64_t rom_size(uint8_t lsb, unsigned msb, uint32_t unit)
{
    if (msb == 0x0Fu) {
        return ((uint64_t)1 << (lsb >> 2)) * ((lsb & 3u) * 2u + 1u);
    }
    return ((uint64_t)msb << 8 | lsb) * unit;
}

/* NES 2.0's RAM sizes: a shift count, 0 none, else 64 << n. */
static uint32_t shift_size(unsigned n)
{
    return n == 0 ? 0u : 64u << n;
}

/* `size` bytes into a block of `block` (a power of two), repeated to fill it. */
static uint8_t *repeated(const uint8_t *bytes, uint32_t size, uint32_t block)
{
    uint8_t *out = (uint8_t *)core_alloc_zero(block);
    uint32_t at;
    for (at = 0; size > 0 && at < block; at += size) {
        memcpy(out + at, bytes, block - at < size ? block - at : size);
    }
    return out;
}

static const char *const REGIONS[] = { "NTSC", "PAL", "multi-region", "Dendy" };

const char *nes_region_name(NesRegion region)
{
    return REGIONS[region & 3u];
}

CoreStatus nes_cart_open(NesCart *c, const uint8_t *bytes, size_t size, CoreError *err)
{
    uint8_t f6, f7;
    uint64_t prg, chr, need;
    uint32_t ram, chr_ram;
    unsigned number;
    const NesMapper *mapper;
    memset(c, 0, sizeof *c);
    if (size < NES_HEADER_SIZE || memcmp(bytes, "NES\x1A", 4) != 0) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not an NES file (no iNES header)");
    }
    f6 = bytes[6];
    f7 = bytes[7];
    c->nes2 = (f7 & F7_NES2_MASK) == F7_NES2;
    number = f6 >> 4;
    if (c->nes2) {
        number |= (unsigned)(f7 & 0xF0u) | (unsigned)(bytes[8] & 0x0Fu) << 8;
        c->submapper = bytes[8] >> 4;
        prg = rom_size(bytes[4], bytes[9] & 0x0Fu, PRG_UNIT);
        chr = rom_size(bytes[5], bytes[9] >> 4, CHR_UNIT);
        ram = shift_size(bytes[10] & 0x0Fu) + shift_size(bytes[10] >> 4);
        chr_ram = shift_size(bytes[11] & 0x0Fu) + shift_size(bytes[11] >> 4);
        c->region = (NesRegion)(bytes[12] & 3u);
    } else {
        static const uint8_t ZEROS[4] = { 0, 0, 0, 0 };
        if (memcmp(bytes + 12, ZEROS, sizeof ZEROS) == 0) {
            number |= f7 & 0xF0u;   /* else junk there: only the low nibble is sure */
        }
        prg = (uint64_t)bytes[4] * PRG_UNIT;
        chr = (uint64_t)bytes[5] * CHR_UNIT;
        ram = INES_RAM;
        chr_ram = chr == 0 ? CHR_RAM : 0u;
    }
    c->number = (uint16_t)number;
    c->battery = (f6 & F6_BATTERY) != 0;
    c->trainer = (f6 & F6_TRAINER) != 0;
    c->wired = (f6 & F6_FOUR) ? NES_MIRROR_FOUR
               : (f6 & F6_VERTICAL) ? NES_MIRROR_VERTICAL
                                    : NES_MIRROR_HORIZONTAL;
    mapper = nes_mapper_find(number);
    if (mapper == NULL) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "mapper %u is not supported",
                              number);
    }
    if (!((mapper->submappers >> c->submapper) & 1u)) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED,
                              "mapper %u's submapper %u is not supported", number,
                              (unsigned)c->submapper);
    }
    need = NES_HEADER_SIZE + (c->trainer ? NES_TRAINER_SIZE : 0u) + prg + chr;
    if (prg == 0 || prg > NES_CART_MAX || chr > NES_CART_MAX) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "the header's sizes are wrong");
    }
    if (size < need) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "%zu bytes, fewer than the header's %llu", size,
                              (unsigned long long)need);
    }
    bytes += NES_HEADER_SIZE;
    if (c->trainer) {
        memcpy(c->trainer_data, bytes, NES_TRAINER_SIZE);
        bytes += NES_TRAINER_SIZE;
        ram = ram < INES_RAM ? INES_RAM : ram;   /* the trainer is at 7000h */
    }
    if (!c->nes2 && mapper->ines_ram != 0) {
        ram = mapper->ines_ram;
    }
    c->mapper = mapper;
    c->conflicts = mapper->conflicts != 0 && c->submapper == mapper->conflicts;
    c->old_irq = mapper->old_irq != 0 && c->submapper == mapper->old_irq;
    c->prg_size = (uint32_t)prg;
    c->prg_mask = power_of_two(prg, NES_PRG_BANK) - 1u;
    c->prg = repeated(bytes, c->prg_size, c->prg_mask + 1u);
    bytes += prg;
    c->chr_ram = chr == 0;
    c->chr_size = c->chr_ram ? (chr_ram != 0 ? chr_ram : CHR_RAM) : (uint32_t)chr;
    c->chr_mask = power_of_two(c->chr_size, 0x2000u) - 1u;
    c->chr = c->chr_ram ? (uint8_t *)core_alloc_zero(c->chr_mask + 1u)
                        : repeated(bytes, c->chr_size, c->chr_mask + 1u);
    if (ram != 0) {
        c->ram_size = ram;
        c->ram_mask = power_of_two(ram, 0x800u) - 1u;
        c->ram = (uint8_t *)core_alloc_zero(c->ram_mask + 1u);
    }
    if (c->wired == NES_MIRROR_FOUR) {
        c->four = (uint8_t *)core_alloc_zero(FOUR_SIZE);
    }
    if (mapper->chip_ram != 0) {
        c->chip_ram = (uint8_t *)core_alloc_zero(mapper->chip_ram);
    }
    nes_cart_reset(c);
    return CORE_STATUS_OK;
}

void nes_cart_close(NesCart *c)
{
    core_free(c->prg);
    core_free(c->chr);
    core_free(c->ram);
    core_free(c->four);
    core_free(c->chip_ram);
    core_free(c->disk.raw);
    memset(c, 0, sizeof *c);
}

size_t nes_cart_kept_size(const NesCart *c)
{
    return (c->ram != NULL ? c->ram_size : 0u) + c->mapper->chip_kept;
}

void nes_cart_kept(const NesCart *c, uint8_t *out)
{
    size_t ram = c->ram != NULL ? c->ram_size : 0u;
    memcpy(out, c->ram, ram);
    if (c->chip_ram != NULL) {
        memcpy(out + ram, c->chip_ram, c->mapper->chip_kept);
    }
}

bool nes_cart_take_kept(NesCart *c, const uint8_t *bytes, size_t size)
{
    size_t ram = c->ram != NULL ? c->ram_size : 0u;
    if (size != nes_cart_kept_size(c)) {
        return false;
    }
    memcpy(c->ram, bytes, ram);
    if (c->chip_ram != NULL) {
        memcpy(c->chip_ram, bytes + ram, c->mapper->chip_kept);
    }
    return true;
}

void nes_cart_reset(NesCart *c)
{
    memset(&c->state, 0, sizeof c->state);
    c->mapper->reset(c);
}
