/*
 * emu/nes/nes_apu.c - The APU (see nes_apu.h).
 *
 * Sources: NESdev's APU pages (the registers, the tables, the mixer), blargg's APU notes
 * and tests (the frame counter's timing, the jitter, the length counter's races), Mesen's
 * APU (the order of things within a cycle).
 */
#include "emu/nes/nes_apu.h"

#include "core/assert.h"

#include <string.h>

#define NEVER      NES_APU_NEVER
#define MIX_SCALE  28000.0       /* the mix's full level, of the sound's 32767 */
#define QUARTER    1u
#define HALF       2u            /* a half frame clocks the quarter frame's too */
#define MIX_STEPS  NES_APU_MIX_STEPS
#define TRIANGLE_MEAN 45u        /* 3 x 7.5 in half steps: the mean of the triangle's levels */

/* step, noise[16], dmc[16] */
const NesApuRates nes_apu_ntsc = {
    { { 7457, 14913, 22371, 29828, 29829, 29830 }, { 7457, 14913, 22371, 29829, 37281, 37282 } },
    { 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 },
    { 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 },
};
const NesApuRates nes_apu_pal = {
    { { 8313, 16627, 24939, 33252, 33253, 33254 }, { 8313, 16627, 24939, 33253, 41565, 41566 } },
    { 4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778 },
    { 398, 354, 316, 298, 276, 236, 210, 198, 176, 148, 132, 118, 98, 78, 66, 50 },
};

/* What each step clocks (the same in both modes). */
static const uint8_t STEP_CLOCKS[6] = { QUARTER, HALF, QUARTER, 0, HALF, 0 };

const uint8_t nes_apu_lengths[32] = {
    10, 254, 20, 2,  40, 4,  80, 6,  160, 8,  60, 10, 14, 12, 26, 14,
    12, 16,  24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30,
};

const uint8_t nes_apu_duty[4] = { 0x02, 0x06, 0x1E, 0xF9 };

CORE_FORCE_INLINE uint8_t triangle_level(unsigned step)
{
    return (uint8_t)((step ^ (0u - (step >> 4 ^ 1u))) & 15u);   /* 15 to 0, 0 to 15 */
}

/* ---- The units the frame counter clocks ----------------------------------------- */

#define envelope_volume nes_apu_envelope_volume
#define clock_envelope  nes_apu_clock_envelope

void nes_apu_clock_envelope(NesEnvelope *e, bool loop)
{
    if (e->start) {
        e->start = false;
        e->decay = 15;
        e->divider = e->volume;
    } else if (e->divider > 0) {
        e->divider--;
    } else {
        e->divider = e->volume;
        if (e->decay > 0) {
            e->decay--;
        } else if (loop) {
            e->decay = 15;
        }
    }
}

static void clock_length(NesLength *l)
{
    if (l->counter > 0 && !l->halt) {
        l->counter--;
    }
}

/* A load or halt written, after the clocks of its cycle: the load ignored if a clock
 * changed the counter meanwhile. */
static void settle_length(NesLength *l)
{
    if (l->reload != 0) {
        if (l->counter == l->before) {
            l->counter = l->reload;
        }
        l->reload = 0;
    }
    l->halt = l->halt_next;
}

static void load_length(NesApu *a, NesLength *l, uint64_t cycle, uint8_t value)
{
    if (l->enabled) {
        l->reload = nes_apu_lengths[value >> 3];
        l->before = l->counter;
        a->reload_at = cycle;
    }
}

static void set_halt(NesApu *a, NesLength *l, uint64_t cycle, bool halt)
{
    l->halt_next = halt;
    a->reload_at = cycle;
}

/* The sweep's target: the period moved by its shift (pulse 1 negates by one more). */
static int sweep_target(const NesPulse *p, unsigned which)
{
    int change = p->period >> p->sweep_shift;
    return p->sweep_negate ? p->period - change - (which == 0 ? 1 : 0) : p->period + change;
}

static bool pulse_muted(const NesPulse *p, unsigned which)
{
    return p->period < 8u || sweep_target(p, which) > 0x7FF;
}

static void clock_sweep(NesPulse *p, unsigned which)
{
    if (p->sweep_divider > 0) {
        p->sweep_divider--;
    }
    if (p->sweep_divider == 0) {
        if (p->sweep_on && p->sweep_shift > 0 && !pulse_muted(p, which)) {
            p->period = (uint16_t)sweep_target(p, which);
        }
        p->sweep_divider = (uint8_t)(p->sweep_period + 1u);
    }
    if (p->sweep_reload) {
        p->sweep_divider = (uint8_t)(p->sweep_period + 1u);
        p->sweep_reload = false;
    }
}

static void clock_frame(NesApu *a, unsigned what, uint64_t cycle)
{
    NesTriangle *t = &a->triangle;
    unsigned i;
    if (cycle < a->last_clock + 2u && a->last_clock != NEVER) {
        return;   /* a step's and a 4017h write's clocks within 2 cycles are one */
    }
    a->last_clock = cycle;
    for (i = 0; i < 2; i++) {
        clock_envelope(&a->pulse[i].envelope, a->pulse[i].length.halt);
    }
    clock_envelope(&a->noise.envelope, a->noise.length.halt);
    if (t->linear_reload) {
        t->linear = t->linear_load;
    } else if (t->linear > 0) {
        t->linear--;
    }
    if (!t->linear_control) {
        t->linear_reload = false;
    }
    if (what != HALF) {
        return;
    }
    for (i = 0; i < 2; i++) {
        clock_length(&a->pulse[i].length);
        clock_sweep(&a->pulse[i], i);
    }
    clock_length(&t->length);
    clock_length(&a->noise.length);
}

/* ---- The channels' outputs ---------------------------------------------------------- */

CORE_FORCE_INLINE uint8_t pulse_out(const NesPulse *p)
{
    return (uint8_t)(((nes_apu_duty[p->duty] >> p->step) & 1u) * p->volume);
}

CORE_FORCE_INLINE uint8_t noise_out(const NesNoise *n)
{
    return (uint8_t)(n->volume & ((n->shift & 1u) - 1u));   /* no branch: the bit is random */
}

/* The triangle's, noise's and DMC's sum (3t + 2n + d) in half steps: the triangle's mean
 * above about 55 kHz is 7.5. */
CORE_FORCE_INLINE uint32_t tnd_halves(const NesApu *a)
{
    return a->triangle.mix + 4u * a->noise.out + 2u * a->dmc.level;
}

CORE_FORCE_INLINE void update_level(NesApu *a)
{
    a->level = a->pulse_mix[(a->pulse[0].out + a->pulse[1].out) * MIX_STEPS] +
               a->tnd_mix[tnd_halves(a) * (MIX_STEPS / 2u)] + a->chip_out;
}

/* ---- A cartridge's sound chip --------------------------------------------------- */

CORE_FORCE_INLINE int32_t chip_level(const NesApu *a)
{
    return a->chip != NULL ? a->chip->level(a->chip_user) : 0;
}

/* Its next step's cycle. */
static uint64_t chip_next(const NesApu *a)
{
    uint64_t cycles = a->chip != NULL ? a->chip->next(a->chip_user) : NEVER;
    return cycles == NEVER ? NEVER : a->cycle + cycles;
}

/* A frame's mean of its level through its low-pass (exactly the mean once it settles). */
static int32_t chip_filtered(NesApu *a, int32_t mean)
{
    int32_t step;
    if (a->chip == NULL || a->chip->lowpass == 0) {
        return mean;
    }
    step = (int32_t)(((int64_t)(mean - a->chip_out) * a->chip->lowpass) >> 16);
    a->chip_out = step != 0 ? a->chip_out + step : mean;
    return a->chip_out;
}

/* Each channel's output and whether its timer runs, after something changed at `cycle`. A
 * channel whose output cannot change is not run (its phase is the chip's to choose; its
 * volume 0 meanwhile); the triangle above about 55 kHz (a period below 2) is its mean, 7.5,
 * its steps unheard. Each one's steps' distance. */
static void refresh(NesApu *a, uint64_t cycle)
{
    NesTriangle *t = &a->triangle;
    NesNoise *n = &a->noise;
    unsigned i, volume;
    for (i = 0; i < 2; i++) {
        NesPulse *p = &a->pulse[i];
        volume = envelope_volume(&p->envelope);
        p->every = 2u * (p->period + 1u);
        if (a->rendering && p->length.counter > 0 && !pulse_muted(p, i) && volume > 0) {
            p->volume = (uint8_t)volume;
            p->out = pulse_out(p);
            if (p->next == NEVER) {
                p->next = cycle + p->every;
            }
        } else {
            p->volume = 0;
            p->out = 0;
            p->next = NEVER;
        }
    }
    t->every = t->period + 1u;
    t->out = triangle_level(t->step);
    t->mix = (uint8_t)(6u * t->out);
    if (a->rendering && t->length.counter > 0 && t->linear > 0 && t->period >= 2u) {
        if (t->next == NEVER) {
            t->next = cycle + t->every;
        }
    } else {
        t->next = NEVER;
        if (a->rendering && t->length.counter > 0 && t->linear > 0) {
            t->mix = TRIANGLE_MEAN;
        }
    }
    volume = envelope_volume(&n->envelope);
    n->every = a->rates->noise[n->period];
    if (a->rendering && n->length.counter > 0 && volume > 0) {
        n->volume = (uint8_t)volume;
        n->out = noise_out(n);
        if (n->next == NEVER) {
            n->next = cycle + n->every;
        }
    } else {
        n->volume = 0;
        n->out = 0;
        n->next = NEVER;
    }
    update_level(a);
}

/* ---- The DMC ---------------------------------------------------------------------- */

/* A 4015h stop taking effect: no bytes left, no DMA asked for. */
static void dmc_stop(NesDmc *d)
{
    d->remaining = 0;
    d->request = NEVER;
    d->start_at = NEVER;
    d->stop_at = NEVER;
}

static void dmc_restart(NesDmc *d)
{
    d->address = d->start;
    d->remaining = d->length;
}

/* An output cycle: the level moved by the shift register's bit, the next byte taken from
 * the buffer when the bits run out (and the next asked for by DMA). */
CORE_FORCE_INLINE void dmc_step(NesApu *a)
{
    NesDmc *d = &a->dmc;
    if (!d->silent) {
        if (d->shift & 1u) {
            d->level = (uint8_t)(d->level + (d->level <= 125u ? 2u : 0u));
        } else {
            d->level = (uint8_t)(d->level - (d->level >= 2u ? 2u : 0u));
        }
    }
    d->shift >>= 1;
    if (--d->bits == 0) {
        d->bits = 8;
        d->silent = !d->full;
        if (d->full) {
            d->shift = d->buffer;
            d->full = false;
            if (d->remaining > 0) {   /* not before a 4015h start's delay ends */
                uint64_t at = d->next + 1u;   /* RDY the cycle after the reload */
                d->request = d->start_at != NEVER ? CORE_MAX(at, d->start_at) : at;
            }
        }
        d->parked = d->silent && !d->full && d->remaining == 0;
    }
    d->next += a->rates->dmc[d->rate];
}

/* The DMC's next output cycle that matters (NEVER while parked). */
CORE_FORCE_INLINE uint64_t dmc_next(const NesDmc *d)
{
    return d->parked ? NEVER : d->next;
}

/* A parked DMC's timer and bit counter brought to `to`: its outputs before computed at
 * once (silent, they change nothing else). */
static void dmc_catch_up(NesApu *a, uint64_t to)
{
    NesDmc *d = &a->dmc;
    if (d->parked && d->next < to) {
        uint32_t rate = a->rates->dmc[d->rate];
        uint64_t k = (to - d->next + rate - 1u) / rate;
        d->next += k * rate;
        d->bits = (uint8_t)((d->bits + 7u - (unsigned)(k & 7u)) % 8u + 1u);
        d->shift = 0;
    }
}

/* ---- Running --------------------------------------------------------------------- */

static uint64_t step_cycle(const NesApu *a)
{
    return a->seq_start + a->rates->step[a->five][a->index];
}

static uint64_t next_event(const NesApu *a)
{
    uint64_t e = step_cycle(a);
    e = CORE_MIN(e, a->apply_at);
    e = CORE_MIN(e, a->frame_clear);
    e = CORE_MIN(e, a->dmc.stop_at - 1u);   /* before its cycle's accesses */
    return CORE_MIN(e, a->reload_at);
}

/* The frame counter's step at `cycle`. */
static void frame_step(NesApu *a, uint64_t cycle)
{
    if (!a->five && a->index >= 3u) {   /* inhibited: set for two cycles, /IRQ not pulled */
        if (a->inhibit && a->index == 5u) {
            a->frame_irq = NEVER;
            a->frame_clear = NEVER;
        } else if (a->frame_irq == NEVER) {
            a->frame_irq = cycle;
        }
    }
    if (STEP_CLOCKS[a->index] != 0) {
        clock_frame(a, STEP_CLOCKS[a->index], cycle);
    }
    if (++a->index == 6u) {
        a->index = 0;
        a->seq_start = cycle;
    }
}

/* A 4017h write taking effect: the new mode's sequence from now (five steps: a half frame
 * at once). */
static void frame_apply(NesApu *a, uint64_t cycle)
{
    a->five = (a->written & 0x80u) != 0;
    a->index = 0;
    a->seq_start = cycle;
    a->apply_at = NEVER;
    if (a->five) {
        clock_frame(a, HALF, cycle);
    }
}

/* Where the output frame a->frame ends: its first CPU cycle after (the sound's clock's
 * frames end at master times ceil(f * den / num); a CPU cycle is cpu_div of those), kept as
 * a quotient and its remainder so that the next frames' come by additions. */
static void frame_start(NesApu *a)
{
    const EmuClock *clock = &a->sound->clock;
    uint64_t f = a->frame + 1u;
    a->frame_end = emu_clock_time(clock, f) / a->cpu_div;
    a->end_rem = f * clock->den + clock->num - 1u - a->frame_end * a->end_div;   /* mod 2^64 */
}

/* ---- The sound ------------------------------------------------------------------- */

/* A pass renders up to CHUNK output frames. A channel's step changes its group's output
 * (the pulses', or the triangle's, noise's and DMC's, 3t + 2n + d) by a delta: its part in
 * its frame (the cycles after it there) goes to `diff`, the rest to `slope`, the change of
 * the output from the next frame on. Then each frame's sum is the output at its start times
 * its cycles plus its diff: a step costs the same whatever the channels and the frames, with
 * no branch that depends on which channel steps when. A step's frame: the block of 32
 * cycles it is in says the frame the block starts in (a frame is longer than a block), the
 * next one if the step is past that frame's end. */
#define CHUNK       128u
#define BLOCK_SHIFT 5u
#define PULSES      0u
#define TND         1u
#define CHIP        2u           /* a cartridge's sound chip, in the mix's units */
#define GROUPS      3u

typedef struct NesApuPass {
    uint32_t ends[CHUNK];        /* each frame's end from the pass's start (the last: the pass's) */
    uint8_t  first[(CHUNK * NES_APU_SPAN >> BLOCK_SHIFT) + 2u];   /* by block: its frame */
    int32_t  diff[GROUPS][CHUNK];
    int32_t  slope[GROUPS][CHUNK + 1u];
    uint64_t end, rem;           /* the frame after the complete ones: its end */
} Pass;

CORE_FORCE_INLINE void record(Pass *s, unsigned group, uint32_t at, int32_t delta)
{
    unsigned j = s->first[at >> BLOCK_SHIFT];
    j += at >= s->ends[j];
    s->diff[group][j] += delta * (int32_t)(s->ends[j] - at);
    s->slope[group][j + 1u] += delta;
}

/* Each channel's steps before `stop` (cycles from `start`), recorded. */
static void pulse_steps(Pass *s, NesPulse *p, uint64_t start, uint64_t stop)
{
    while (p->next < stop) {
        unsigned old = p->out;
        p->step = (uint8_t)((p->step + 7u) & 7u);
        p->out = pulse_out(p);
        record(s, PULSES, (uint32_t)(p->next - start), (int32_t)p->out - (int32_t)old);
        p->next += p->every;
    }
}

static void triangle_steps(Pass *s, NesTriangle *t, uint64_t start, uint64_t stop)
{
    while (t->next < stop) {
        unsigned old = t->mix;
        t->step = (uint8_t)((t->step + 1u) & 31u);
        t->out = triangle_level(t->step);
        t->mix = (uint8_t)(6u * t->out);
        record(s, TND, (uint32_t)(t->next - start), (int32_t)t->mix - (int32_t)old);
        t->next += t->every;
    }
}

static void noise_steps(Pass *s, NesNoise *n, uint64_t start, uint64_t stop)
{
    while (n->next < stop) {
        unsigned old = n->out;
        unsigned bit = (n->shift ^ (n->shift >> n->tap)) & 1u;
        n->shift = (uint16_t)(n->shift >> 1 | bit << 14);
        n->out = noise_out(n);
        record(s, TND, (uint32_t)(n->next - start), 4 * ((int32_t)n->out - (int32_t)old));
        n->next += n->every;
    }
}

static void dmc_steps(Pass *s, NesApu *a, uint64_t start, uint64_t stop)
{
    NesDmc *d = &a->dmc;
    while (dmc_next(d) < stop) {
        unsigned old = d->level;
        uint32_t at = (uint32_t)(d->next - start);
        dmc_step(a);
        record(s, TND, at, 2 * ((int32_t)d->level - (int32_t)old));
    }
}

/* A mean, in 1/16 steps (the mixer's tables' index), of a sum over the cycles whose
 * reciprocal (2^32 / cycles) is given: a sum of steps (`shift` MEAN_STEPS) or of half steps
 * (MEAN_HALVES). */
#define MEAN_STEPS  28u
#define MEAN_HALVES 29u
#define MEAN_UNITS  32u

CORE_FORCE_INLINE uint32_t mean_of(uint64_t sum, uint64_t reciprocal, unsigned shift)
{
    return (uint32_t)((sum * reciprocal + ((uint64_t)1 << (shift - 1u))) >> shift);
}

/* The sound off: only the DMC's output unit runs (the CPU sees its DMA). */
static void render_off(NesApu *a, uint64_t to)
{
    NesDmc *d = &a->dmc;
    if (a->rendering) {
        a->rendering = false;
        refresh(a, a->cycle);
    }
    while (dmc_next(d) < to) {
        dmc_step(a);
    }
    if (a->chip != NULL && to > a->cycle) {
        a->chip->steps(a->chip_user, NULL, a->cycle, to);
    }
    a->frame = emu_clock_ticks(&a->sound->clock, to * a->cpu_div);
}

/* The frames' ends up to `to` (CHUNK at most) into the pass, from a->cycle: how many; the
 * last is not complete (its end not reached) when `*complete` is fewer. The blocks that
 * start in each frame: one or two (a frame is longer than a block), both written, the
 * second rewritten by the next frame if it is its. */
static unsigned plan_pass(NesApu *a, Pass *s, uint64_t to, unsigned *complete)
{
    uint64_t start = a->cycle, end = a->frame_end, rem = a->end_rem;
    uint32_t block = 0;
    unsigned n = 0, done = 0, group;
    while (n < CHUNK) {
        bool last = end >= to;
        uint32_t at = (uint32_t)(CORE_MIN(end, to) - start);
        s->first[block] = (uint8_t)n;
        s->first[block + 1u] = (uint8_t)n;
        block = (at + (1u << BLOCK_SHIFT) - 1u) >> BLOCK_SHIFT;
        s->ends[n++] = at;
        if (end > to) {
            break;
        }
        done++;
        end += a->end_step;
        rem += a->end_step_rem;
        if (rem >= a->end_div) {
            rem -= a->end_div;
            end++;
        }
        if (last) {
            break;
        }
    }
    s->end = end;
    s->rem = rem;
    for (group = 0; group < GROUPS; group++) {
        memset(s->diff[group], 0, n * sizeof(int32_t));
        memset(s->slope[group], 0, (n + 1u) * sizeof(int32_t));
    }
    *complete = done;
    return n;
}

/* One pass: the channels' steps, then each frame's mean mixed, filtered, into the mix. */
static void render_pass(NesApu *a, Pass *s, uint64_t to)
{
    uint64_t start = a->cycle, stop, sums[GROUPS], begin;
    int32_t now[GROUPS], level, *mix;
    uint32_t from;
    EmuHighPass filter;
    unsigned complete, n = plan_pass(a, s, to, &complete), k;
    stop = start + s->ends[n - 1u];
    now[PULSES] = a->pulse[0].out + a->pulse[1].out;
    now[TND] = (int32_t)tnd_halves(a);
    now[CHIP] = chip_level(a);
    pulse_steps(s, &a->pulse[0], start, stop);
    pulse_steps(s, &a->pulse[1], start, stop);
    triangle_steps(s, &a->triangle, start, stop);
    noise_steps(s, &a->noise, start, stop);
    dmc_steps(s, a, start, stop);
    if (a->chip != NULL) {
        a->chip->steps(a->chip_user, s, start, stop);
    }
    mix = emu_sound_at(a->sound, a->frame + complete) - complete * 2u;
    sums[PULSES] = a->sum_pulse;
    sums[TND] = a->sum_tnd;
    sums[CHIP] = a->sum_chip;
    level = a->level;
    filter = a->filter;
    begin = a->begin;
    for (k = 0, from = 0; k < n; from = s->ends[k], k++) {
        uint32_t cycles = s->ends[k] - from;
        unsigned g;
        for (g = 0; g < GROUPS; g++) {
            now[g] += s->slope[g][k];
            sums[g] += (uint64_t)((int64_t)now[g] * cycles + s->diff[g][k]);
        }
        if (k < complete) {
            uint64_t end = start + s->ends[k], reciprocal = a->reciprocal[end - begin];
            int32_t out;
            if (reciprocal != 0) {   /* else a frame of no cycle: the last level again */
                level = a->pulse_mix[mean_of(sums[PULSES], reciprocal, MEAN_STEPS)] +
                        a->tnd_mix[mean_of(sums[TND], reciprocal, MEAN_HALVES)] +
                        chip_filtered(a, (int32_t)mean_of(sums[CHIP], reciprocal, MEAN_UNITS));
            }
            out = emu_high_pass(&filter, level);
            mix[0] += out;
            mix[1] += out;
            mix += 2;
            sums[PULSES] = 0;
            sums[TND] = 0;
            sums[CHIP] = 0;
            begin = end;
        }
    }
    a->level = level;
    a->filter = filter;
    a->begin = begin;
    a->sum_pulse = sums[PULSES];
    a->sum_tnd = sums[TND];
    a->sum_chip = sums[CHIP];
    a->frame += complete;
    a->cycle = stop;
    a->frame_end = s->end;
    a->end_rem = s->rem;
}

/* The channels' next step, any. */
CORE_FORCE_INLINE uint64_t next_step(const NesApu *a)
{
    uint64_t at = CORE_MIN(a->pulse[0].next, a->pulse[1].next);
    at = CORE_MIN(at, a->triangle.next);
    at = CORE_MIN(at, a->noise.next);
    at = CORE_MIN(at, chip_next(a));
    return CORE_MIN(at, dmc_next(&a->dmc));
}

/* To `to` with no channel stepping: the frame begun ends with the outputs as they are, the
 * next ones are that level (nothing to write once the filter is at rest). */
static void render_quiet(NesApu *a, uint64_t to)
{
    uint32_t pulses = (uint32_t)(a->pulse[0].out + a->pulse[1].out);
    uint32_t tnd = tnd_halves(a);
    int32_t chip = chip_level(a);
    int32_t level = a->pulse_mix[pulses * MIX_STEPS] + a->tnd_mix[tnd * (MIX_STEPS / 2u)];
    uint64_t end = a->frame_end, rem = a->end_rem, begin = a->begin, from = a->cycle;
    while (end <= to) {
        uint64_t reciprocal = a->reciprocal[end - begin];
        int32_t mean = level, chip_mean = chip, out;
        if (begin != from && reciprocal != 0) {   /* the frame begun before: its mean */
            mean = a->pulse_mix[mean_of(a->sum_pulse + pulses * (end - from), reciprocal,
                                        MEAN_STEPS)] +
                   a->tnd_mix[mean_of(a->sum_tnd + tnd * (end - from), reciprocal, MEAN_HALVES)];
            chip_mean = (int32_t)mean_of(a->sum_chip + (uint64_t)chip * (end - from),
                                         reciprocal, MEAN_UNITS);
        }
        mean += chip_filtered(a, chip_mean);
        if (!emu_high_pass_at_rest(&a->filter, mean)) {
            int32_t *mix = emu_sound_at(a->sound, a->frame);
            out = emu_high_pass(&a->filter, mean);
            mix[0] += out;
            mix[1] += out;
        }
        a->frame++;
        a->sum_pulse = 0;
        a->sum_tnd = 0;
        a->sum_chip = 0;
        begin = from = end;
        end += a->end_step;
        rem += a->end_step_rem;
        if (rem >= a->end_div) {
            rem -= a->end_div;
            end++;
        }
    }
    a->sum_pulse += pulses * (to - from);
    a->sum_tnd += tnd * (to - from);
    a->sum_chip += (uint64_t)chip * (to - from);
    a->level = level + a->chip_out;
    a->begin = begin;
    a->frame_end = end;
    a->end_rem = rem;
    a->cycle = to;
}

/* The channels' sound from a->cycle to `to`, no control event between, in passes. Each
 * output frame mixes the channels' means over its cycles (the mixer's curves at the means,
 * not the curves' mean: the same but for a few hundredths of a step's change where channels
 * step within the frame, above hearing). */
static void render(NesApu *a, uint64_t to)
{
    EmuSound *sound = a->sound;
    Pass pass;
    if (!emu_sound_on(sound)) {
        render_off(a, to);
        return;
    }
    if (!a->rendering || a->frame < sound->base) {
        a->rendering = true;
        refresh(a, a->cycle);
        a->frame = CORE_MAX(emu_clock_ticks(&sound->clock, a->cycle * a->cpu_div), sound->base);
        a->sum_pulse = 0;
        a->sum_tnd = 0;
        a->sum_chip = 0;
        a->chip_out = chip_level(a);
        update_level(a);
        a->begin = a->cycle;
        a->filter.last_in = a->level;   /* no click for the level the sound starts at */
        frame_start(a);
    }
    if (next_step(a) >= to) {
        render_quiet(a, to);
        return;
    }
    while (a->cycle < to) {
        render_pass(a, &pass, to);
    }
}

static void advance(NesApu *a, uint64_t to)
{
    for (;;) {
        uint64_t e = next_event(a);
        unsigned i;
        if (e >= to) {
            if (to > a->cycle) {
                render(a, to);
                a->cycle = to;   /* the sound off: render_off leaves it */
            }
            dmc_catch_up(a, to);
            return;
        }
        if (e > a->cycle) {
            render(a, e);
            a->cycle = e;
        }
        /* A cycle's order: the frame IRQ flag's clearing, the frame counter's step, a 4017h
         * write's effect, the lengths written. */
        if (a->frame_clear == e) {
            a->frame_irq = NEVER;
            a->frame_clear = NEVER;
        }
        if (a->dmc.stop_at - 1u == e) {
            dmc_stop(&a->dmc);
        }
        if (step_cycle(a) == e) {
            frame_step(a, e);
        }
        if (a->apply_at == e) {
            frame_apply(a, e);
        }
        if (a->reload_at == e) {
            for (i = 0; i < 2; i++) {
                settle_length(&a->pulse[i].length);
            }
            settle_length(&a->triangle.length);
            settle_length(&a->noise.length);
            a->reload_at = NEVER;
        }
        refresh(a, e);
    }
}

/* 4017h written `early` cycles before `cycle` (at most 2: its effect is not before). */
static void frame_written(NesApu *a, uint8_t value, uint64_t cycle, unsigned early)
{
    a->written = value;
    a->inhibit = (value & 0x40u) != 0;
    if (a->inhibit) {
        a->frame_irq = NEVER;
        a->frame_clear = NEVER;
    }
    a->apply_at = cycle + (((cycle + early) & 1u) ? 3u : 2u) - early;
}

/* ---- Registers ------------------------------------------------------------------- */

static void write_pulse(NesApu *a, unsigned which, unsigned reg, uint8_t value, uint64_t cycle)
{
    NesPulse *p = &a->pulse[which];
    switch (reg) {
    case 0:
        p->duty = value >> 6;
        set_halt(a, &p->length, cycle, (value & 0x20u) != 0);
        p->envelope.constant = (value & 0x10u) != 0;
        p->envelope.volume = value & 0x0Fu;
        break;
    case 1:
        p->sweep_on = (value & 0x80u) != 0;
        p->sweep_period = (value >> 4) & 7u;
        p->sweep_negate = (value & 0x08u) != 0;
        p->sweep_shift = value & 7u;
        p->sweep_reload = true;
        break;
    case 2:
        p->period = (uint16_t)((p->period & 0x700u) | value);
        break;
    default:
        p->period = (uint16_t)((p->period & 0x0FFu) | (value & 7u) << 8);
        load_length(a, &p->length, cycle, value);
        p->step = 0;
        p->envelope.start = true;
        break;
    }
}

static void write_triangle(NesApu *a, unsigned reg, uint8_t value, uint64_t cycle)
{
    NesTriangle *t = &a->triangle;
    switch (reg) {
    case 0:
        t->linear_control = (value & 0x80u) != 0;
        t->linear_load = value & 0x7Fu;
        set_halt(a, &t->length, cycle, t->linear_control);
        break;
    case 2:
        t->period = (uint16_t)((t->period & 0x700u) | value);
        break;
    case 3:
        t->period = (uint16_t)((t->period & 0x0FFu) | (value & 7u) << 8);
        load_length(a, &t->length, cycle, value);
        t->linear_reload = true;
        break;
    default:
        break;
    }
}

static void write_noise(NesApu *a, unsigned reg, uint8_t value, uint64_t cycle)
{
    NesNoise *n = &a->noise;
    switch (reg) {
    case 0:
        set_halt(a, &n->length, cycle, (value & 0x20u) != 0);
        n->envelope.constant = (value & 0x10u) != 0;
        n->envelope.volume = value & 0x0Fu;
        break;
    case 2:
        n->tap = (value & 0x80u) ? 6u : 1u;
        n->period = value & 0x0Fu;
        break;
    case 3:
        load_length(a, &n->length, cycle, value);
        n->envelope.start = true;
        break;
    default:
        break;
    }
}

static void write_dmc(NesApu *a, unsigned reg, uint8_t value)
{
    NesDmc *d = &a->dmc;
    switch (reg) {
    case 0:
        d->irq_on = (value & 0x80u) != 0;
        d->loop = (value & 0x40u) != 0;
        d->rate = value & 0x0Fu;
        if (!d->irq_on) {
            a->dmc_irq = NEVER;
        }
        break;
    case 1:
        d->level = value & 0x7Fu;
        break;
    case 2:
        d->start = (uint16_t)(0xC000u | value << 6);
        break;
    default:
        d->length = (uint16_t)(value << 4 | 1u);
        break;
    }
}

static void write_enable(NesApu *a, uint8_t value, uint64_t cycle)
{
    NesLength *lengths[4];
    NesDmc *d = &a->dmc;
    unsigned i;
    lengths[0] = &a->pulse[0].length;
    lengths[1] = &a->pulse[1].length;
    lengths[2] = &a->triangle.length;
    lengths[3] = &a->noise.length;
    for (i = 0; i < 4; i++) {
        lengths[i]->enabled = ((value >> i) & 1u) != 0;
        if (!lengths[i]->enabled) {
            lengths[i]->counter = 0;
            lengths[i]->reload = 0;
        }
    }
    a->dmc_irq = NEVER;
    if (!(value & 0x10u)) {
        if (d->stop_at == NEVER) {
            d->stop_at = cycle + ((cycle & 1u) ? 3u : 2u);   /* a put cycle's */
        }
    } else if (d->remaining == 0) {
        dmc_restart(d);
        d->start_at = cycle + ((cycle & 1u) ? 4u : 3u);   /* a get cycle's */
    }
}

void nes_apu_write(NesApu *a, uint64_t cycle, unsigned reg, uint8_t value)
{
    advance(a, cycle);
    if (reg < 8u) {
        write_pulse(a, reg >> 2, reg & 3u, value, cycle);
    } else if (reg < 0x0Cu) {
        write_triangle(a, reg & 3u, value, cycle);
    } else if (reg < 0x10u) {
        write_noise(a, reg & 3u, value, cycle);
    } else if (reg < 0x14u) {
        write_dmc(a, reg & 3u, value);
    } else if (reg == 0x15u) {
        write_enable(a, value, cycle);
    } else if (reg == 0x17u) {
        frame_written(a, value, cycle, 0);
    }
    refresh(a, cycle);
}

uint8_t nes_apu_status(const NesApu *a, uint64_t cycle, uint8_t bus)
{
    uint8_t value = (uint8_t)(bus & 0x20u);
    CORE_UNUSED(cycle);
    value |= a->pulse[0].length.counter > 0 ? 0x01u : 0u;
    value |= a->pulse[1].length.counter > 0 ? 0x02u : 0u;
    value |= a->triangle.length.counter > 0 ? 0x04u : 0u;
    value |= a->noise.length.counter > 0 ? 0x08u : 0u;
    value |= a->dmc.remaining > 0 ? 0x10u : 0u;
    value |= a->frame_irq != NEVER ? 0x40u : 0u;
    value |= a->dmc_irq != NEVER ? 0x80u : 0u;
    return value;
}

uint8_t nes_apu_read_status(NesApu *a, uint64_t cycle, uint8_t bus)
{
    uint8_t value;
    advance(a, cycle);
    value = nes_apu_status(a, cycle, bus);
    if (a->frame_irq != NEVER && a->frame_clear == NEVER) {
        a->frame_clear = cycle + (cycle & 1u);   /* as the next get cycle starts */
    }
    return value;
}

/* ---- What the CPU waits for -------------------------------------------------------- */

uint64_t nes_apu_frame_irq_held(const NesApu *a, uint64_t *until)
{
    *until = a->frame_clear;
    return a->frame_clear != NEVER && !a->inhibit ? a->frame_irq : NEVER;
}

uint64_t nes_apu_frame_irq_at(const NesApu *a)
{
    uint64_t start = a->seq_start, apply = a->apply_at, from = a->frame_clear;
    unsigned index = a->index, i;
    bool five = a->five;
    if (a->inhibit) {
        return NEVER;
    }
    if (a->frame_irq != NEVER && from == NEVER) {
        return a->frame_irq;
    }
    for (i = 0; i < 16u; i++) {
        uint64_t at = start + a->rates->step[five][index];
        if (apply < at) {
            five = (a->written & 0x80u) != 0;
            index = 0;
            start = apply;
            apply = NEVER;
            continue;
        }
        if (!five && index >= 3u && (from == NEVER || at >= from)) {
            return at;
        }
        if (five && apply == NEVER) {
            return NEVER;
        }
        if (++index == 6u) {
            index = 0;
            start = at;
        }
    }
    return NEVER;
}

uint64_t nes_apu_dma_at(const NesApu *a)
{
    const NesDmc *d = &a->dmc;
    uint64_t at = d->request;
    if (at == NEVER && d->remaining == 0) {
        return NEVER;
    }
    if (at == NEVER && d->full) {   /* when the output unit takes the byte (not before a
                                     * start's delay) */
        at = d->next + (uint64_t)(d->bits - 1u) * a->rates->dmc[d->rate] + 1u;
        at = d->start_at != NEVER ? CORE_MAX(at, d->start_at) : at;
    } else if (at == NEVER) {
        at = d->start_at;
    }
    return at > d->stop_at ? NEVER : at;
}

/* A one-byte sample, not looping, whose DMA ends in the APU cycle before its bits run out:
 * the byte goes to the output unit and stays in the buffer, the sample starts again and
 * stops 3 cycles on, so the DMA it asks for ends after its halted cycle or is dropped (a
 * write cycle delays it: Mesen's implicit abort, AccuracyCoin). */
static void dmc_implicit_abort(NesDmc *d, uint64_t cycle)
{
    if (d->length == 1u && !d->loop && d->bits == 1u && d->next - cycle <= 2u) {
        d->shift = d->buffer;
        dmc_restart(d);
        d->stop_at = cycle + 3u;
    }
}

void nes_apu_dma_done(NesApu *a, uint64_t cycle, uint8_t value)
{
    NesDmc *d = &a->dmc;
    bool stops_next = d->stop_at == cycle + 1u;   /* as the next cycle starts: after this */
    if (stops_next) {
        d->stop_at = NEVER;
    }
    advance(a, cycle + 1u);   /* this cycle's output step first: it found no byte */
    d->request = NEVER;
    d->start_at = NEVER;
    if (d->remaining > 0) {
        d->buffer = value;
        d->full = true;
        d->parked = false;
        d->address = (uint16_t)(d->address == 0xFFFFu ? 0x8000u : d->address + 1u);
        if (--d->remaining == 0 && d->loop) {
            dmc_restart(d);
        } else if (d->remaining == 0 && d->irq_on) {
            a->dmc_irq = cycle;
        }
        dmc_implicit_abort(d, cycle);
    }
    if (stops_next) {
        dmc_stop(d);
    }
}

void nes_apu_sync(NesApu *a, uint64_t cycle)
{
    advance(a, cycle);
}

void nes_apu_set_sound(NesApu *a, const NesApuSound *chip, void *user)
{
    a->chip = chip;
    a->chip_user = user;
    a->chip_out = chip_level(a);
    update_level(a);
}

void nes_apu_record(NesApuPass *pass, uint32_t at, int32_t delta)
{
    record(pass, CHIP, at, delta);
}

/* The sound's source: up to the CPU cycle `frame` starts in. */
static void update(void *user, uint64_t frame)
{
    NesApu *a = (NesApu *)user;
    advance(a, emu_clock_time(&a->sound->clock, frame) / a->cpu_div);
}

/* ---- Power ------------------------------------------------------------------------ */

void nes_apu_init(NesApu *a, const NesApuRates *rates, EmuSound *sound, uint32_t cpu_div)
{
    unsigned i;
    memset(a, 0, sizeof *a);
    a->rates = rates;
    a->sound = sound;
    a->cpu_div = cpu_div;
    for (i = 1; i < CORE_ARRAY_COUNT(a->pulse_mix); i++) {   /* NESdev's curves */
        double n = (double)i / MIX_STEPS;
        a->pulse_mix[i] = (int16_t)(MIX_SCALE * 95.52 / (8128.0 / n + 100.0) + 0.5);
    }
    for (i = 1; i < CORE_ARRAY_COUNT(a->tnd_mix); i++) {
        double n = (double)i / MIX_STEPS;
        a->tnd_mix[i] = (int16_t)(MIX_SCALE * 163.67 / (24329.0 / n + 100.0) + 0.5);
    }
    for (i = 1; i < NES_APU_SPAN; i++) {
        a->reciprocal[i] = (((uint64_t)1 << 32) + i / 2u) / i;
    }
    a->end_div = sound->clock.num * cpu_div;
    a->end_step = sound->clock.den / a->end_div;
    a->end_step_rem = sound->clock.den % a->end_div;
    CORE_ASSERT(a->end_step + 1u < NES_APU_SPAN);
    CORE_ASSERT(a->end_step > (1u << BLOCK_SHIFT));   /* a frame is longer than a block */
    emu_sound_add_source(sound, update, a);
    nes_apu_power_on(a, 0, 0);
}

void nes_apu_power_on(NesApu *a, uint64_t cycle, unsigned early)
{
    unsigned i;
    memset(a->pulse, 0, sizeof a->pulse);
    memset(&a->triangle, 0, sizeof a->triangle);
    memset(&a->noise, 0, sizeof a->noise);
    memset(&a->dmc, 0, sizeof a->dmc);
    for (i = 0; i < 2; i++) {
        a->pulse[i].next = NEVER;
    }
    a->triangle.next = NEVER;
    a->noise.next = NEVER;
    a->noise.shift = 1;
    a->noise.tap = 1;
    a->dmc.start = 0xC000u;   /* 4012h and 4013h at 0 */
    a->dmc.length = 1;
    a->dmc.bits = 8;
    a->dmc.silent = true;
    a->dmc.parked = true;
    a->dmc.next = ((cycle + a->rates->dmc[0]) & ~(uint64_t)1u) - 1u;   /* reloads on gets */
    a->dmc.request = NEVER;
    a->dmc.start_at = NEVER;
    a->dmc.stop_at = NEVER;
    a->cycle = cycle;
    a->five = false;
    a->index = 0;
    a->seq_start = cycle;
    a->last_clock = NEVER;
    a->dmc_irq = NEVER;
    a->reload_at = NEVER;
    a->rendering = false;
    a->frame_irq = NEVER;
    a->frame_clear = NEVER;
    a->frame = emu_clock_ticks(&a->sound->clock, cycle * a->cpu_div);
    a->sum_pulse = 0;
    a->sum_tnd = 0;
    frame_written(a, 0, cycle, early);
    refresh(a, cycle);
}

void nes_apu_reset(NesApu *a, uint64_t cycle, unsigned early)
{
    advance(a, cycle);
    write_enable(a, 0, cycle);
    a->dmc.irq_on = false;
    a->frame_irq = NEVER;
    a->frame_clear = NEVER;
    frame_written(a, a->written & 0x80u, cycle, early);
    refresh(a, cycle);
}
