/*
 * emu/nes/nes_mmc5.c - Nintendo's MMC5 (5, D-111): its banks, its 1 KB of ExRAM, its
 * nametables, its line counter and its sound.
 *
 * Source: NESdev's "MMC5" and "MMC5 audio"; Mesen's (the pulses' 240 Hz, ExRAM's writes
 * outside the picture).
 *
 * Its registers:
 * - 5100h the PRG's mode: one 32 KB bank (5117h), two of 16 KB (5115h, 5117h), 16 KB and two
 *   of 8 KB (5115h, 5116h, 5117h), four of 8 KB (5114h-5117h); a bank's low bits the CPU's
 *   in the larger ones. 5113h the RAM's 8 KB at 6000h; 5114h-5116h's bit 7 ROM (else RAM);
 *   5117h always ROM. The RAM written only with 5102h = 2 and 5103h = 1. A RAM bank's bit 2
 *   its chip (8 KB chips up to 16 KB of RAM, 32 KB chips above).
 * - 5101h the CHR's mode: 8, 4, 2 or 1 KB banks; 5120h-5127h the sprites' (set A) and
 *   5128h-512Bh the background's (set B, the same in both halves), each with 5130h's two
 *   bits on top as written. With 8x8 sprites set A is all; with 8x16 sprites (PPUCTRL
 *   snooped) the sprites take A and the background B while PPUMASK renders, otherwise the
 *   set written last.
 * - 5104h ExRAM's use: 0 nametable, 1 nametable and extended attributes (each tile's palette
 *   and 4 KB of CHR, with 5130h, from its byte), 2 RAM, 3 ROM; the CPU at 5C00h-5FFFh reads it
 *   in modes 2-3 and writes it in 0-2 (0-1: zeros outside the picture). As a nametable in
 *   modes 2-3 it reads zeros.
 * - 5105h each nametable: the VRAM's two, ExRAM, or the fill (5106h's tile, 5107h's
 *   palette).
 * - 5203h the line, 5204h the IRQ's enable (bit 7); read, its flag (7, taken away) and "in
 *   the picture" (6). The chip sees a line's start at its dot 4 (the PPU's third read of the
 *   same nametable byte): the first of a picture starts the count at 0, each next counts on,
 *   its flag set when the count is 5203h's (0: never). Outside the picture (from line 240,
 *   or PPUMASK off) the count stops.
 * - 5205h-5206h an 8 x 8 bit product, read back.
 *
 * The sound: two pulses (5000h-5007h, 5015h) as the APU's without a sweep, their envelopes
 * and lengths clocked at 240 Hz; a DAC (5011h, write mode; 0 written sets its IRQ, enabled by
 * 5010h's bit 7). Both mixed as loud as the APU's own (the DAC's 255 as the DMC's 127), their
 * polarity reversed.
 */
#include "emu/nes/nes_mapper.h"

#include <stddef.h>
#include <string.h>

#define VISIBLE     240u       /* the picture's lines */
#define EXRAM       0x400u     /* the chip RAM: ExRAM, ... */
#define FILL        0x400u     /* ... the fill as a nametable, ... */
#define ZEROS       0x800u     /* ... ExRAM as a nametable in modes 2-3 */
#define CHIP_RAM    0xC00u
#define INES_RAM    0x10000u   /* iNES: the largest boards' 64 KB */
#define TICK        7457u      /* the CPU cycles of the pulses' 240 Hz clock */
#define PULSE_LEVEL (NES_APU_SQUARE / 15)
#define PCM_LEVEL   63         /* a DAC step: 255 as the DMC's 127 alone (3.84 pulses) */
#define NO_STEP     UINT64_MAX

/* Each PRG mode's slot (8000h-E000h): its register (5113h + n) and its bank's 8 KB. */
static const uint8_t SLOT_REG[4][4] = {
    { 4, 4, 4, 4 }, { 2, 2, 4, 4 }, { 2, 2, 3, 4 }, { 1, 2, 3, 4 },
};
static const uint8_t SLOT_SIZE[4][4] = {
    { 4, 4, 4, 4 }, { 2, 2, 2, 2 }, { 2, 2, 1, 1 }, { 1, 1, 1, 1 },
};

/* ---- The banks ------------------------------------------------------------------ */

/* A RAM bank's offset: bit 2 the chip (of 8 KB up to 16 KB, else of 32 KB). */
static uint32_t ram_offset(const NesCart *c, uint8_t bank)
{
    uint32_t at = c->ram_size <= 0x4000u ? ((bank >> 2) & 1u) * 0x2000u : (bank & 7u) * 0x2000u;
    return at & c->ram_mask;
}

static void mmc5_prg(NesCart *c)
{
    const NesMmc5 *x = &c->state.mmc5;
    unsigned slot;
    c->prg_ram = 0;
    for (slot = 0; slot < 4u; slot++) {
        unsigned reg = SLOT_REG[x->prg_mode][slot], size = SLOT_SIZE[x->prg_mode][slot];
        uint8_t value = x->prg[reg];
        unsigned bank = ((value & 0x7Fu) & ~(size - 1u)) | (slot & (size - 1u));
        if (reg != 4u && !(value & 0x80u) && c->ram != NULL) {
            c->prg_ram |= (uint8_t)(1u << slot);
            c->prg_bank[slot] = ram_offset(c, (uint8_t)bank);
        } else {
            nes_prg_8k(c, slot, bank);
        }
    }
    c->low_bank = c->ram != NULL ? ram_offset(c, x->prg[0]) : 0u;
    c->ram_writable = x->protect[0] == 2u && x->protect[1] == 1u;
}

/* 1 KB page `page` (0-7) of set A or B, in 1 KB units. */
static uint32_t chr_page(const NesMmc5 *x, bool b, unsigned page)
{
    unsigned size = 8u >> x->chr_mode, within = page & (size - 1u);
    unsigned value = b ? x->chr_b[((page & 3u) | (size - 1u)) & 3u] : x->chr_a[page | (size - 1u)];
    return (uint32_t)value * size + within;
}

static void mmc5_chr(NesCart *c)
{
    const NesMmc5 *x = &c->state.mmc5;
    bool split = x->tall && x->rendering;
    bool b = x->tall && (x->rendering && x->fetching ? true : x->last_b);
    unsigned page;
    for (page = 0; page < 8u; page++) {
        c->chr_bank[page] = chr_page(x, b, page) * NES_CHR_BANK & c->chr_mask;
        c->spr_bank[page] = chr_page(x, false, page) * NES_CHR_BANK & c->chr_mask;
    }
    c->spr_split = split;
    c->ex_attr = x->ex_mode == 1u;
    c->ex_chr = ((uint32_t)(x->upper & 3u) << 18) & c->chr_mask;
}

/* The nametables as 5105h says; the fill's page as 5106h and 5107h say. */
static void mmc5_nt(NesCart *c)
{
    const NesMmc5 *x = &c->state.mmc5;
    unsigned q;
    memset(c->chip_ram + FILL, x->fill_tile, 0x3C0u);
    memset(c->chip_ram + FILL + 0x3C0u, (x->fill_attr & 3u) * 0x55u, 0x40u);
    for (q = 0; q < 4u; q++) {
        unsigned source = (x->nt >> (q * 2u)) & 3u;
        NesNtPage *nt = &c->nt[q];
        nt->vram = (uint8_t)(source & 1u);
        nt->memory = source < 2u    ? NULL
                     : source == 3u ? c->chip_ram + FILL
                     : x->ex_mode < 2u ? c->chip_ram
                                       : c->chip_ram + ZEROS;
        nt->writable = source == 2u && x->ex_mode < 2u;
    }
    c->mirroring = NES_MIRROR_MAPPED;
}

static void mmc5_update(NesCart *c)
{
    mmc5_prg(c);
    mmc5_chr(c);
    mmc5_nt(c);
}

static void mmc5_reset(NesCart *c)
{
    NesMmc5 *x = &c->state.mmc5;
    nes_mapper_start(c);
    x->prg_mode = 3;
    x->prg[4] = 0xFF;
    x->protect[0] = 1;
    x->protect[1] = 2;
    x->ex_mode = 3;
    x->chr_mode = 3;
    x->tick_left = TICK;
    mmc5_update(c);
}

/* ---- The IRQs --------------------------------------------------------------------- */

static void mmc5_irq(NesCart *c)
{
    const NesMmc5 *x = &c->state.mmc5;
    c->irq = (x->pending && x->irq_on) || (x->pcm_trip && x->pcm_irq_on);
}

/* A line's start: the count; the background's set as the lines that fetch begin and end. */
static unsigned mmc5_line(NesCart *c, unsigned line, unsigned lines, bool rendering)
{
    NesMmc5 *x = &c->state.mmc5;
    bool fetching = line < VISIBLE || line == lines - 1u;
    unsigned changed = 0;
    if (fetching != x->fetching) {
        x->fetching = fetching;
        if (x->tall && !x->last_b) {
            mmc5_chr(c);
            changed = NES_CART_BANKS;
        }
    }
    if (!rendering || line >= VISIBLE) {
        x->in_frame = false;
    } else if (!x->in_frame) {
        x->in_frame = true;
        x->counter = 0;
    } else if (++x->counter == x->compare) {
        x->pending = true;
        mmc5_irq(c);
    }
    return changed;
}

static unsigned mmc5_irq_lines(const NesCart *c, unsigned line, unsigned lines)
{
    const NesMmc5 *x = &c->state.mmc5;
    if (!x->irq_on || x->pending || !x->rendering || x->compare == 0 || x->compare >= VISIBLE) {
        return NES_CART_NO_LINE;
    }
    if (x->in_frame && line < VISIBLE) {
        if (x->compare > x->counter && line + (x->compare - x->counter) < VISIBLE) {
            return x->compare - x->counter;
        }
    } else if (line + 1u + x->compare < VISIBLE) {   /* the next line starts the count */
        return 1u + x->compare;
    }
    return line < lines ? lines - line + x->compare : NES_CART_NO_LINE;
}

/* PPUCTRL's sprites' height and PPUMASK's rendering, as the chip hears them. */
static unsigned mmc5_ppu_write(NesCart *c, uint16_t address, uint8_t value)
{
    NesMmc5 *x = &c->state.mmc5;
    bool tall = address == 0x2000u ? (value & 0x20u) != 0 : x->tall;
    bool rendering = address == 0x2001u ? (value & 0x18u) != 0 : x->rendering;
    unsigned changed = 0;
    if (!rendering && x->in_frame) {
        x->in_frame = false;
        changed |= NES_CART_IRQ;
    }
    if (tall != x->tall || rendering != x->rendering) {
        x->tall = tall;
        x->rendering = rendering;
        mmc5_chr(c);
        changed |= NES_CART_BANKS | NES_CART_IRQ;
    }
    return changed;
}

/* ---- The sound -------------------------------------------------------------------- */

static NesMmc5 *mmc5_of(const void *user)
{
    return &((NesCart *)user)->state.mmc5;
}

static uint8_t pulse_out(const NesMmc5Pulse *p)
{
    return p->length != 0 ? (uint8_t)(((nes_apu_duty[p->duty] >> p->step) & 1u) *
                                      nes_apu_envelope_volume(&p->envelope))
                          : 0u;
}

static int32_t mmc5_out(const NesMmc5 *x)
{
    return -((int32_t)(pulse_out(&x->pulse[0]) + pulse_out(&x->pulse[1])) * PULSE_LEVEL +
             (int32_t)x->pcm * PCM_LEVEL);
}

/* Whether the pulses run (a length left): their steps and the 240 Hz clock. */
static bool pulse_running(const NesMmc5Pulse *p)
{
    return p->length != 0;
}

static bool any_running(const NesMmc5 *x)
{
    return pulse_running(&x->pulse[0]) || pulse_running(&x->pulse[1]);
}

/* The cycles before the one where something steps (NO_STEP: none will). */
static uint64_t mmc5_quiet(const NesMmc5 *x)
{
    uint64_t at = x->tick_left;
    unsigned i;
    if (!any_running(x)) {
        return NO_STEP;
    }
    for (i = 0; i < 2u; i++) {
        if (pulse_running(&x->pulse[i])) {
            at = CORE_MIN(at, (uint64_t)x->pulse[i].left);
        }
    }
    return at - 1u;
}

static void mmc5_advance(NesMmc5 *x, uint64_t cycles)
{
    unsigned i;
    if (!any_running(x)) {
        return;
    }
    for (i = 0; i < 2u; i++) {
        if (pulse_running(&x->pulse[i])) {
            x->pulse[i].left -= (uint32_t)cycles;
        }
    }
    x->tick_left -= (uint32_t)cycles;
}

/* The 240 Hz clock: the envelopes and the lengths. */
static void tick(NesMmc5 *x)
{
    unsigned i;
    for (i = 0; i < 2u; i++) {
        NesMmc5Pulse *p = &x->pulse[i];
        nes_apu_clock_envelope(&p->envelope, p->halt);
        if (p->length != 0 && !p->halt) {
            p->length--;
        }
    }
}

/* A cycle where something steps. */
static void mmc5_cycle(NesMmc5 *x)
{
    unsigned i;
    for (i = 0; i < 2u; i++) {
        NesMmc5Pulse *p = &x->pulse[i];
        if (!pulse_running(p)) {
            continue;
        }
        if (p->left <= 1u) {
            p->step = (uint8_t)((p->step + 7u) & 7u);
            p->left = ((uint32_t)p->period + 1u) * 2u;
        } else {
            p->left--;
        }
    }
    if (x->tick_left <= 1u) {
        x->tick_left = TICK;
        tick(x);
    } else {
        x->tick_left--;
    }
}

static uint64_t mmc5_next(const void *user)
{
    uint64_t quiet = mmc5_quiet(mmc5_of(user));
    return quiet == NO_STEP ? NES_APU_NEVER : quiet;
}

static void mmc5_steps(void *user, NesApuPass *pass, uint64_t start, uint64_t stop)
{
    NesMmc5 *x = mmc5_of(user);
    uint64_t at = start;
    int32_t out = mmc5_out(x);
    while (at < stop) {
        uint64_t quiet = mmc5_quiet(x);
        int32_t now;
        if (quiet >= stop - at) {
            mmc5_advance(x, stop - at);
            break;
        }
        mmc5_advance(x, quiet);
        at += quiet;
        mmc5_cycle(x);
        now = mmc5_out(x);
        if (now != out && pass != NULL) {
            nes_apu_record(pass, (uint32_t)(at - start), now - out);
        }
        out = now;
        at++;
    }
}

static int32_t mmc5_level(const void *user)
{
    return mmc5_out(mmc5_of(user));
}

static const NesApuSound MMC5_SOUND = { mmc5_next, mmc5_steps, mmc5_level, 0 };

static void write_pulse(NesMmc5 *x, unsigned reg, uint8_t value)
{
    NesMmc5Pulse *p = &x->pulse[(reg >> 2) & 1u];
    bool running = any_running(x);
    switch (reg & 3u) {
    case 0:
        p->duty = value >> 6;
        p->halt = (value & 0x20u) != 0;
        p->envelope.constant = (value & 0x10u) != 0;
        p->envelope.volume = value & 0x0Fu;
        break;
    case 1:   /* no sweep */
        break;
    case 2:
        p->period = (uint16_t)((p->period & 0x700u) | value);
        break;
    default:
        p->period = (uint16_t)((p->period & 0x0FFu) | (value & 7u) << 8);
        if (p->enabled) {
            p->length = nes_apu_lengths[value >> 3];
        }
        p->step = 0;
        p->envelope.start = true;
        if (p->left == 0) {
            p->left = ((uint32_t)p->period + 1u) * 2u;
        }
        break;
    }
    if (!running && any_running(x)) {
        x->tick_left = TICK;   /* the clock taken up again (its phase is not heard) */
    }
}

static void write_status(NesMmc5 *x, uint8_t value)
{
    unsigned i;
    for (i = 0; i < 2u; i++) {
        x->pulse[i].enabled = ((value >> i) & 1u) != 0;
        if (!x->pulse[i].enabled) {
            x->pulse[i].length = 0;
        }
    }
}

/* ---- The registers ---------------------------------------------------------------- */

/* 5120h-512Bh: a CHR bank, 5130h's bits on top. */
static void write_chr(NesMmc5 *x, unsigned reg, uint8_t value)
{
    uint16_t bank = (uint16_t)(value | (x->upper & 3u) << 8);
    if (reg < 8u) {
        x->chr_a[reg] = bank;
        x->last_b = false;
    } else {
        x->chr_b[reg - 8u] = bank;
        x->last_b = true;
    }
}

/* 5C00h-5FFFh: ExRAM's byte (modes 0-1: zeros outside the picture; 3: read-only). */
static void write_exram(NesCart *c, uint16_t address, uint8_t value)
{
    const NesMmc5 *x = &c->state.mmc5;
    if (x->ex_mode < 3u) {
        c->chip_ram[address & (EXRAM - 1u)] = x->ex_mode == 2u || x->in_frame ? value : 0u;
    }
}

static unsigned write_sound(NesCart *c, uint16_t address, uint8_t value)
{
    NesMmc5 *x = &c->state.mmc5;
    switch (address) {
    case 0x5010:
        x->pcm_irq_on = (value & 0x80u) != 0;
        mmc5_irq(c);
        return NES_CART_IRQ;
    case 0x5011:
        x->pcm_trip = value == 0;
        if (value != 0) {
            x->pcm = value;
        }
        mmc5_irq(c);
        return NES_CART_IRQ;
    case 0x5015:
        write_status(x, value);
        return 0;
    default:
        if (address < 0x5008u) {
            write_pulse(x, address & 7u, value);
        }
        return 0;
    }
}

/* The registers that are a field: its bits. */
typedef struct Mmc5Reg {
    uint16_t address;
    uint8_t  offset, mask;
} Mmc5Reg;

/* A register that is the field `f` of NesMmc5. */
#define MMC5_REG(address, f, mask) { address, (uint8_t)offsetof(NesMmc5, f), mask }

static const Mmc5Reg REGS[] = {
    MMC5_REG(0x5100, prg_mode, 3),     MMC5_REG(0x5101, chr_mode, 3),
    MMC5_REG(0x5102, protect[0], 3),   MMC5_REG(0x5103, protect[1], 3),
    MMC5_REG(0x5104, ex_mode, 3),      MMC5_REG(0x5105, nt, 0xFF),
    MMC5_REG(0x5106, fill_tile, 0xFF), MMC5_REG(0x5107, fill_attr, 3),
    MMC5_REG(0x5130, upper, 3),
};

static unsigned mmc5_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesMmc5 *x = &c->state.mmc5;
    unsigned i;
    CORE_UNUSED(cycle);
    if (address >= 0x5C00u && address < 0x6000u) {
        write_exram(c, address, value);
        return 0;
    }
    if (address >= 0x5000u && address < 0x5100u) {
        return write_sound(c, address, value);
    }
    if (address >= 0x5120u && address < 0x512Cu) {
        write_chr(x, address - 0x5120u, value);
        mmc5_chr(c);
        return NES_CART_BANKS;
    }
    if (address >= 0x5113u && address < 0x5118u) {
        x->prg[address - 0x5113u] = value;
        mmc5_prg(c);
        return NES_CART_BANKS;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(REGS); i++) {
        if (REGS[i].address == address) {
            ((uint8_t *)x)[REGS[i].offset] = value & REGS[i].mask;
            mmc5_update(c);
            return NES_CART_BANKS;
        }
    }
    switch (address) {
    case 0x5203:
        x->compare = value;
        return NES_CART_IRQ;
    case 0x5204:
        x->irq_on = (value & 0x80u) != 0;
        mmc5_irq(c);
        return NES_CART_IRQ;
    case 0x5205:
    case 0x5206:
        x->factor[address - 0x5205u] = value;
        return 0;
    default:   /* 5200h-5202h (the split: not made), others */
        return 0;
    }
}

static uint8_t mmc5_read(NesCart *c, uint64_t cycle, uint16_t address, uint8_t bus,
                         unsigned *changed)
{
    NesMmc5 *x = &c->state.mmc5;
    unsigned product = (unsigned)x->factor[0] * x->factor[1];
    uint8_t value;
    CORE_UNUSED(cycle);
    if (address >= 0x5C00u && address < 0x6000u) {
        return x->ex_mode >= 2u ? c->chip_ram[address & (EXRAM - 1u)] : bus;
    }
    switch (address) {
    case 0x5010:   /* the IRQ's flag, bit 0 the MMC5A's */
        value = (uint8_t)((x->pcm_trip && x->pcm_irq_on ? 0x80u : 0u) | 1u);
        x->pcm_trip = false;
        mmc5_irq(c);
        *changed |= NES_CART_IRQ;
        return value;
    case 0x5015:
        return (uint8_t)((bus & 0xFCu) | (x->pulse[0].length != 0 ? 1u : 0u) |
                         (x->pulse[1].length != 0 ? 2u : 0u));
    case 0x5204:
        value = (uint8_t)((bus & 0x3Fu) | (x->pending ? 0x80u : 0u) | (x->in_frame ? 0x40u : 0u));
        x->pending = false;
        mmc5_irq(c);
        *changed |= NES_CART_IRQ;
        return value;
    case 0x5205:
        return (uint8_t)product;
    case 0x5206:
        return (uint8_t)(product >> 8);
    default:
        return bus;
    }
}

const NesMapper nes_mapper_mmc5 = {
    5, "MMC5", NES_SUB(0), 0, 0, mmc5_reset, mmc5_write, mmc5_read, NULL, NULL, NULL, NULL,
    &MMC5_SOUND, CHIP_RAM, 0, mmc5_ppu_write, mmc5_line, mmc5_irq_lines, INES_RAM,
};
