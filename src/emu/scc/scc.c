/*
 * emu/scc/scc.c - Konami's SCC (see scc.h).
 */
#include "emu/scc/scc.h"

#include <string.h>

#define REG_WAVES   0x80u    /* below: the waveforms */
#define REG_VOLUME  0x0Au    /* in 80h-8Fh (and 90h-9Fh): periods 0-9, volumes, enable */
#define REG_ENABLE  0x0Fu
#define REG_LAST    0xA0u    /* from here: nothing, ... */
#define REG_DEFORM  0xE0u    /* ... from here the deformation register */
#define LEVEL_SCALE 32       /* a channel's output to the mix's levels (the AY's) */
#define STOPPED     8u       /* periods up to this stop the channel */

#define DEFORM_HIGH    0x01u
#define DEFORM_LOW     0x02u
#define DEFORM_RESTART 0x20u
#define DEFORM_ROTATE  0xC0u

/* By the deformation register's bits 7-6: the waveforms that rotate and those that cannot be
 * written (a bit each, waveform n bit n). */
static const struct {
    uint8_t rotate, locked;
} ROTATION[4] = { { 0x0, 0x0 }, { 0xF, 0xF }, { 0x8, 0x8 }, { 0x7, 0xF } };

/* Channel `c`'s waveform. */
static const int8_t *wave_of(const Scc *s, unsigned c)
{
    return s->wave[c < SCC_WAVES ? c : SCC_WAVES - 1u];
}

/* Channel `c`'s output at its position: its sample x its volume, the low 4 bits dropped. */
static int64_t output(const Scc *s, unsigned c)
{
    if (!(s->enable >> c & 1u)) {
        return 0;
    }
    return (int64_t)(((int)wave_of(s, c)[s->pos[c]] * (int)s->volume[c]) >> 4) * LEVEL_SCALE;
}

/* `count` clocks: each channel's positions, the sounding ones' levels added to the sum. */
static void run_clocks(Scc *s, uint64_t count)
{
    unsigned c;
    for (c = 0; c < SCC_CHANNELS; c++) {
        uint64_t left = count;
        if (s->period[c] <= STOPPED) {
            s->sum += output(s, c) * (int64_t)count;
            continue;
        }
        while (left > 0) {
            uint64_t k = left < s->count[c] ? left : s->count[c];
            s->sum += output(s, c) * (int64_t)k;
            left -= k;
            s->count[c] = (uint16_t)(s->count[c] - k);
            if (s->count[c] == 0) {
                s->pos[c] = (uint8_t)((s->pos[c] + 1u) % SCC_WAVE_LEN);
                s->count[c] = (uint16_t)(s->period[c] + 1u);
            }
        }
    }
    s->summed += (uint32_t)count;
}

/* Nothing sounds: no channel enabled with a volume. */
static bool quiet(const Scc *s)
{
    unsigned c;
    for (c = 0; c < SCC_CHANNELS; c++) {
        if ((s->enable >> c & 1u) && s->volume[c] != 0) {
            return false;
        }
    }
    return true;
}

static void emit_frame(Scc *s)
{
    int32_t *mix = emu_sound_at(s->sound, s->frame);
    int32_t level = s->summed != 0 ? (int32_t)(s->sum / (int64_t)s->summed) : 0;
    int32_t out = emu_high_pass(&s->filter, level);
    mix[0] += out;
    mix[1] += out;
    s->sum = 0;
    s->summed = 0;
    s->frame++;
}

/* The chip up to master time `to`, mixing every frame done. */
static void advance(Scc *s, EmuTime to)
{
    EmuSound *sound = s->sound;
    uint64_t target = emu_clock_ticks(&s->clocks, to);
    if (!emu_sound_on(sound)) {
        s->clock = target > s->clock ? target : s->clock;
        s->frame = emu_clock_ticks(&sound->clock, to);
        s->sum = 0;
        s->summed = 0;
        return;
    }
    if (s->frame < sound->base) {
        s->frame = sound->base;
        s->sum = 0;
        s->summed = 0;
    }
    while (s->clock < target) {
        uint64_t frame_end = emu_clock_ticks(&s->clocks,
                                             emu_clock_time(&sound->clock, s->frame + 1));
        uint64_t until = target < frame_end ? target : frame_end;
        if (until > s->clock) {
            if (quiet(s) && emu_high_pass_at_rest(&s->filter, 0)) {
                s->summed += (uint32_t)(until - s->clock);   /* silence */
            } else {
                run_clocks(s, until - s->clock);
            }
            s->clock = until;
        }
        if (s->clock >= frame_end) {
            emit_frame(s);
        }
    }
}

static void update(void *user, uint64_t frame)
{
    Scc *s = (Scc *)user;
    advance(s, emu_clock_time(&s->sound->clock, frame));
}

void scc_init(Scc *s, EmuSound *sound, uint32_t clock_hz, uint64_t master_hz)
{
    memset(s, 0, sizeof *s);
    s->sound = sound;
    emu_clock_init(&s->clocks, clock_hz, 1, master_hz);
    emu_sound_add_source(sound, update, s);
    scc_reset(s, 0);
}

void scc_reset(Scc *s, EmuTime now)
{
    unsigned c;
    advance(s, now);
    memset(s->wave, 0, sizeof s->wave);
    memset(s->written, 0, sizeof s->written);
    memset(s->period, 0, sizeof s->period);
    memset(s->volume, 0, sizeof s->volume);
    s->enable = 0;
    s->deform = 0;
    s->deform_clock = s->clock;
    for (c = 0; c < SCC_CHANNELS; c++) {
        s->count[c] = 1;
        s->pos[c] = 0;
    }
}

/* The deformation register set at the current clock (the rotation counted from it). */
static void set_deform(Scc *s, uint8_t value)
{
    if (value != s->deform) {
        s->deform = value;
        s->deform_clock = s->clock;
    }
}

/* Channel c's period written: as the deformation register leaves it, the count started again. */
static void set_period(Scc *s, unsigned c, uint16_t written)
{
    uint16_t period = written;
    s->written[c] = written;
    if (s->deform & DEFORM_LOW) {
        period &= 0xFFu;
    } else if (s->deform & DEFORM_HIGH) {
        period >>= 8;
    }
    s->period[c] = period;
    s->count[c] = (uint16_t)(period + 1u);
    if (s->deform & DEFORM_RESTART) {
        s->pos[c] = 0;
        s->deform_clock = s->clock;
    }
}

void scc_write(Scc *s, EmuTime when, uint8_t reg, uint8_t value)
{
    unsigned r = reg & 0x0Fu;
    advance(s, when);
    if (reg >= REG_DEFORM) {
        set_deform(s, value);
    } else if (reg >= REG_LAST) {
        return;
    } else if (reg < REG_WAVES) {
        if (!(ROTATION[s->deform >> 6].locked >> (reg >> 5) & 1u)) {
            s->wave[reg >> 5][reg & 0x1Fu] = (int8_t)value;
        }
    } else if (r < REG_VOLUME) {
        unsigned c = r >> 1;
        set_period(s, c, (uint16_t)((r & 1u) ? ((s->written[c] & 0x0FFu) | (value & 0x0Fu) << 8)
                                              : ((s->written[c] & 0xF00u) | value)));
    } else if (r < REG_ENABLE) {
        s->volume[r - REG_VOLUME] = value & 0x0Fu;
    } else {
        s->enable = value & 0x1Fu;
    }
}

uint8_t scc_read(Scc *s, EmuTime when, uint8_t reg)
{
    unsigned w = reg >> 5, shift = 0;
    advance(s, when);
    if (reg >= REG_DEFORM) {
        set_deform(s, 0xFF);
        return 0xFF;
    }
    if (reg >= REG_WAVES) {
        return 0xFF;
    }
    if (ROTATION[s->deform >> 6].rotate >> w & 1u) {
        /* the fourth waveform rotates at the fifth channel's period when all rotate */
        unsigned c = w == 3u && (s->deform & DEFORM_ROTATE) == 0x40u ? 4u : w;
        shift = (unsigned)((s->clock - s->deform_clock) / (s->period[c] + 1u));
    }
    return (uint8_t)s->wave[w][(reg + shift) & 0x1Fu];
}
