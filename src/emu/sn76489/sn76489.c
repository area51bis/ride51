/*
 * emu/sn76489/sn76489.c - The SN76489 (see sn76489.h).
 */
#include "emu/sn76489/sn76489.h"

#include <string.h>

#define REG_VOLUME 0x01u         /* a latch's bit 4: the volume of the channel */
#define NOISE_WHITE 0x04u

/* The volumes, 2 dB a step, for a channel whose loudest is a quarter of the mix's range: the
 * four channels fit. */
static const int32_t LEVEL[16] = {
    8192, 6507, 5169, 4106, 3261, 2590, 2058, 1634, 1298, 1031, 819, 651, 517, 411, 326, 0
};

/* Each variant's shift register: its top bit and the white noise's taps. */
static const struct {
    uint16_t top, taps;
} SHIFT[SN_VARIANT_COUNT] = {
    { 0x8000u, 0x0009u },        /* SN_SEGA */
    { 0x4000u, 0x0003u },        /* SN_TI */
};

/* The noise counter's reload by rate (bits 1-0); 3: channel 3's period. */
static const uint16_t NOISE_RELOAD[3] = { 0x10u, 0x20u, 0x40u };

/* ---- Generators ---- */

/* Whether a tone is held high (its period 0 or 1). */
CORE_INLINE bool held(uint16_t period)
{
    return period <= 1u;
}

static uint16_t noise_reload(const Sn76489 *sn)
{
    unsigned rate = sn->noise & 3u;
    if (rate < 3u) {
        return NOISE_RELOAD[rate];
    }
    return sn->tone[2] ? sn->tone[2] : 1u;
}

static void shift_noise(Sn76489 *sn)
{
    uint16_t l = sn->lfsr, top = SHIFT[sn->variant].top;
    unsigned taps = (sn->noise & NOISE_WHITE) ? (l & SHIFT[sn->variant].taps) : (l & 1u);
    unsigned feedback = taps;
    feedback ^= feedback >> 8;
    feedback ^= feedback >> 4;
    feedback ^= feedback >> 2;
    feedback ^= feedback >> 1;
    l = (uint16_t)((l >> 1) | ((feedback & 1u) ? top : 0u));
    sn->lfsr = l;
    sn->out[SN_NOISE] = (uint8_t)(l & 1u);
}

#define STEREO_BOTH 0xFFu        /* every channel to both sides */

/* The level now of the channels in `channels` (a bit each, tone 0 bit 0). */
static int32_t level_now(const Sn76489 *sn, unsigned channels)
{
    int32_t level = 0;
    unsigned c;
    for (c = 0; c < SN_CHANNELS; c++) {
        if (sn->out[c] && ((channels >> c) & 1u)) {
            level += LEVEL[sn->volume[c]];
        }
    }
    return level;
}

/* `k` steps at the levels now added to each side's sum (both the same without stereo). */
static void sum_levels(Sn76489 *sn, uint64_t k)
{
    if (sn->stereo == STEREO_BOTH) {
        int64_t level = (int64_t)level_now(sn, 0x0Fu) * (int64_t)k;
        sn->sum[0] += level;
        sn->sum[1] += level;
    } else {
        sn->sum[0] += (int64_t)level_now(sn, sn->stereo >> 4) * (int64_t)k;
        sn->sum[1] += (int64_t)level_now(sn, sn->stereo & 0x0Fu) * (int64_t)k;
    }
}

/* Steps until the next change of any output (a reload), at most `limit`. */
static uint64_t next_change(const Sn76489 *sn, uint64_t limit)
{
    unsigned c;
    for (c = 0; c < SN_CHANNELS; c++) {
        if ((c == SN_NOISE || !held(sn->tone[c])) && sn->count[c] < limit) {
            limit = sn->count[c];
        }
    }
    return limit;
}

/* `count` steps, in spans between changes, their level added to the sum. */
static void run_steps(Sn76489 *sn, uint64_t count)
{
    while (count > 0) {
        uint64_t k = next_change(sn, count);
        unsigned c;
        sum_levels(sn, k);
        sn->summed += (uint32_t)k;
        count -= k;
        for (c = 0; c < 3; c++) {
            if (held(sn->tone[c])) {
                continue;
            }
            sn->count[c] = (uint16_t)(sn->count[c] - k);
            if (sn->count[c] == 0) {
                sn->count[c] = sn->tone[c];
                sn->out[c] ^= 1u;
            }
        }
        sn->count[SN_NOISE] = (uint16_t)(sn->count[SN_NOISE] - k);
        if (sn->count[SN_NOISE] == 0) {
            sn->count[SN_NOISE] = noise_reload(sn);
            sn->noise_phase ^= 1u;
            if (sn->noise_phase) {
                shift_noise(sn);
            }
        }
    }
}

/* Nothing sounds. */
static bool quiet(const Sn76489 *sn)
{
    return (sn->volume[0] & sn->volume[1] & sn->volume[2] & sn->volume[3]) == 15u;
}

/* ---- Output ---- */

static void emit_frame(Sn76489 *sn)
{
    int32_t *mix = emu_sound_at(sn->sound, sn->frame);
    unsigned side;
    for (side = 0; side < 2; side++) {
        int32_t level = sn->summed != 0 && !sn->muted
                            ? (int32_t)(sn->sum[side] / (int64_t)sn->summed) : 0;
        mix[side] += emu_high_pass(&sn->filter[side], level);
        sn->sum[side] = 0;
    }
    sn->summed = 0;
    sn->frame++;
}

static void clear_sums(Sn76489 *sn)
{
    sn->sum[0] = sn->sum[1] = 0;
    sn->summed = 0;
}

/* The chip up to master time `to`, mixing every frame done. */
static void advance(Sn76489 *sn, EmuTime to)
{
    EmuSound *sound = sn->sound;
    uint64_t target = emu_clock_ticks(&sn->steps, to);
    if (!emu_sound_on(sound)) {
        sn->step = CORE_MAX(sn->step, target);
        sn->frame = emu_clock_ticks(&sound->clock, to);
        clear_sums(sn);
        return;
    }
    if (sn->frame < sound->base) {
        sn->frame = sound->base;
        clear_sums(sn);
    }
    while (sn->step < target) {
        uint64_t frame_end = emu_clock_ticks(&sn->steps,
                                             emu_clock_time(&sound->clock, sn->frame + 1));
        uint64_t until = CORE_MIN(target, frame_end);
        if (until > sn->step) {
            if (quiet(sn) && emu_high_pass_at_rest(&sn->filter[0], 0) &&
                emu_high_pass_at_rest(&sn->filter[1], 0)) {
                sn->summed += (uint32_t)(until - sn->step);   /* silence */
            } else {
                run_steps(sn, until - sn->step);
            }
            sn->step = until;
        }
        if (sn->step >= frame_end) {
            emit_frame(sn);
        }
    }
}

static void update(void *user, uint64_t frame)
{
    Sn76489 *sn = (Sn76489 *)user;
    advance(sn, emu_clock_time(&sn->sound->clock, frame));
}

/* ---- API ---- */

void sn_set_muted(Sn76489 *sn, EmuTime when, bool muted)
{
    advance(sn, when);
    sn->muted = muted;
}

void sn_set_stereo(Sn76489 *sn, EmuTime when, uint8_t value)
{
    advance(sn, when);
    sn->stereo = value;
}

void sn_init(Sn76489 *sn, SnVariant variant, EmuSound *sound, uint64_t master_hz,
             unsigned divider)
{
    memset(sn, 0, sizeof *sn);
    sn->sound = sound;
    sn->variant = (uint8_t)variant;
    emu_clock_init(&sn->steps, master_hz, 16u * divider, master_hz);
    emu_sound_add_source(sound, update, sn);
    sn_reset(sn, 0);
}

void sn_reset(Sn76489 *sn, EmuTime now)
{
    unsigned c;
    advance(sn, now);
    memset(sn->tone, 0, sizeof sn->tone);
    sn->noise = 0;
    sn->latched = 0;
    for (c = 0; c < SN_CHANNELS; c++) {
        sn->volume[c] = 15;
        sn->count[c] = 1;
        sn->out[c] = 0;
    }
    sn->noise_phase = 0;
    sn->lfsr = SHIFT[sn->variant].top;
    sn->stereo = STEREO_BOTH;
}

/* Register `r` (the latch's numbering) given `value`'s bits: `high` the data byte's. */
static void set_reg(Sn76489 *sn, unsigned r, uint8_t value, bool high)
{
    unsigned c = r >> 1;
    if (r & REG_VOLUME) {
        sn->volume[c] = value & 0x0Fu;
    } else if (c == SN_NOISE) {
        sn->noise = value & 0x07u;
        sn->lfsr = SHIFT[sn->variant].top;
        sn->out[SN_NOISE] = 0;
    } else if (high) {
        sn->tone[c] = (uint16_t)((sn->tone[c] & 0x00Fu) | ((value & 0x3Fu) << 4));
    } else {
        sn->tone[c] = (uint16_t)((sn->tone[c] & 0x3F0u) | (value & 0x0Fu));
    }
    if (c < SN_NOISE && held(sn->tone[c])) {
        sn->out[c] = 1;
        sn->count[c] = 1;
    }
}

void sn_write(Sn76489 *sn, EmuTime when, uint8_t value)
{
    advance(sn, when);
    if (value & 0x80u) {
        sn->latched = (uint8_t)((value >> 4) & 7u);
        set_reg(sn, sn->latched, value, false);
    } else {
        set_reg(sn, sn->latched, value, true);
    }
}

unsigned sn_reg(const Sn76489 *sn, unsigned index)
{
    unsigned c = (index >> 1) & 3u;
    if (index & REG_VOLUME) {
        return sn->volume[c];
    }
    return c == SN_NOISE ? sn->noise : sn->tone[c];
}
