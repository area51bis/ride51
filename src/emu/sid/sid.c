/*
 * emu/sid/sid.c - The SID (see sid.h).
 */
#include "emu/sid/sid.h"

#include "core/alloc.h"

#include <math.h>
#include <string.h>

#define ACC_MASK     0xFFFFFFu
#define ACC_MSB      0x800000u
#define NOISE_CLOCK  0x080000u   /* the accumulator's bit 19 */
#define NOISE_MASK   0x7FFFFFu
#define RATE_WRAP    0x7FFFu     /* the rate counter's top: past it, 1 */
/* The shift register's bits the noise outputs (20, 18, 14, 11, 9, 5, 2, 0). */
#define NOISE_TAPS   0x144A25u

#define CTRL_GATE    0x01u
#define CTRL_SYNC    0x02u
#define CTRL_RING    0x04u
#define CTRL_TEST    0x08u
#define WAVE_TRI     0x1u        /* the control's bits 4-7 */
#define WAVE_SAW     0x2u
#define WAVE_PULSE   0x4u
#define WAVE_NOISE   0x8u

#define REG_FC_LO    0x15u
#define REG_FC_HI    0x16u
#define REG_RES_FILT 0x17u
#define REG_MODE_VOL 0x18u

#define FIR_TAPS     (2u * SID_FIR_HALF)
#define FIR_CUTOFF   20000.0     /* Hz */
#define DECIMATION   8u          /* the cascade's: three stages, a gain of 8^3 */
#define PI           3.14159265358979

enum { ATTACK, DECAY, RELEASE };

/* What tells the two chips apart beside their analog side: cycles, measured on warm chips
 * (6581R3, 8580R5; they vary with the temperature). */
typedef struct SidChip {
    uint32_t bus_ttl;            /* the bus keeps a value */
    uint32_t floating_ttl;       /* waveform 0: the output kept, then ... */
    uint32_t floating_fade;      /* ... a bit faded this often */
    uint32_t noise_reset;        /* the test bit: the shift register's first bit filled, ... */
    uint32_t noise_fade;         /* ... then the next this often */
    float    gain;               /* the output to the mix */
} SidChip;

static const SidChip CHIPS[SID_MODEL_COUNT] = {
    { 0x1D00u, 54000u, 1400u, 50000u, 15000u, 1.5f },
    { 0xA2000u, 800000u, 50000u, 986000u, 314300u, 2.5f },
};

/* The rate counter's period for each value of a rate (attack, decay, release). */
static const uint16_t RATE_PERIOD[16] = {
    9, 32, 63, 95, 149, 220, 267, 313, 392, 977, 1954, 3126, 3907, 11720, 19532, 31251
};

/* The combined waveforms' models by the control's bits 4-6 (the noise's own with the pulse
 * only); -1: a waveform alone. */
static const int8_t COMBINED[8] = { -1, -1, -1, SID_CW_TS, -1, SID_CW_PT, SID_CW_PS,
                                    SID_CW_PTS };

/* ---- Envelope ---- */

static void set_rate(SidVoice *v)
{
    unsigned rate = v->state == ATTACK ? v->ad >> 4 : v->state == DECAY ? v->ad & 0x0Fu
                                                                         : v->sr & 0x0Fu;
    v->rate_period = RATE_PERIOD[rate];
}

/* The envelope's step as the rate counter reaches its period. */
static void envelope_step(SidVoice *v)
{
    if (v->state != ATTACK && ++v->exp_counter != v->exp_period) {
        return;
    }
    v->exp_counter = 0;
    if (v->hold_zero) {
        return;
    }
    switch (v->state) {
    case ATTACK:
        v->env++;
        if (v->env == 0xFFu) {
            v->state = DECAY;
            set_rate(v);
        }
        break;
    case DECAY:
        if (v->env != (v->sr >> 4) * 0x11u) {
            v->env--;
        }
        break;
    default:
        v->env--;
        break;
    }
    switch (v->env) {                                  /* the exponential counter's period */
    case 0xFF: v->exp_period = 1;  break;
    case 0x5D: v->exp_period = 2;  break;
    case 0x36: v->exp_period = 4;  break;
    case 0x1A: v->exp_period = 8;  break;
    case 0x0E: v->exp_period = 16; break;
    case 0x06: v->exp_period = 30; break;
    case 0x00: v->exp_period = 1;  v->hold_zero = true; break;
    default: break;
    }
}

/* A cycle of the envelope: the rate counter counts 1 to 7FFFh and on from 1. */
CORE_INLINE void envelope_clock(SidVoice *v)
{
    unsigned c = v->rate_counter + 1u;
    if (c > RATE_WRAP) {
        c = 1;
    }
    if (c == v->rate_period) {
        c = 0;
        envelope_step(v);
    }
    v->rate_counter = (uint16_t)c;
}

/* ---- Noise ---- */

static void noise_output(SidVoice *v)
{
    uint32_t r = v->noise;
    v->noise_out = (uint16_t)((r >> 9 & 0x800u) | (r >> 8 & 0x400u) | (r >> 5 & 0x200u)
                              | (r >> 3 & 0x100u) | (r >> 2 & 0x080u) | (r << 1 & 0x040u)
                              | (r << 3 & 0x020u) | (r << 4 & 0x010u));
}

/* The register's output bits as `out` has them (the others 0): what a combined waveform
 * writes back into the noise. */
static uint32_t written_back(unsigned out)
{
    return (out << 9 & 0x100000u) | (out << 8 & 0x040000u) | (out << 5 & 0x004000u)
           | (out << 3 & 0x000800u) | (out << 2 & 0x000200u) | (out >> 1 & 0x000020u)
           | (out >> 3 & 0x000004u) | (out >> 4 & 0x000001u);
}

/* Whether the shift's second phase takes the waveform's output into the register, the
 * waveforms before and after (bits 4-7) (measured on real chips). */
static bool writes_back(const Sid *sid, unsigned before, unsigned after)
{
    if (before <= 8u || after < 8u || before == 0xCu || after == 0xCu) {
        return false;
    }
    if (after == 8u) {
        return before == 0xFu;
    }
    return !(sid->model == SID_6581 && (((before & 3u) == 1u && (after & 3u) == 2u)
                                        || ((before & 3u) == 2u && (after & 3u) == 1u)));
}

/* The shift's second phase: the latch (written back into, maybe) shifted, bit 0 bit 22 XOR
 * bit 17 (a 1 in for bit 22 while testing or reset). */
static void shift_phase2(const Sid *sid, SidVoice *v, unsigned before, unsigned after)
{
    uint32_t l;
    if (writes_back(sid, before, after)) {
        v->latch = (v->noise & ~NOISE_TAPS) | written_back(v->out);
    }
    l = v->latch;
    v->noise = ((l << 1) | ((((v->test_or_reset ? 1u : 0u) | l >> 22) ^ (l >> 17)) & 1u))
               & NOISE_MASK;
    noise_output(v);
}

/* ---- Oscillators ---- */

/* A cycle of voice `v`'s accumulator and shift register. */
static void oscillator_clock(const Sid *sid, SidVoice *v)
{
    if ((v->control & CTRL_TEST) != 0) {
        if (v->noise_reset != 0 && --v->noise_reset == 0) {       /* a bit filled */
            v->noise = (v->noise | v->noise << 1 | 1u) & NOISE_MASK;
            if (v->noise != NOISE_MASK) {
                v->noise_reset = CHIPS[sid->model].noise_fade;
            }
            v->latch = v->noise;
            noise_output(v);
        }
        v->test_or_reset = true;
        v->pulse = 0xFFFu;
        v->msb_rising = false;
    } else {
        uint32_t old = v->acc, rose;
        v->acc = (old + v->freq) & ACC_MASK;
        rose = ~old & v->acc;
        v->msb_rising = (rose & ACC_MSB) != 0;
        if ((rose & NOISE_CLOCK) != 0) {
            v->pipeline = 2;
        } else if (v->pipeline == 2u) {                            /* the first phase */
            v->pipeline = 1;
            v->test_or_reset = false;
            v->latch = v->noise;
        } else if (v->pipeline == 1u) {                            /* the second */
            unsigned wave = v->control >> 4;
            v->pipeline = 0;
            shift_phase2(sid, v, wave, wave);
        }
    }
}

/* Voice n's output this cycle: its waveforms, pulled down when combined; the floating output
 * fading when none; the pulse for the next cycle. */
static void oscillator_output(Sid *sid, unsigned n)
{
    SidVoice *v = &sid->voice[n];
    const SidVoice *source = &sid->voice[(n + 2u) % SID_VOICES];
    unsigned wave = v->control >> 4;
    if (wave != 0) {
        uint32_t ring = (v->control & CTRL_RING) != 0 && (wave & WAVE_SAW) == 0 ? ACC_MSB : 0;
        unsigned ix = ((v->acc ^ (~source->acc & ring)) >> 12) & 0xFFFu, base, masks;
        int cw = COMBINED[wave & 7u];
        if ((wave & 7u) == WAVE_PULSE && (wave & WAVE_NOISE) != 0) {
            cw = SID_CW_NP;
        }
        switch (wave & 3u) {
        case 0: base = 0xFFFu; break;
        case WAVE_TRI: base = ((ix & 0x800u) != 0 ? ix ^ 0xFFFu : ix) << 1 & 0xFFFu; break;
        case WAVE_SAW: base = ix; break;
        default: base = ix & (ix << 1); break;            /* triangle and sawtooth */
        }
        masks = ((wave & WAVE_PULSE) != 0 ? v->pulse : 0xFFFu)
                & ((wave & WAVE_NOISE) != 0 ? v->noise_out : 0xFFFu);
        v->out = (uint16_t)(base & masks);
        if (cw >= 0) {
            v->out = sid->analog->combined[cw][v->out];
        }
        if (sid->model == SID_8580 && (wave & 3u) != 0) {         /* OSC3 a cycle late */
            unsigned late = v->tri_saw & masks;
            v->osc3 = cw >= 0 ? sid->analog->combined[cw][late] : (uint16_t)late;
            v->tri_saw = (uint16_t)base;
        } else {
            v->osc3 = v->out;
        }
        if (sid->model == SID_6581 && (wave & WAVE_SAW) != 0 && (v->out & 0x800u) == 0) {
            v->msb_rising = false;                                /* bit 23 held down */
            v->acc &= ACC_MASK >> 1;
        }
        if (wave > WAVE_NOISE) {                                  /* written back at once */
            if (v->pipeline != 1u && (v->control & CTRL_TEST) == 0) {
                v->noise &= ~NOISE_TAPS | written_back(v->out);
                v->noise_out &= v->out;
            } else {
                v->noise_out = v->out;
            }
        }
    } else if (v->floating != 0 && --v->floating == 0) {          /* a bit faded */
        v->out &= (uint16_t)(v->out >> 1);
        v->osc3 = v->out;
        if (v->out != 0) {
            v->floating = CHIPS[sid->model].floating_fade;
        }
    }
    v->pulse = (v->acc >> 12) >= v->pw ? 0xFFFu : 0u;
}

/* A cycle of the voices: oscillators, envelopes, outputs, sync. */
static void clock_voices(Sid *sid)
{
    unsigned n;
    for (n = 0; n < SID_VOICES; n++) {
        oscillator_clock(sid, &sid->voice[n]);
        envelope_clock(&sid->voice[n]);
    }
    for (n = 0; n < SID_VOICES; n++) {
        oscillator_output(sid, n);
    }
    for (n = 0; n < SID_VOICES; n++) {                /* voice n syncs the next */
        const SidVoice *v = &sid->voice[n];
        SidVoice *next = &sid->voice[(n + 1u) % SID_VOICES];
        if (v->msb_rising && (next->control & CTRL_SYNC) != 0
            && !((v->control & CTRL_SYNC) != 0
                 && sid->voice[(n + 2u) % SID_VOICES].msb_rising)) {
            next->acc = 0;
        }
    }
}

/* ---- Output ---- */

/* A cycle's output into the cascade; each 8th cycle a sample into the ring. */
static void decimate(Sid *sid, float level)
{
    uint64_t c;
    unsigned k;
    sid->cic_int[0] += (uint64_t)(int64_t)(level >= 0 ? level + 0.5f : level - 0.5f);
    sid->cic_int[1] += sid->cic_int[0];
    sid->cic_int[2] += sid->cic_int[1];
    if (((sid->cycle + 1u) & (DECIMATION - 1u)) != 0) {
        return;
    }
    c = sid->cic_int[2];
    for (k = 0; k < 3u; k++) {
        uint64_t t = c - sid->cic_comb[k];
        sid->cic_comb[k] = c;
        c = t;
    }
    sid->ring[((sid->cycle + 1u) / DECIMATION - 1u) & (SID_FIR_RING - 1u)] = (float)(int64_t)c;
}

/* The frame due: the windowed sinc at its end, SID_FIR_HALF + 2 samples back (the ring holds
 * them all by then). */
static void emit_frame(Sid *sid)
{
    uint64_t q = (sid->frame + 1u) * (uint64_t)sid->clock_hz;
    double end = (double)(q / EMU_SOUND_RATE) + (double)(q % EMU_SOUND_RATE) / EMU_SOUND_RATE;
    double at = end / DECIMATION - (SID_FIR_HALF + 2u), whole = floor(at);
    unsigned phase = (unsigned)((at - whole) * SID_FIR_PHASES + 0.5), j;
    uint64_t first;
    const float *h;
    float sum = 0;
    int32_t *mix = emu_sound_at(sid->sound, sid->frame);
    int32_t level;
    if (phase == SID_FIR_PHASES) {
        phase = 0;
        whole += 1.0;
    }
    first = (uint64_t)whole - (SID_FIR_HALF - 1u);
    h = sid->fir + phase * FIR_TAPS;
    for (j = 0; j < FIR_TAPS; j++) {
        sum += sid->ring[(first + j) & (SID_FIR_RING - 1u)] * h[j];
    }
    level = (int32_t)(sum * sid->gain);
    mix[0] += level;
    mix[1] += level;
    sid->frame++;
}

/* The chip a cycle on, its output into the resampler when the sound is on. */
CORE_INLINE void cycle(Sid *sid, bool on)
{
    clock_voices(sid);
    if (on) {
        const SidAnalog *a = sid->analog;
        float wave[SID_VOICES];
        uint8_t env[SID_VOICES];
        unsigned n;
        for (n = 0; n < SID_VOICES; n++) {
            const SidVoice *v = &sid->voice[n];
            env[n] = v->env;
            wave[n] = a->wave_dac[v->out] * a->env_dac[v->env];
        }
        decimate(sid, sid_filter_clock(&sid->filter, a, wave, env));
    }
    sid->cycle++;
}

/* The chip up to master time `to`, mixing every frame done while the sound is on. */
static void advance(Sid *sid, EmuTime to)
{
    EmuSound *sound = sid->sound;
    uint64_t target = emu_clock_ticks(&sid->cycles, to);
    if (!emu_sound_on(sound)) {
        while (sid->cycle < target) {
            cycle(sid, false);
        }
        sid->frame = emu_clock_ticks(&sound->clock, to);
        return;
    }
    if (sid->frame < sound->base) {
        sid->frame = sound->base;
    }
    while (sid->cycle < target) {
        uint64_t frame_end = emu_clock_ticks(&sid->cycles,
                                             emu_clock_time(&sound->clock, sid->frame + 1));
        uint64_t until = CORE_MIN(target, frame_end);
        while (sid->cycle < until) {
            cycle(sid, true);
        }
        if (sid->cycle >= frame_end) {
            emit_frame(sid);
        }
    }
}

static void update(void *user, uint64_t frame)
{
    Sid *sid = (Sid *)user;
    advance(sid, emu_clock_time(&sid->sound->clock, frame));
}

/* The resampler's windowed sincs (Blackman), one a phase, each summing to 1 / 8^3. */
static void make_fir(Sid *sid)
{
    double wc = FIR_CUTOFF / ((double)sid->clock_hz / DECIMATION);
    unsigned p, j;
    for (p = 0; p < SID_FIR_PHASES; p++) {
        float *h = sid->fir + p * FIR_TAPS;
        double total = 0;
        for (j = 0; j < FIR_TAPS; j++) {
            double x = (double)p / SID_FIR_PHASES + SID_FIR_HALF - 1.0 - j;
            double sinc = x == 0 ? 2.0 * wc : sin(2.0 * PI * wc * x) / (PI * x);
            double r = PI * x / SID_FIR_HALF;
            double w = fabs(x) >= SID_FIR_HALF ? 0 : 0.42 + 0.5 * cos(r) + 0.08 * cos(2.0 * r);
            h[j] = (float)(sinc * w);
            total += sinc * w;
        }
        for (j = 0; j < FIR_TAPS; j++) {
            h[j] = (float)(h[j] / total / (DECIMATION * DECIMATION * DECIMATION));
        }
    }
}

/* ---- Registers ---- */

static void write_control(Sid *sid, SidVoice *v, uint8_t value)
{
    uint8_t was = v->control;
    unsigned before = was >> 4, after = value >> 4;
    v->control = value;
    if (after != before && after == 0) {
        v->floating = CHIPS[sid->model].floating_ttl;
    }
    if ((value & CTRL_TEST) != 0 && (was & CTRL_TEST) == 0) {
        v->acc = 0;
        v->pipeline = 0;
        v->latch = v->noise;
        v->noise_reset = CHIPS[sid->model].noise_reset;
    } else if ((value & CTRL_TEST) == 0 && (was & CTRL_TEST) != 0) {
        shift_phase2(sid, v, before, after);
    }
    if ((value & CTRL_GATE) != 0 && (was & CTRL_GATE) == 0) {
        v->state = ATTACK;
        v->hold_zero = false;
        set_rate(v);
    } else if ((value & CTRL_GATE) == 0 && (was & CTRL_GATE) != 0) {
        v->state = RELEASE;
        set_rate(v);
    }
}

static void write_voice(Sid *sid, SidVoice *v, unsigned reg, uint8_t value)
{
    switch (reg) {
    case 0: v->freq = (uint16_t)((v->freq & 0xFF00u) | value); break;
    case 1: v->freq = (uint16_t)((v->freq & 0x00FFu) | value << 8); break;
    case 2: v->pw = (uint16_t)((v->pw & 0xF00u) | value); break;
    case 3: v->pw = (uint16_t)((v->pw & 0x0FFu) | (value & 0x0Fu) << 8); break;
    case 4: write_control(sid, v, value); break;
    case 5: v->ad = value; set_rate(v); break;
    default: v->sr = value; set_rate(v); break;
    }
}

/* A register as a read gives it, the chip run up to now. */
static uint8_t read_now(const Sid *sid, unsigned reg)
{
    switch (reg & (SID_REGISTERS - 1u)) {
    case SID_POTX: case SID_POTY:
        return 0xFFu;
    case SID_OSC3:
        return (uint8_t)(sid->voice[2].osc3 >> 4);
    case SID_ENV3:
        return sid->voice[2].env;
    default:
        return sid->cycle < sid->bus_until ? sid->bus : 0;
    }
}

/* ---- API ---- */

void sid_init(Sid *sid, SidModel model, EmuSound *sound, uint32_t clock_hz,
              uint64_t master_hz)
{
    memset(sid, 0, sizeof *sid);
    sid->sound = sound;
    sid->model = (uint8_t)model;
    sid->clock_hz = clock_hz;
    sid->analog = sid_analog(model == SID_6581);
    sid->gain = CHIPS[model].gain;
    sid->fir = (float *)core_alloc(SID_FIR_PHASES * FIR_TAPS * sizeof(float));
    make_fir(sid);
    emu_clock_init(&sid->cycles, clock_hz, 1, master_hz);
    emu_sound_add_source(sound, update, sid);
    sid_reset(sid, 0);
}

void sid_fini(Sid *sid)
{
    core_free(sid->fir);
    sid->fir = NULL;
}

void sid_reset(Sid *sid, EmuTime now)
{
    static const uint8_t SILENT[SID_VOICES] = { 0, 0, 0 };
    unsigned n;
    advance(sid, now);
    for (n = 0; n < SID_VOICES; n++) {
        SidVoice *v = &sid->voice[n];
        memset(v, 0, sizeof *v);
        v->pulse = 0xFFFu;
        v->noise = NOISE_MASK;
        v->test_or_reset = true;
        v->latch = v->noise;
        shift_phase2(sid, v, 0, 0);
        v->state = RELEASE;
        v->hold_zero = true;
        v->exp_period = 1;
        set_rate(v);
    }
    sid->cutoff = 0;
    sid->res_filt = sid->mode_vol = 0;
    sid->bus = 0;
    sid->bus_until = 0;
    sid_filter_init(&sid->filter, sid->analog, sid->clock_hz);
    sid_filter_settle(&sid->filter, sid->analog, SILENT);
    memset(sid->cic_int, 0, sizeof sid->cic_int);
    memset(sid->cic_comb, 0, sizeof sid->cic_comb);
    memset(sid->ring, 0, sizeof sid->ring);
}

uint8_t sid_read(Sid *sid, unsigned reg, EmuTime now)
{
    advance(sid, now);
    return read_now(sid, reg);
}

uint8_t sid_peek(const Sid *sid, unsigned reg, EmuTime now)
{
    Sid ahead = *sid;
    uint64_t target = emu_clock_ticks(&sid->cycles, now);
    while (ahead.cycle < target) {
        cycle(&ahead, false);
    }
    return read_now(&ahead, reg);
}

void sid_write(Sid *sid, unsigned reg, uint8_t value, EmuTime now)
{
    reg &= SID_REGISTERS - 1u;
    advance(sid, now);
    sid->bus = value;
    sid->bus_until = sid->cycle + CHIPS[sid->model].bus_ttl;
    if (reg < SID_VOICES * 7u) {
        write_voice(sid, &sid->voice[reg / 7u], reg % 7u, value);
        return;
    }
    switch (reg) {
    case REG_FC_LO:
        sid->cutoff = (uint16_t)((sid->cutoff & 0x7F8u) | (value & 7u));
        break;
    case REG_FC_HI:
        sid->cutoff = (uint16_t)((sid->cutoff & 7u) | value << 3);
        break;
    case REG_RES_FILT:
        sid->res_filt = value;
        break;
    case REG_MODE_VOL:
        sid->mode_vol = value;
        break;
    default:
        return;
    }
    sid_filter_set(&sid->filter, sid->analog, sid->cutoff, sid->res_filt, sid->mode_vol);
}

unsigned sid_waveform(const Sid *sid, unsigned voice)
{
    return sid->voice[voice].out;
}
