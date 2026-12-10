/*
 * emu/nes/nes_namco.c - Namco's 129 and 163 (19, D-111), with the 163's sound.
 *
 * Source: NESdev's "INES Mapper 019" and "Namco 163 audio"; Mesen's (the channels mixed).
 *
 * Its registers, each 800h wide:
 * - 4800h the chip's 128 bytes of RAM (the sound's registers and waves; a battery keeps them
 *   on some boards), at the address F800h gives (bit 7: it steps after each access, stopping
 *   at 7Fh);
 * - 5000h and 5800h the IRQ's 15-bit counter (5800h's bit 7 its enable), read and written;
 *   written, the IRQ taken away. It counts up each CPU cycle up to 7FFFh, where it stops and
 *   sets the IRQ (lazy, foreseen);
 * - 8000h-B800h the CHR's 1 KB banks (E0h-FFh the VRAM's two, unless E800h's bit 6 or 7 says
 *   CHR for that half), C000h-D800h the nametables (E0h-FFh the VRAM's, else the CHR's, ROM
 *   read-only);
 * - E000h, E800h, F000h the 8 KB at 8000h-DFFFh (the last fixed at E000h), E000h's bit 6 the
 *   sound halted; F800h also locks 6000h's 2 KB parts (written unless 4xh with their bits).
 *
 * The sound: up to 8 channels (7Fh's bits 4-6 the count less 1, from channel 8 down), one
 * updated every 15 CPU cycles: its 24-bit phase advanced by its 18-bit frequency (modulo its
 * wave's length), its output the wave's 4-bit sample less 8 times its volume. The channels'
 * mean is mixed (the chip gives them in turn; at 8 channels its whine at 14.9 kHz is not
 * made), as loud as NES 2.0's submapper says the board's resistor makes it (3: 12 dB over a
 * pulse, 4: 16.5, 5: 18.75; 0 as 4; 1 and 2 none).
 */
#include "emu/nes/nes_mapper.h"

#define NEVER      NES_CART_NEVER
#define CHIP_RAM   128u
#define COUNTED    0x7FFFu      /* where the counter stops */
#define COUNTING   0x8000u
#define CIRAM      0xE0u        /* a bank's value from here: the VRAM's */
#define HALT       0x40u        /* E000h: the sound halted */
#define UPDATE     15u          /* CPU cycles a channel's update takes */
#define CHANNELS   0x40u        /* the channels' registers, 8 bytes each */
#define STEPS      0x7Fu        /* F800h's bit 7: the address steps */

/* Each submapper's level of the mean's step, in the mix's units: a square of samples 0 and
 * 15 at volume 15 (225 steps from top to bottom) the decibels over a pulse at full volume. */
static const int32_t LEVEL[6] = { 124, 0, 0, 74, 124, 160 };

/* ---- The banks ------------------------------------------------------------------ */

static void n163_update(NesCart *c)
{
    const NesN163 *n = &c->state.n163;
    unsigned i;
    for (i = 0; i < 3u; i++) {
        nes_prg_8k(c, i, n->prg[i] & 0x3Fu);
    }
    nes_prg_8k(c, 3, nes_prg_last(c, NES_PRG_BANK));
    c->chr_vram = c->chr_vram_b = 0;
    for (i = 0; i < 8u; i++) {
        bool chr_only = (n->prg[1] & (i < 4u ? 0x40u : 0x80u)) != 0;
        nes_chr_banks(c, i, 1, n->chr[i]);
        if (n->chr[i] >= CIRAM && !chr_only) {
            c->chr_vram |= (uint8_t)(1u << i);
            c->chr_vram_b |= (uint8_t)((n->chr[i] & 1u) << i);
        }
    }
    for (i = 0; i < 4u; i++) {
        NesNtPage *nt = &c->nt[i];
        uint32_t at = (uint32_t)n->nt[i] * NES_CHR_BANK & c->chr_mask;
        nt->vram = n->nt[i] & 1u;
        nt->memory = n->nt[i] >= CIRAM ? NULL : c->chr + at;
        nt->writable = c->chr_ram;
    }
    c->mirroring = NES_MIRROR_MAPPED;
}

/* F800h: 6000h's 2 KB parts locked unless its high bits are 4 (then those of its low). */
static void lock(NesCart *c)
{
    uint8_t value = c->state.n163.address;
    c->low_locked = (value & 0xF0u) == 0x40u ? (uint8_t)(value & 0x0Fu) : 0x0Fu;
}

static void n163_reset(NesCart *c)
{
    NesN163 *n = &c->state.n163;
    nes_mapper_start(c);
    n->channel = 7;
    n->left = UPDATE;
    n163_update(c);
    lock(c);
}

/* ---- The IRQ's counter ------------------------------------------------------------ */

static void n163_sync(NesCart *c, uint64_t cycle)
{
    NesN163 *n = &c->state.n163;
    uint64_t cycles = cycle > n->at ? cycle - n->at : 0u;
    unsigned value = n->counter & COUNTED;
    n->at = CORE_MAX(n->at, cycle);
    if (!(n->counter & COUNTING) || value == COUNTED || cycles == 0) {
        return;
    }
    if (cycles >= COUNTED - value) {
        value = COUNTED;
        c->irq = true;
    } else {
        value += (unsigned)cycles;
    }
    n->counter = (uint16_t)(COUNTING | value);
}

static uint64_t n163_irq_at(const NesCart *c)
{
    const NesN163 *n = &c->state.n163;
    unsigned value = n->counter & COUNTED;
    return (n->counter & COUNTING) && value != COUNTED && !c->irq
               ? n->at + (COUNTED - value)
               : NEVER;
}

/* ---- The chip's RAM --------------------------------------------------------------- */

/* The byte at the address, the address stepped if asked. */
static uint8_t *chip_byte(NesCart *c)
{
    NesN163 *n = &c->state.n163;
    uint8_t *at = &c->chip_ram[n->address & STEPS];
    if ((n->address & 0x80u) && (n->address & STEPS) != STEPS) {
        n->address++;
    }
    return at;
}

/* ---- The sound -------------------------------------------------------------------- */

static NesCart *cart_of(const void *user)
{
    return (NesCart *)user;
}

static unsigned channel_count(const NesCart *c)
{
    return ((c->chip_ram[0x7F] >> 4) & 7u) + 1u;
}

/* The mean of the enabled channels' outputs, in the mix's units (0 halted). */
static int32_t n163_out(const NesCart *c)
{
    const NesN163 *n = &c->state.n163;
    unsigned count = channel_count(c), i;
    int32_t sum = 0;
    if (n->prg[0] & HALT) {
        return 0;
    }
    for (i = 8u - count; i < 8u; i++) {
        sum += n->out[i];
    }
    return sum * LEVEL[c->submapper] / (int32_t)count;
}

/* A channel's update: its phase advanced, its output from its wave. */
static void channel_update(NesCart *c, unsigned channel)
{
    uint8_t *r = c->chip_ram + CHANNELS + channel * 8u;
    uint32_t freq = r[0] | (uint32_t)r[2] << 8 | (uint32_t)(r[4] & 3u) << 16;
    uint32_t phase = r[1] | (uint32_t)r[3] << 8 | (uint32_t)r[5] << 16;
    uint32_t length = 256u - (r[4] & 0xFCu), index;
    phase = (phase + freq) % (length << 16);
    r[1] = (uint8_t)phase;
    r[3] = (uint8_t)(phase >> 8);
    r[5] = (uint8_t)(phase >> 16);
    index = ((phase >> 16) + r[6]) & 0xFFu;
    c->state.n163.out[channel] =
        (int16_t)((((c->chip_ram[index >> 1] >> ((index & 1u) * 4u)) & 0x0Fu) - 8) *
                  (r[7] & 0x0F));
}

static bool n163_silent(const NesCart *c)
{
    return (c->state.n163.prg[0] & HALT) || LEVEL[c->submapper] == 0;
}

static uint64_t n163_next(const void *user)
{
    const NesCart *c = cart_of(user);
    return n163_silent(c) ? NES_APU_NEVER : c->state.n163.left - 1u;
}

static void n163_steps(void *user, NesApuPass *pass, uint64_t start, uint64_t stop)
{
    NesCart *c = cart_of(user);
    NesN163 *n = &c->state.n163;
    uint64_t at = start;
    int32_t out = n163_out(c);
    if (n163_silent(c)) {
        return;
    }
    while (at < stop) {
        uint64_t quiet = n->left - 1u;
        int32_t now;
        if (quiet >= stop - at) {
            n->left = (uint8_t)(n->left - (stop - at));
            break;
        }
        at += quiet;
        channel_update(c, n->channel);
        n->channel = n->channel > 8u - channel_count(c) ? (uint8_t)(n->channel - 1u) : 7u;
        n->left = UPDATE;
        now = n163_out(c);
        if (now != out && pass != NULL) {
            nes_apu_record(pass, (uint32_t)(at - start), now - out);
        }
        out = now;
        at++;
    }
}

static int32_t n163_level(const void *user)
{
    return n163_out(cart_of(user));
}

static const NesApuSound N163_SOUND = { n163_next, n163_steps, n163_level, 0 };

/* ---- The registers ---------------------------------------------------------------- */

static unsigned n163_write(NesCart *c, uint64_t cycle, uint16_t address, uint8_t value)
{
    NesN163 *n = &c->state.n163;
    unsigned reg = (address >> 11) & 0x1Fu;   /* 800h each */
    CORE_UNUSED(cycle);
    if (address < 0x4800u || (address >= 0x6000u && address < 0x8000u)) {
        return 0;
    }
    switch (reg) {
    case 0x09:   /* 4800h */
        *chip_byte(c) = value;
        return 0;
    case 0x0A:   /* 5000h */
        n->counter = (uint16_t)((n->counter & 0xFF00u) | value);
        c->irq = false;
        return NES_CART_IRQ;
    case 0x0B:   /* 5800h */
        n->counter = (uint16_t)((n->counter & 0x00FFu) | value << 8);
        c->irq = false;
        return NES_CART_IRQ;
    case 0x1C:   /* E000h */
    case 0x1D:
    case 0x1E:
        n->prg[reg - 0x1Cu] = value;
        break;
    case 0x1F:   /* F800h */
        n->address = value;
        lock(c);
        break;
    default:     /* 8000h-D800h */
        if (reg >= 0x18u) {
            n->nt[reg - 0x18u] = value;
        } else {
            n->chr[reg - 0x10u] = value;
        }
        break;
    }
    n163_update(c);
    return NES_CART_BANKS;
}

static uint8_t n163_read(NesCart *c, uint64_t cycle, uint16_t address, uint8_t bus,
                         unsigned *changed)
{
    const NesN163 *n = &c->state.n163;
    CORE_UNUSED(cycle);
    CORE_UNUSED(changed);
    switch (address >> 11) {
    case 0x09:
        return *chip_byte(c);
    case 0x0A:
        return (uint8_t)n->counter;
    case 0x0B:
        return (uint8_t)((n->counter >> 8) & 0x7Fu);   /* bit 7: pin 22, wired to ground */
    default:
        return bus;
    }
}

const NesMapper nes_mapper_n163 = {
    19, "Namco 163", NES_SUB(0) | NES_SUB(1) | NES_SUB(2) | NES_SUB(3) | NES_SUB(4) | NES_SUB(5),
    0, 0, n163_reset, n163_write, n163_read, n163_sync, n163_irq_at, NULL, NULL, &N163_SOUND,
    CHIP_RAM, CHIP_RAM,
};
