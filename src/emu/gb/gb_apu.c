/*
 * emu/gb/gb_apu.c - The Game Boy's APU (see gb_apu.h).
 */
#include "emu/gb/gb_apu.h"

#include <string.h>

/* Registers by offset from FF10h. */
enum {
    NR10 = 0x00, NR11, NR12, NR13, NR14,
    NR21 = 0x06, NR22, NR23, NR24,
    NR30 = 0x0A, NR31, NR32, NR33, NR34,
    NR41 = 0x10, NR42, NR43, NR44,
    NR50 = 0x14, NR51, NR52,
    WAVE_RAM = 0x20
};

#define POWER        0x80u      /* NR52 */
#define TRIGGER      0x80u      /* NRx4 */
#define LENGTH_ON    0x40u
#define SWEEP_PERIOD 0x70u      /* NR10 */
#define SWEEP_NEG    0x08u
#define SWEEP_SHIFT  0x07u
#define ENV_UP       0x08u      /* NRx2 */
#define ENV_PERIOD   0x07u
#define DAC_ENV      0xF8u
#define DAC_WAVE     0x80u      /* NR30 */
#define NOISE_NARROW 0x08u      /* NR43 */
#define LFSR_FULL    0x7FFFu

#define SEQ_BIT      12u        /* the counter's bit (DIV's 4; 5 in double speed) */
#define SEQ_LENGTH   0x01u
#define SEQ_SWEEP    0x02u
#define SEQ_ENVELOPE 0x04u

/* What each step of the frame sequencer clocks. */
static const uint8_t SEQ[8] = {
    SEQ_LENGTH, 0, SEQ_LENGTH | SEQ_SWEEP, 0, SEQ_LENGTH, 0, SEQ_LENGTH | SEQ_SWEEP, SEQ_ENVELOPE
};

/* The registers' bits that read 1, FF10h-FF2Fh. */
static const uint8_t READ_MASK[0x20] = {
    0x80, 0x3F, 0x00, 0xFF, 0xBF,
    0xFF, 0x3F, 0x00, 0xFF, 0xBF,
    0x7F, 0xFF, 0x9F, 0xFF, 0xBF,
    0xFF, 0xFF, 0x00, 0x00, 0xBF,
    0x00, 0x00, 0x70,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

/* The duties: bit n high at step n. */
static const uint8_t DUTY[4] = { 0x80, 0x81, 0xE1, 0x7E };

/* The noise's divisors (NR43's bits 2-0), in dots. */
static const uint8_t NOISE_DIVISOR[8] = { 8, 16, 32, 48, 64, 80, 96, 112 };

/* The wave's volume (NR32's bits 6-5) as a shift of its 4-bit samples. */
static const uint8_t WAVE_SHIFT[4] = { 4, 0, 1, 2 };

/* The DMG's wave RAM, while the channel plays, is reached in the dots [0, WAVE_ACCESS_DOTS)
 * after the channel reads a sample; a trigger corrupts it when the next read is
 * [CORRUPT_FIRST, CORRUPT_LAST] dots away (blargg's 09, 10 and 12). */
#define WAVE_ACCESS_DOTS 1u
#define CORRUPT_FIRST    2u
#define CORRUPT_LAST     3u

#define LEVEL_UNIT 68            /* a channel at 15, NR50 at 7: a quarter of the mix's range */

/* The boot ROMs' writes to the APU (the chime), in order. */
static const uint8_t BOOT_WRITES[][2] = {
    { NR52, 0x80 }, { NR11, 0x80 }, { NR12, 0xF3 }, { NR51, 0xF3 }, { NR50, 0x77 },
    { NR13, 0xC1 }, { NR14, 0x87 },
};

/* ---- The channels ------------------------------------------------------------------- */

CORE_INLINE bool powered(const GbApu *a)
{
    return (a->reg[NR52] & POWER) != 0;
}

/* NRx0's offset of channel `c` (NR10, NR20 unused, NR30, NR40 unused). */
CORE_INLINE unsigned base(unsigned c)
{
    return c * 5u;
}

static bool dac_on(const GbApu *a, unsigned c)
{
    return c == GB_WAVE ? (a->reg[NR30] & DAC_WAVE) != 0
                        : (a->reg[base(c) + 2u] & DAC_ENV) != 0;
}

static unsigned frequency(const GbApu *a, unsigned c)
{
    return (unsigned)(a->reg[base(c) + 4u] & 7u) << 8 | a->reg[base(c) + 3u];
}

/* Channel `c`'s timer's period in dots. */
static uint32_t period(const GbApu *a, unsigned c)
{
    if (c == GB_NOISE) {
        return (uint32_t)NOISE_DIVISOR[a->reg[NR43] & 7u] << (a->reg[NR43] >> 4);
    }
    return (2048u - frequency(a, c)) * (c == GB_WAVE ? 2u : 4u);
}

static void step_noise(GbApu *a)
{
    unsigned l = a->lfsr, feedback = (l ^ (l >> 1)) & 1u;
    l = (l >> 1) | (feedback << 14);
    if (a->reg[NR43] & NOISE_NARROW) {
        l = (l & ~0x40u) | (feedback << 6);
    }
    a->lfsr = (uint16_t)l;
}

/* `n` expiries of channel `c`'s timer, the last at `last`. */
static void expire(GbApu *a, unsigned c, uint64_t n, EmuTime last)
{
    GbChannel *ch = &a->ch[c];
    switch (c) {
    case GB_WAVE:
        if (!ch->on) {
            break;
        }
        ch->step = (uint8_t)((ch->step + n) & 31u);
        a->sample = (uint8_t)(a->wave[ch->step >> 1] >> ((~ch->step & 1u) << 2) & 0x0Fu);
        a->wave_at = last;
        break;
    case GB_NOISE:
        if ((a->reg[NR43] >> 4) < 14u && ch->on) {
            for (; n > 0; n--) {
                step_noise(a);
            }
        }
        break;
    default:
        ch->step = (uint8_t)((ch->step + n) & 7u);
        break;
    }
}

/* Channel `c`'s timer `k` dots on from `at`. */
static void tick(GbApu *a, unsigned c, uint64_t k, EmuTime at)
{
    GbChannel *ch = &a->ch[c];
    uint32_t p;
    uint64_t past, n;
    if (k < ch->delay) {
        ch->delay -= (uint32_t)k;
        return;
    }
    p = period(a, c);
    past = k - ch->delay;
    n = 1u + past / p;
    ch->delay = p - (uint32_t)(past % p);
    expire(a, c, n, at + k - (p - ch->delay));
}

/* Channel `c`'s output now, 0-15. */
static unsigned output(const GbApu *a, unsigned c)
{
    const GbChannel *ch = &a->ch[c];
    if (!ch->on) {
        return 0;
    }
    switch (c) {
    case GB_WAVE: return a->sample >> WAVE_SHIFT[(a->reg[NR32] >> 5) & 3u];
    case GB_NOISE: return (a->lfsr & 1u) ? 0u : ch->volume;
    default: return (DUTY[a->reg[base(c) + 1u] >> 6] >> ch->step & 1u) ? ch->volume : 0u;
    }
}

/* The sides' levels now (left, right): each DAC's level panned, times NR50's. */
static void levels(const GbApu *a, int32_t level[2])
{
    int32_t dac[GB_APU_CHANNELS];
    unsigned c, pan = a->reg[NR51], side;
    for (c = 0; c < GB_APU_CHANNELS; c++) {
        dac[c] = dac_on(a, c) ? (int32_t)output(a, c) * 2 - 15 : 0;
    }
    for (side = 0; side < 2; side++) {
        unsigned heard = side == 0 ? pan >> 4 : pan & 0x0Fu;
        unsigned volume = side == 0 ? (a->reg[NR50] >> 4) & 7u : a->reg[NR50] & 7u;
        int32_t sum = 0;
        for (c = 0; c < GB_APU_CHANNELS; c++) {
            if ((heard >> c) & 1u) {
                sum += dac[c];
            }
        }
        level[side] = sum * (int32_t)(volume + 1u) * LEVEL_UNIT;
    }
}

/* ---- The frame sequencer --------------------------------------------------------------- */

static void clock_length(GbApu *a, unsigned c)
{
    GbChannel *ch = &a->ch[c];
    if ((a->reg[base(c) + 4u] & LENGTH_ON) && ch->length != 0 && --ch->length == 0) {
        ch->on = false;
    }
}

/* The envelope's timer reloaded: its period (0: 8); the period. */
static unsigned reload_envelope(GbApu *a, unsigned c)
{
    unsigned p = a->reg[base(c) + 2u] & ENV_PERIOD;
    a->ch[c].env_timer = (uint8_t)(p != 0 ? p : 8u);
    return p;
}

static void clock_envelope(GbApu *a, unsigned c)
{
    GbChannel *ch = &a->ch[c];
    if (ch->env_on && --ch->env_timer == 0 && reload_envelope(a, c) != 0) {
        int v = ch->volume + ((a->reg[base(c) + 2u] & ENV_UP) ? 1 : -1);
        if (v >= 0 && v <= 15) {
            ch->volume = (uint8_t)v;
        } else {
            ch->env_on = false;
        }
    }
}

static void reload_sweep(GbApu *a)
{
    unsigned p = (a->reg[NR10] & SWEEP_PERIOD) >> 4;
    a->sweep_timer = (uint8_t)(p != 0 ? p : 8u);
}

/* The sweep's next frequency: past 7FFh the channel is off; `update` writes it. */
static void sweep_calc(GbApu *a, bool update)
{
    unsigned shift = a->reg[NR10] & SWEEP_SHIFT, delta = a->sweep_freq >> shift, freq;
    a->sweep_neg = (a->reg[NR10] & SWEEP_NEG) != 0;
    freq = a->sweep_neg ? a->sweep_freq - delta : a->sweep_freq + delta;
    if (freq > 0x7FFu) {
        a->ch[GB_PULSE1].on = false;
    } else if (shift != 0 && update) {
        a->sweep_freq = (uint16_t)freq;
        a->reg[NR13] = (uint8_t)freq;
        a->reg[NR14] = (uint8_t)((a->reg[NR14] & ~7u) | (freq >> 8));
    }
}

static void clock_sweep(GbApu *a)
{
    if (--a->sweep_timer == 0) {
        reload_sweep(a);
        if (a->sweep_on && (a->reg[NR10] & SWEEP_PERIOD)) {
            sweep_calc(a, true);
            sweep_calc(a, false);
        }
    }
}

static void frame_step(GbApu *a)
{
    unsigned what = SEQ[a->seq], c;
    if (what & SEQ_SWEEP) {
        clock_sweep(a);
    }
    for (c = 0; c < GB_APU_CHANNELS; c++) {
        if (what & SEQ_LENGTH) {
            clock_length(a, c);
        }
        if ((what & SEQ_ENVELOPE) && c != GB_WAVE) {
            clock_envelope(a, c);
        }
    }
    a->seq = (uint8_t)((a->seq + 1u) & 7u);
}

/* ---- Running ------------------------------------------------------------------------ */

/* Every channel's timer up to `until`, nothing heard. */
static void count(GbApu *a, EmuTime until)
{
    unsigned c;
    for (c = 0; c < GB_APU_CHANNELS; c++) {
        tick(a, c, until - a->synced, a->synced);
    }
    a->synced = until;
}

static void clear_sums(GbApu *a)
{
    a->sum[0] = a->sum[1] = 0;
    a->summed = 0;
}

static void emit_frame(GbApu *a)
{
    int32_t *mix = emu_sound_at(a->sound, a->frame);
    unsigned side;
    for (side = 0; side < 2; side++) {
        int32_t level = a->summed != 0 ? (int32_t)(a->sum[side] / (int64_t)a->summed) : 0;
        mix[side] += emu_high_pass(&a->filter[side], level);
    }
    clear_sums(a);
    a->frame++;
}

/* Up to `until` heard: spans between the playing channels' expiries, each frame mixed. */
static void play(GbApu *a, EmuTime until)
{
    EmuSound *sound = a->sound;
    if (a->frame < sound->base) {
        a->frame = sound->base;
        clear_sums(a);
    }
    while (a->synced < until) {
        EmuTime frame_end = emu_clock_time(&sound->clock, a->frame + 1u);
        EmuTime stop = CORE_MIN(until, frame_end);
        while (a->synced < stop) {
            uint64_t k = stop - a->synced;
            int32_t level[2];
            unsigned c;
            for (c = 0; c < GB_APU_CHANNELS; c++) {
                if (a->ch[c].on && a->ch[c].delay < k) {
                    k = a->ch[c].delay;
                }
            }
            levels(a, level);
            a->sum[0] += (int64_t)level[0] * (int64_t)k;
            a->sum[1] += (int64_t)level[1] * (int64_t)k;
            a->summed += (uint32_t)k;
            count(a, a->synced + k);
        }
        if (a->synced >= frame_end) {
            emit_frame(a);
        }
    }
}

/* The channels up to `until` (no step of the sequencer in it). */
static void run(GbApu *a, EmuTime until)
{
    if (until <= a->synced) {
        return;
    }
    if (emu_sound_on(a->sound)) {
        play(a, until);
    } else {
        count(a, until);
        a->frame = emu_clock_ticks(&a->sound->clock, until);
        clear_sums(a);
    }
}

/* Up to `to`: the channels, and the sequencer's steps at their times (those at `to` too). */
static void advance(GbApu *a, EmuTime to)
{
    for (;;) {
        bool step;
        if (powered(a) && a->seq_at == EMU_TIME_NEVER) {
            a->seq_at = gb_timer_fall(a->timer, a->synced, a->seq_bit, 1);
        }
        step = powered(a) && a->seq_at <= to;
        run(a, step ? a->seq_at : to);
        if (!step) {
            return;
        }
        frame_step(a);
        a->seq_at = gb_timer_fall(a->timer, a->synced, a->seq_bit, 1);
    }
}

static void update(void *user, uint64_t frame)
{
    GbApu *a = (GbApu *)user;
    advance(a, emu_clock_time(&a->sound->clock, frame));
}

/* ---- Writes ------------------------------------------------------------------------- */

/* A trigger or an enabled length (NRx4 written, `old` before): the length's extra clock when
 * the next step does not clock lengths; true if triggered. */
static bool length_trigger(GbApu *a, unsigned c, uint8_t old, unsigned max)
{
    GbChannel *ch = &a->ch[c];
    uint8_t value = a->reg[base(c) + 4u];
    bool odd = (a->seq & 1u) != 0;
    if (odd && !(old & LENGTH_ON) && (value & LENGTH_ON) && ch->length != 0) {
        ch->length--;
    }
    if (value & TRIGGER) {
        ch->on = true;
        if (ch->length == 0) {
            ch->length = (uint16_t)(odd && (value & LENGTH_ON) ? max - 1u : max);
        }
    }
    if (ch->length == 0) {
        ch->on = false;
    }
    return (value & TRIGGER) != 0;
}

/* The DMG's wave RAM corrupted by a trigger as the channel reads: the bytes its next read
 * is in copied over the first (four, or the one). */
static void corrupt_wave(GbApu *a)
{
    unsigned pos = ((a->ch[GB_WAVE].step + 1u) & 31u) >> 1, i;
    if (pos < 4u) {
        a->wave[0] = a->wave[pos];
    } else {
        for (i = 0; i < 4u; i++) {
            a->wave[i] = a->wave[(pos & ~3u) + i];
        }
    }
}

static void trigger(GbApu *a, unsigned c, uint8_t old)
{
    GbChannel *ch = &a->ch[c];
    bool was_on = ch->on;
    if (!length_trigger(a, c, old, c == GB_WAVE ? 256u : 64u)) {
        return;
    }
    if (c == GB_WAVE) {
        if (was_on && !a->color && ch->delay >= CORRUPT_FIRST && ch->delay <= CORRUPT_LAST) {
            corrupt_wave(a);
        }
        ch->step = 0;
        ch->delay = period(a, c) + 6u;
    } else {
        ch->volume = a->reg[base(c) + 2u] >> 4;
        reload_envelope(a, c);
        ch->env_on = true;
        if (a->seq == 7u) {
            ch->env_timer++;
        }
        if (c == GB_NOISE) {
            a->lfsr = LFSR_FULL;
            ch->delay += 8u;
        } else {
            ch->delay = (ch->delay & 3u) + period(a, c);
        }
    }
    if (c == GB_PULSE1) {
        a->sweep_freq = (uint16_t)frequency(a, c);
        a->sweep_neg = false;
        reload_sweep(a);
        a->sweep_on = (a->reg[NR10] & (SWEEP_PERIOD | SWEEP_SHIFT)) != 0;
        if (a->reg[NR10] & SWEEP_SHIFT) {
            sweep_calc(a, false);
        }
    }
    if (!dac_on(a, c)) {
        ch->on = false;
    }
}

/* The APU switched off or on: FF10h-FF25h cleared, the channels with them (the DMG's lengths
 * kept, the Color's full). */
static void switch_off(GbApu *a)
{
    unsigned c;
    memset(a->reg, 0, NR52);
    for (c = 0; c < GB_APU_CHANNELS; c++) {
        uint16_t length = a->color ? (c == GB_WAVE ? 256u : 64u) : a->ch[c].length;
        memset(&a->ch[c], 0, sizeof a->ch[c]);
        a->ch[c].length = length;
    }
    a->sweep_freq = 0;
    a->sweep_timer = 0;
    a->sweep_on = a->sweep_neg = false;
    a->sample = 0;
}

/* Register `r` written (`old` before): its effect. */
static void written(GbApu *a, unsigned r, uint8_t old, uint8_t value)
{
    unsigned c = r / 5u;
    switch (r) {
    case NR10:
        if (a->sweep_on && a->sweep_neg && !(value & SWEEP_NEG)) {
            a->ch[GB_PULSE1].on = false;
        }
        break;
    case NR11: case NR21: case NR41:
        a->ch[c].length = (uint16_t)(64u - (value & 63u));
        break;
    case NR31:
        a->ch[GB_WAVE].length = (uint16_t)(256u - value);
        break;
    case NR12: case NR22: case NR42: case NR30:
        if (!dac_on(a, c)) {
            a->ch[c].on = false;
        }
        break;
    case NR14: case NR24: case NR34: case NR44:
        trigger(a, c, old);
        break;
    case NR52:
        if ((old ^ value) & POWER) {
            a->reg[NR52] = old;
            switch_off(a);
            a->reg[NR52] = (uint8_t)(value & POWER);
            a->seq = 0;
            a->seq_at = EMU_TIME_NEVER;
        }
        break;
    default:
        break;
    }
}

/* Wave RAM's byte the CPU reaches at `now` (the APU run up to it), or -1. */
static int wave_index(const GbApu *a, unsigned reg, EmuTime now)
{
    if (!a->ch[GB_WAVE].on) {
        return (int)(reg & 0x0Fu);
    }
    if (a->color) {
        return a->ch[GB_WAVE].step >> 1;
    }
    return now - a->wave_at < WAVE_ACCESS_DOTS ? a->ch[GB_WAVE].step >> 1 : -1;
}

/* ---- API ---------------------------------------------------------------------------- */

void gb_apu_init(GbApu *a, EmuSound *sound, const GbTimer *timer)
{
    memset(a, 0, sizeof *a);
    a->sound = sound;
    a->timer = timer;
    a->seq_at = EMU_TIME_NEVER;
    emu_sound_add_source(sound, update, a);
}

void gb_apu_power_on(GbApu *a, bool color, bool booted, EmuTime now)
{
    size_t i;
    a->color = color;
    a->seq_bit = SEQ_BIT;
    a->synced = now;
    a->frame = emu_clock_ticks(&a->sound->clock, now);
    clear_sums(a);
    a->reg[NR52] = 0;
    switch_off(a);
    memset(a->wave, 0, sizeof a->wave);
    for (i = 0; i < GB_APU_CHANNELS; i++) {
        a->ch[i].length = 0;
    }
    a->seq = 0;
    a->seq_at = EMU_TIME_NEVER;
    a->wave_at = 0;
    a->lfsr = 0;
    if (booted) {
        for (i = 0; i < CORE_ARRAY_COUNT(BOOT_WRITES); i++) {
            gb_apu_write(a, BOOT_WRITES[i][0], BOOT_WRITES[i][1], now);
        }
        a->ch[GB_PULSE1].volume = 0;          /* the chime faded out */
        a->ch[GB_PULSE1].env_on = false;
    }
}

uint8_t gb_apu_read(GbApu *a, unsigned reg, EmuTime now)
{
    advance(a, now);
    if (reg >= WAVE_RAM) {
        int i = wave_index(a, reg, now);
        return i >= 0 ? a->wave[i] : 0xFFu;
    }
    if (reg == NR52) {
        unsigned c, value = (a->reg[NR52] & POWER) | READ_MASK[NR52];
        for (c = 0; c < GB_APU_CHANNELS; c++) {
            value |= (unsigned)a->ch[c].on << c;
        }
        return (uint8_t)value;
    }
    return (uint8_t)((reg < NR52 ? a->reg[reg] : 0u) | READ_MASK[reg]);
}

void gb_apu_write(GbApu *a, unsigned reg, uint8_t value, EmuTime now)
{
    uint8_t old;
    advance(a, now);
    if (reg >= WAVE_RAM) {
        int i = wave_index(a, reg, now);
        if (i >= 0) {
            a->wave[i] = value;
        }
        return;
    }
    if (reg > NR52) {
        return;
    }
    if (!powered(a) && reg != NR52) {
        if (a->color || (reg != NR11 && reg != NR21 && reg != NR31 && reg != NR41)) {
            return;                         /* the DMG's lengths alone */
        }
        if (reg != NR31) {
            value &= 0x3Fu;
        }
    }
    old = a->reg[reg];
    a->reg[reg] = value;
    written(a, reg, old, value);
}

void gb_apu_set_double(GbApu *a, bool fast, EmuTime now)
{
    advance(a, now);
    a->seq_bit = (uint8_t)(fast ? SEQ_BIT + 1u : SEQ_BIT);
    a->seq_at = EMU_TIME_NEVER;
}

uint8_t gb_apu_read_pcm(GbApu *a, unsigned which, EmuTime now)
{
    unsigned c = which * 2u;
    advance(a, now);
    return (uint8_t)(output(a, c) | output(a, c + 1u) << 4);
}

void gb_apu_div_write(GbApu *a, EmuTime now)
{
    advance(a, now);
    if (powered(a) && (gb_timer_counter(a->timer, now) >> a->seq_bit & 1u)) {
        frame_step(a);
    }
    a->seq_at = EMU_TIME_NEVER;
}
