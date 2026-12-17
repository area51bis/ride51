/*
 * emu/ym2413/ym2413.c - Yamaha's YM2413 (see ym2413.h).
 */
#include "emu/ym2413/ym2413.h"

#include "emu/common/emu_fm.h"

#include <string.h>

#define REG_RHYTHM  0x0Eu
#define RHYTHM_ON   0x20u
#define REG_FNUM    0x10u      /* 10h-18h: the F-numbers' low 8 bits */
#define REG_KEY     0x20u      /* 20h-28h: sustain (5), key (4), block (3-1), F-number bit 8 */
#define REG_VOLUME  0x30u      /* 30h-38h: instrument (7-4), volume (3-0) */
#define KEY_ON      0x10u
#define SUSTAIN_ON  0x20u
#define PATCH_SIZE  8u
#define RHYTHM_FROM 6u         /* the rhythm mode's channels: 6-8 */
#define EG_MAX      255
#define DAMP_END    248        /* a struck note's damping ends: the attack starts */
#define INDEX_SHIFT 9u         /* the 19-bit phase to the tables' 10 bits */
#define PHASE_MASK  0x7FFFFu
#define NO_RATE     13u        /* EG_INC's row of no steps */
#define DAMP_RATE   12u        /* a struck note's damping (4 bits, as the instruments') */
#define SUS_RATE    5u         /* the release with the sustain on */
#define DECAY_RATE  7u         /* the release of an instrument that does not hold */
#define AM_STEPS    210u       /* the tremolo's triangle: 105 up, 105 down, a step each ... */
#define AM_SHIFT    6u         /* ... 64 samples (3.7 Hz) */
#define PM_SHIFT    10u        /* the vibrato's 8 steps: each 1024 samples (6.1 Hz) */
#define NOISE_TAPS  0x800302u

/* The envelope's states. */
enum { EG_DAMP, EG_ATTACK, EG_DECAY, EG_SUSTAIN, EG_RELEASE, EG_OFF };

/* The instruments in the chip's ROM (1-15) and the rhythm's (bass drum; hi-hat and snare;
 * tom and cymbal): the modulator's and the carrier's AM PM EG KSR MUL; the modulator's KSL
 * and TL; the carrier's KSL, DC, DM, FB; their AR DR; their SL RR. */
static const uint8_t ROM[19][PATCH_SIZE] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 },   /* 0: the user's (00h-07h) */
    { 0x71, 0x61, 0x1E, 0x17, 0xD0, 0x78, 0x00, 0x17 },   /* violin */
    { 0x13, 0x41, 0x1A, 0x0D, 0xD8, 0xF7, 0x23, 0x13 },   /* guitar */
    { 0x13, 0x01, 0x99, 0x00, 0xF2, 0xC4, 0x21, 0x23 },   /* piano */
    { 0x11, 0x61, 0x0E, 0x07, 0x8D, 0x64, 0x70, 0x27 },   /* flute */
    { 0x32, 0x21, 0x1E, 0x06, 0xE1, 0x76, 0x01, 0x28 },   /* clarinet */
    { 0x31, 0x22, 0x16, 0x05, 0xE0, 0x71, 0x00, 0x18 },   /* oboe */
    { 0x21, 0x61, 0x1D, 0x07, 0x82, 0x81, 0x11, 0x07 },   /* trumpet */
    { 0x33, 0x21, 0x2D, 0x13, 0xB0, 0x70, 0x00, 0x07 },   /* organ */
    { 0x61, 0x61, 0x1B, 0x06, 0x64, 0x65, 0x10, 0x17 },   /* horn */
    { 0x41, 0x61, 0x0B, 0x18, 0x85, 0xF0, 0x81, 0x07 },   /* synthesizer */
    { 0x33, 0x01, 0x83, 0x11, 0xEA, 0xEF, 0x10, 0x04 },   /* harpsichord */
    { 0x17, 0xC1, 0x24, 0x07, 0xF8, 0xF8, 0x22, 0x12 },   /* vibraphone */
    { 0x61, 0x50, 0x0C, 0x05, 0xD2, 0xF5, 0x40, 0x42 },   /* synthesizer bass */
    { 0x01, 0x01, 0x55, 0x03, 0xE9, 0x90, 0x03, 0x02 },   /* acoustic bass */
    { 0x41, 0x41, 0x89, 0x03, 0xF1, 0xE4, 0xC0, 0x13 },   /* electric guitar */
    { 0x01, 0x01, 0x18, 0x0F, 0xDF, 0xF8, 0x6A, 0x6D },   /* bass drum */
    { 0x01, 0x01, 0x00, 0x00, 0xC8, 0xD8, 0xA7, 0x68 },   /* hi-hat, snare drum */
    { 0x05, 0x01, 0x00, 0x00, 0xF8, 0xAA, 0x59, 0x55 },   /* tom, cymbal */
};

/* The multipliers x 2 (1/2, 1, 2, ... 10, 10, 12, 12, 15, 15). */
static const uint8_t MUL2[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };

/* The key scaling's level by the F-number's top 4 bits (6 dB an octave, 0.1875 dB). */
static const uint8_t KSL_ROM[16] = {
    0, 32, 40, 45, 48, 51, 53, 55, 56, 58, 59, 60, 61, 62, 63, 64
};

/* The vibrato: the F-number x 2 moved by its top 3 bits, at each of the 8 steps. */
static const int8_t PM[8][8] = {
    { 0, 0, 0, 0, 0, 0, 0, 0 },  { 0, 0, 1, 0, 0, 0, -1, 0 },
    { 0, 1, 2, 1, 0, -1, -2, -1 }, { 0, 1, 3, 1, 0, -1, -3, -1 },
    { 0, 2, 4, 2, 0, -2, -4, -2 }, { 0, 2, 5, 2, 0, -2, -5, -2 },
    { 0, 3, 6, 3, 0, -3, -6, -3 }, { 0, 3, 7, 3, 0, -3, -7, -3 },
};

/* The envelope's steps (0.1875 dB) at each of 8 turns: rates 4-51 by their low 2 bits (rows
 * 0-3, a turn each 2^(12 - rate / 4) samples), 52-59 (4-11), 60-63 (12); 13: none. */
static const uint8_t EG_INC[14][8] = {
    { 0, 1, 0, 1, 0, 1, 0, 1 }, { 0, 1, 0, 1, 1, 1, 0, 1 },
    { 0, 1, 1, 1, 0, 1, 1, 1 }, { 0, 1, 1, 1, 1, 1, 1, 1 },
    { 1, 1, 1, 1, 1, 1, 1, 1 }, { 1, 1, 1, 2, 1, 1, 1, 2 },
    { 1, 2, 1, 2, 1, 2, 1, 2 }, { 1, 2, 2, 2, 1, 2, 2, 2 },
    { 2, 2, 2, 2, 2, 2, 2, 2 }, { 2, 2, 2, 4, 2, 2, 2, 4 },
    { 2, 4, 2, 4, 2, 4, 2, 4 }, { 2, 4, 4, 4, 2, 4, 4, 4 },
    { 4, 4, 4, 4, 4, 4, 4, 4 }, { 0, 0, 0, 0, 0, 0, 0, 0 },
};

/* The rhythm's keys in 0Eh, by slot from 12: the bass drum's two, hi-hat, snare, tom, cymbal. */
static const uint8_t RHYTHM_KEY[6] = { 0x10, 0x10, 0x01, 0x08, 0x04, 0x02 };

CORE_INLINE bool rhythm_on(const Ym2413 *y)
{
    return (y->reg[REG_RHYTHM] & RHYTHM_ON) != 0;
}

/* Channel `c`'s instrument: its 8 bytes. */
static const uint8_t *patch_of(const Ym2413 *y, unsigned c)
{
    unsigned i = y->reg[REG_VOLUME + c] >> 4;
    if (c >= RHYTHM_FROM && rhythm_on(y)) {
        return ROM[16u + c - RHYTHM_FROM];
    }
    return i == 0 ? y->reg : ROM[i];
}

/* Slot `s` in envelope state `state`: its rate's steps; an attack of rate 60 or more at once. */
static void set_state(Ym2413Slot *s, unsigned state)
{
    unsigned r4 = s->rates[state], rate, h;
    s->state = (uint8_t)state;
    rate = r4 == 0 ? 0u : CORE_MIN(63u, r4 * 4u + s->rks);
    h = rate >> 2;
    if (rate == 0) {
        s->shift = 0;
        s->row = NO_RATE;
    } else {
        s->shift = (uint8_t)(h < 12u ? 12u - h : 0u);
        s->row = (uint8_t)(h <= 12u ? (rate & 3u) : h < 15u ? (h - 12u) * 4u + (rate & 3u) : 12u);
    }
    if (state == EG_ATTACK && rate >= 60u) {
        s->eg = 0;
        set_state(s, EG_DECAY);
    }
}

static void start_attack(Ym2413Slot *s)
{
    s->phase = 0;
    set_state(s, EG_ATTACK);
}

/* Channel `c`'s slots from its registers and instrument. */
static void update_channel(Ym2413 *y, unsigned c)
{
    const uint8_t *p = patch_of(y, c);
    unsigned fnum = y->reg[REG_FNUM + c] | (y->reg[REG_KEY + c] & 1u) << 8;
    unsigned block = (y->reg[REG_KEY + c] >> 1) & 7u;
    unsigned volume = y->reg[REG_VOLUME + c] & 0x0Fu, instrument = y->reg[REG_VOLUME + c] >> 4;
    bool sus = (y->reg[REG_KEY + c] & SUSTAIN_ON) != 0;
    bool rhythm = c > RHYTHM_FROM && rhythm_on(y);   /* hi-hat and tom: volumes, not TL */
    int ksl = (int)(KSL_ROM[fnum >> 5] << 1) - (int)((8u - block) << 4);
    unsigned k;
    for (k = 0; k < 2u; k++) {
        Ym2413Slot *s = &y->slot[2u * c + k];
        unsigned bits = p[k], kind = p[2u + k] >> 6;
        unsigned tl = k == 0 ? (rhythm ? instrument << 3 : (p[2] & 0x3Fu) << 1) : volume << 3;
        s->fnum = (uint16_t)fnum;
        s->block = (uint8_t)block;
        s->mul2 = MUL2[bits & 0x0Fu];
        s->step = ((fnum << block) * s->mul2) >> 1;
        s->am = (bits & 0x80u) != 0;
        s->pm = (bits & 0x40u) != 0;
        s->rks = (uint8_t)((bits & 0x10u) ? (block << 1 | fnum >> 8) : block >> 1);
        s->half = (p[3] >> (3u + k) & 1u) != 0;
        s->tll = (uint8_t)(tl + (kind != 0 && ksl > 0 ? (unsigned)ksl >> (3u - kind) : 0u));
        s->sl = (uint8_t)((p[6u + k] >> 4) << 4);
        s->fb = (uint8_t)(k == 0 && (p[3] & 7u) ? 9u - (p[3] & 7u) : 0u);
        s->rates[EG_DAMP] = DAMP_RATE;
        s->rates[EG_ATTACK] = p[4u + k] >> 4;
        s->rates[EG_DECAY] = p[4u + k] & 0x0Fu;
        s->rates[EG_SUSTAIN] = (bits & 0x20u) ? 0u : p[6u + k] & 0x0Fu;
        s->rates[EG_RELEASE] = sus ? SUS_RATE : (bits & 0x20u) ? p[6u + k] & 0x0Fu : DECAY_RATE;
        s->rates[EG_OFF] = 0;
        set_state(s, s->state);
    }
}

/* The keys from 20h-28h and, in the rhythm mode, 0Eh: a key struck damps the slot's note
 * and starts it again, a key let go releases it. */
static void update_keys(Ym2413 *y)
{
    unsigned i;
    for (i = 0; i < YM2413_SLOTS; i++) {
        Ym2413Slot *s = &y->slot[i];
        bool key = (y->reg[REG_KEY + i / 2u] & KEY_ON) != 0;
        if (i >= 2u * RHYTHM_FROM && rhythm_on(y)) {
            key = key || (y->reg[REG_RHYTHM] & RHYTHM_KEY[i - 2u * RHYTHM_FROM]) != 0;
        }
        if (key && !s->key) {
            if (s->eg >= DAMP_END) {
                start_attack(s);
            } else {
                set_state(s, EG_DAMP);
            }
        } else if (!key && s->key && s->state != EG_OFF) {
            set_state(s, EG_RELEASE);
        }
        s->key = key;
    }
}

/* ---- A sample ------------------------------------------------------------------- */

/* The envelope's step at sample `count`. */
static void eg_step(Ym2413Slot *s, uint32_t count)
{
    int inc;
    if ((count & ((1u << s->shift) - 1u)) != 0) {
        return;
    }
    inc = EG_INC[s->row][(count >> s->shift) & 7u];
    if (inc == 0) {
        return;
    }
    if (s->state == EG_ATTACK) {
        s->eg = (int16_t)(s->eg - (((s->eg + 1) * inc + 7) >> 3));
        if (s->eg <= 0) {
            s->eg = 0;
            set_state(s, EG_DECAY);
        }
        return;
    }
    s->eg = (int16_t)(s->eg + inc);
    if (s->state == EG_DAMP) {
        if (s->eg >= DAMP_END) {
            start_attack(s);
        }
    } else if (s->state == EG_DECAY) {
        if (s->eg >= s->sl) {
            set_state(s, EG_SUSTAIN);
        }
    } else if (s->eg >= EG_MAX) {
        s->eg = EG_MAX;
        set_state(s, EG_OFF);
    }
}

/* Slot `s`'s output at table index `index` (10 bits a cycle): -4084..4084. */
static int32_t op_out(const Ym2413Slot *s, unsigned index, unsigned am)
{
    unsigned att = (unsigned)(s->eg >> 1) + s->tll + (s->am ? am : 0u), quarter, level;
    int32_t v;
    index &= 0x3FFu;
    if (s->half && (index & 0x200u)) {
        return 0;
    }
    quarter = (index & 0x100u) ? ~index & 0xFFu : index & 0xFFu;
    level = EMU_FM_LOG_SIN[quarter] + (CORE_MIN(att, 127u) << 4);
    if (level >= (13u << 8)) {
        return 0;
    }
    v = (int32_t)(EMU_FM_EXP[level & 0xFFu] >> (level >> 8));
    return (index & 0x200u) ? -v : v;
}

/* A two-operator channel's output: the carrier modulated by the modulator, its feedback. */
static int32_t channel_out(Ym2413 *y, unsigned c)
{
    Ym2413Slot *m = &y->slot[2u * c], *car = m + 1;
    int32_t fb, out;
    if (car->state == EG_OFF) {
        return 0;
    }
    fb = m->fb ? (m->out[0] + m->out[1]) >> m->fb : 0;
    out = m->state == EG_OFF ? 0 : op_out(m, (m->phase >> INDEX_SHIFT) + (unsigned)fb, y->am);
    m->out[1] = m->out[0];
    m->out[0] = out;
    return op_out(car, (car->phase >> INDEX_SHIFT) + (unsigned)out, y->am);
}

/* The rhythm's five sounds (channels 6-8), each twice a channel's. */
static int32_t rhythm_out(Ym2413 *y)
{
    const Ym2413Slot *hh = &y->slot[14], *sd = &y->slot[15], *tom = &y->slot[16];
    const Ym2413Slot *cym = &y->slot[17];
    unsigned p = hh->phase >> INDEX_SHIFT, q = cym->phase >> INDEX_SHIFT, noise = y->noise & 1u;
    bool ring = ((((p >> 2) ^ (p >> 7)) | (p >> 3)) & 1u) || (((q >> 3) ^ (q >> 5)) & 1u);
    int32_t out = channel_out(y, RHYTHM_FROM);
    if (hh->state != EG_OFF) {
        unsigned index = ring ? 0x234u : 0x0D0u;
        if (noise) {
            index = (index & 0x200u) ? 0x2D0u : 0x034u;
        }
        out += op_out(hh, index, y->am);
    }
    if (sd->state != EG_OFF) {
        out += op_out(sd, ((p & 0x100u) ? 0x200u : 0x100u) ^ (noise << 8), y->am);
    }
    if (tom->state != EG_OFF) {
        out += op_out(tom, tom->phase >> INDEX_SHIFT, y->am);
    }
    if (cym->state != EG_OFF) {
        out += op_out(cym, ring ? 0x300u : 0x100u, y->am);
    }
    return out * 2;
}

/* The tremolo at sample `count`: a triangle 0-13 (0.375 dB). */
static uint8_t tremolo(uint32_t count)
{
    unsigned step = (count >> AM_SHIFT) % AM_STEPS;
    return (uint8_t)((step < AM_STEPS / 2u ? step : AM_STEPS - 1u - step) >> 3);
}

/* A sample: the envelopes and phases a step on, the channels' outputs summed. */
static int32_t make_sample(Ym2413 *y)
{
    uint32_t count = y->count++;
    unsigned i, c, channels = rhythm_on(y) ? RHYTHM_FROM : YM2413_CHANNELS, pm_step;
    int32_t out = 0;
    if ((count & ((1u << AM_SHIFT) - 1u)) == 0) {
        y->am = tremolo(count);
    }
    pm_step = (count >> PM_SHIFT) & 7u;
    if (y->noise & 1u) {
        y->noise ^= NOISE_TAPS;
    }
    y->noise >>= 1;
    for (i = 0; i < YM2413_SLOTS; i++) {
        Ym2413Slot *s = &y->slot[i];
        uint32_t step = s->step;
        if (s->state != EG_OFF) {
            eg_step(s, count);
        }
        if (s->pm) {
            int pm = PM[s->fnum >> 6][pm_step];
            step = ((((uint32_t)((int)s->fnum * 2 + pm)) * s->mul2) << s->block) >> 2;
        }
        s->phase = (s->phase + step) & PHASE_MASK;
    }
    for (c = 0; c < channels; c++) {
        out += channel_out(y, c);
    }
    return channels < YM2413_CHANNELS ? out + rhythm_out(y) : out;
}

/* No slot sounds. */
static bool quiet(const Ym2413 *y)
{
    unsigned i;
    for (i = 0; i < YM2413_SLOTS; i++) {
        if (y->slot[i].state != EG_OFF) {
            return false;
        }
    }
    return true;
}

/* ---- Output --------------------------------------------------------------------- */

static void emit_frame(Ym2413 *y)
{
    int32_t *mix = emu_sound_at(y->sound, y->frame);
    int32_t level = y->summed != 0 && !y->muted ? (int32_t)(y->sum / (int64_t)y->summed) : 0;
    int32_t out = emu_high_pass(&y->filter, level);   /* a channel 4084 at most */
    mix[0] += out;
    mix[1] += out;
    y->sum = 0;
    y->summed = 0;
    y->frame++;
}

/* The chip up to master time `to`, mixing every frame done. */
static void advance(Ym2413 *y, EmuTime to)
{
    EmuSound *sound = y->sound;
    uint64_t target = emu_clock_ticks(&y->samples, to);
    if (!emu_sound_on(sound)) {
        if (target > y->sample) {
            y->count += (uint32_t)(target - y->sample);
            y->sample = target;
        }
        y->frame = emu_clock_ticks(&sound->clock, to);
        y->sum = 0;
        y->summed = 0;
        return;
    }
    if (y->frame < sound->base) {
        y->frame = sound->base;
        y->sum = 0;
        y->summed = 0;
    }
    while (y->sample < target) {
        uint64_t frame_end = emu_clock_ticks(&y->samples,
                                             emu_clock_time(&sound->clock, y->frame + 1));
        uint64_t until = target < frame_end ? target : frame_end;
        if (until > y->sample) {
            uint32_t n = (uint32_t)(until - y->sample);
            if (quiet(y) && emu_high_pass_at_rest(&y->filter, 0)) {
                y->count += n;                   /* silence */
            } else {
                uint32_t k;
                for (k = 0; k < n; k++) {
                    y->sum += make_sample(y);
                }
            }
            y->summed += n;
            y->sample = until;
        }
        if (y->sample >= frame_end) {
            emit_frame(y);
        }
    }
}

static void update(void *user, uint64_t frame)
{
    Ym2413 *y = (Ym2413 *)user;
    advance(y, emu_clock_time(&y->sound->clock, frame));
}

void ym2413_init(Ym2413 *y, EmuSound *sound, uint32_t clock_hz, uint64_t master_hz)
{
    memset(y, 0, sizeof *y);
    y->sound = sound;
    emu_clock_init(&y->samples, clock_hz, 72, master_hz);
    emu_sound_add_source(sound, update, y);
    ym2413_reset(y, 0);
}

void ym2413_reset(Ym2413 *y, EmuTime now)
{
    unsigned i;
    advance(y, now);
    memset(y->reg, 0, sizeof y->reg);
    y->address = 0;
    y->noise = 1;
    for (i = 0; i < YM2413_SLOTS; i++) {
        Ym2413Slot *s = &y->slot[i];
        memset(s, 0, sizeof *s);
        s->eg = EG_MAX;
        s->state = EG_OFF;
    }
    for (i = 0; i < YM2413_CHANNELS; i++) {
        update_channel(y, i);
    }
}

void ym2413_set_muted(Ym2413 *y, EmuTime when, bool muted)
{
    advance(y, when);
    y->muted = muted;
}

void ym2413_write(Ym2413 *y, EmuTime when, unsigned port, uint8_t value)
{
    unsigned r = y->address, c;
    if ((port & 1u) == 0) {
        y->address = value;
        return;
    }
    if (r >= YM2413_REGS) {
        return;
    }
    advance(y, when);
    y->reg[r] = value;
    if (r < PATCH_SIZE || r == REG_RHYTHM) {
        for (c = 0; c < YM2413_CHANNELS; c++) {
            update_channel(y, c);
        }
        update_keys(y);
    } else if (r >= REG_FNUM && (r & 0x0Fu) < YM2413_CHANNELS) {
        update_channel(y, r & 0x0Fu);
        if ((r & 0xF0u) == REG_KEY) {
            update_keys(y);
        }
    }
}
