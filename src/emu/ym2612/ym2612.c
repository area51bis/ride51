/*
 * emu/ym2612/ym2612.c - Yamaha's YM2612 (see ym2612.h).
 */
#include "emu/ym2612/ym2612.h"

#include "emu/common/emu_fm.h"

#include <string.h>

#define SAMPLE_CLOCKS 144u      /* the chip's clocks a sample */
#define BUSY_CLOCKS   192u      /* a data write's busy flag: 32 cycles of 6 clocks */
#define ATT_MAX       0x3FFu
#define SSG_MID       0x200u    /* SSG-EG works past it */
#define PHASE_MASK    0xFFFFFu
#define NEVER         UINT64_MAX
#define CH3           2u
#define DAC_CHANNEL   5u
#define LEVEL_SCALE   12        /* a channel's 9 bits (with the ladder's 3) to the mix's */

/* 27h. */
#define TIMER_A_RUN   0x01u
#define TIMER_B_RUN   0x02u
#define TIMER_A_FLAG  0x04u
#define TIMER_B_FLAG  0x08u
#define TIMER_A_RESET 0x10u
#define TIMER_B_RESET 0x20u
#define MODE_SHIFT    6u
#define MODE_CSM      2u

/* The registers' places in a slot's 8 rows (30h-9Fh by 10h). */
enum { ROW_DT_MUL, ROW_TL, ROW_KS_AR, ROW_AM_D1R, ROW_D2R, ROW_SL_RR, ROW_SSG };

/* The envelope's states, each with its rate in `raw` and `rate`. */
enum { EG_ATTACK, EG_DECAY, EG_SUSTAIN, EG_RELEASE };

/* The slots in their registers' order: S1, S3, S2, S4. */
enum { S1, S3, S2, S4 };

/* 28h's bits 4-7 (S1 S2 S3 S4) to the slots. */
static const uint8_t KEY_SLOT[4] = { S1, S2, S3, S4 };

/* Channel 3's operators' own frequencies: A8h (S3), A9h (S1), AAh (S2); S4 the channel's. */
static const int8_t SLOT_FNUM3[4] = { 1, 0, 2, -1 };

/* The envelope's steps at each of 8 turns by rate, a nibble each (turn n in bits 4n-4n+3). */
static const uint32_t EG_STEPS[64] = {
    0x00000000, 0x00000000, 0x10101010, 0x10101010,
    0x10101010, 0x10101010, 0x11101110, 0x11101110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x10101010, 0x10111010, 0x11101110, 0x11111110,
    0x11111111, 0x21112111, 0x21212121, 0x22212221,
    0x22222222, 0x42224222, 0x42424242, 0x44424442,
    0x44444444, 0x84448444, 0x84848484, 0x88848884,
    0x88888888, 0x88888888, 0x88888888, 0x88888888,
};

/* The key code's low 2 bits by the F-number's top 4. */
static const uint8_t FN_NOTE[16] = { 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 3, 3, 3, 3, 3, 3 };

/* The detune's steps, shifted by the key code's octave. */
static const uint8_t DETUNE[8] = { 16, 17, 19, 20, 22, 24, 27, 29 };

/* The vibrato: the F-number's top 7 bits shifted twice by PMS and the LFO's step (7: none). */
static const uint8_t PM_SHIFT1[8][8] = {
    { 7, 7, 7, 7, 7, 7, 7, 7 }, { 7, 7, 7, 7, 7, 7, 7, 7 },
    { 7, 7, 7, 7, 7, 7, 1, 1 }, { 7, 7, 7, 7, 1, 1, 1, 1 },
    { 7, 7, 7, 1, 1, 1, 1, 0 }, { 7, 7, 1, 1, 0, 0, 0, 0 },
    { 7, 7, 1, 1, 0, 0, 0, 0 }, { 7, 7, 1, 1, 0, 0, 0, 0 },
};
static const uint8_t PM_SHIFT2[8][8] = {
    { 7, 7, 7, 7, 7, 7, 7, 7 }, { 7, 7, 7, 7, 2, 2, 2, 2 },
    { 7, 7, 7, 2, 2, 2, 7, 7 }, { 7, 7, 2, 2, 7, 7, 2, 2 },
    { 7, 7, 2, 7, 7, 7, 2, 7 }, { 7, 7, 7, 2, 7, 7, 2, 1 },
    { 7, 7, 7, 2, 7, 7, 2, 1 }, { 7, 7, 7, 2, 7, 7, 2, 1 },
};

/* The LFO's samples a step, by its rate (3.98 Hz to 72.2 Hz). */
static const uint8_t LFO_PERIOD[8] = { 108, 77, 71, 67, 62, 44, 8, 5 };

/* The tremolo's depth by AMS: the LFO's 0-126 shifted. */
static const uint8_t AM_SHIFT[4] = { 7, 3, 1, 0 };

/* The algorithms' connections: where S1, S2 and S3 go and where the late one comes in. */
enum { TO_S3, TO_S2, TO_S4, TO_MEM, TO_OUT, TO_NONE, TO_ALL, PLACES };

typedef struct Algorithm {
    uint8_t s1, s2, s3, mem;
} Algorithm;

static const Algorithm ALGORITHM[8] = {
    { TO_S2, TO_MEM, TO_S4, TO_S3 },     /* 0: S1 S2 S3 S4 in a chain */
    { TO_MEM, TO_MEM, TO_S4, TO_S3 },    /* 1: S1 + S2 into S3, S3 into S4 */
    { TO_S4, TO_MEM, TO_S4, TO_S3 },     /* 2: S2 into S3; S1 + S3 into S4 */
    { TO_S2, TO_MEM, TO_S4, TO_S4 },     /* 3: S1 into S2; S2 + S3 into S4 */
    { TO_S2, TO_OUT, TO_S4, TO_NONE },   /* 4: S1 into S2, S3 into S4: two carriers */
    { TO_ALL, TO_OUT, TO_OUT, TO_S3 },   /* 5: S1 into S2, S3 (late), S4: three carriers */
    { TO_S2, TO_OUT, TO_OUT, TO_NONE },  /* 6: S1 into S2; S2, S3, S4 carriers */
    { TO_OUT, TO_OUT, TO_OUT, TO_NONE }, /* 7: four carriers */
};

/* ---- Frequencies and rates ------------------------------------------------------- */

static unsigned key_code(const Ym2612Slot *s)
{
    return (unsigned)s->block << 2 | FN_NOTE[s->fnum >> 7];
}

/* The phase step: the F-number with the vibrato, the block, the detune, the multiplier. */
static uint32_t phase_step(const Ym2612Slot *s, unsigned pms, unsigned lfo_pm)
{
    unsigned fnum = (unsigned)s->fnum << 1, top = s->fnum >> 4, step = lfo_pm & 0x0Fu;
    unsigned kc, dt = s->dt & 3u;
    uint32_t base;
    if (pms != 0) {
        unsigned fm;
        if (step & 0x08u) {
            step ^= 0x0Fu;
        }
        fm = (top >> PM_SHIFT1[pms][step]) + (top >> PM_SHIFT2[pms][step]);
        if (pms > 5u) {
            fm <<= pms - 5u;
        }
        fm >>= 2;
        fnum = ((lfo_pm & 0x10u) ? fnum - fm : fnum + fm) & 0xFFFu;
    }
    base = (uint32_t)(fnum << s->block) >> 2;
    if (dt != 0) {
        unsigned sum, detune;
        kc = CORE_MIN(key_code(s), 0x1Cu);
        sum = (kc >> 2) + 9u + (dt == 3u || (dt & 2u) ? 1u : 0u);
        detune = DETUNE[(sum & 1u) << 2 | (kc & 3u)] >> (9u - (sum >> 1));
        base = (s->dt & 4u) ? base - detune : base + detune;
    }
    base &= 0x1FFFFu;
    return ((base * s->mul2) >> 1) & PHASE_MASK;
}

/* Each state's rate with the key scaling (0 stays 0, at most 63). */
static void slot_rates(Ym2612Slot *s)
{
    unsigned ksr = key_code(s) >> (3u - s->ks), i;
    for (i = 0; i < 4u; i++) {
        s->rate[i] = (uint8_t)(s->raw[i] == 0 ? 0u : CORE_MIN(63u, s->raw[i] + ksr));
    }
}

static void update_slot(const Ym2612 *y, Ym2612Channel *ch, Ym2612Slot *s)
{
    s->step = phase_step(s, ch->pms, y->lfo_pm);
    slot_rates(s);
}

static bool ch3_special(const Ym2612 *y)
{
    return (y->reg[0x27] >> MODE_SHIFT) != 0;
}

/* Channel `c`'s slots' frequencies: the channel's, or channel 3's operators' own. */
static void update_frequency(Ym2612 *y, unsigned c)
{
    Ym2612Channel *ch = &y->ch[c];
    unsigned i;
    for (i = 0; i < YM2612_SLOTS; i++) {
        Ym2612Slot *s = &ch->slot[i];
        int own = c == CH3 && ch3_special(y) ? SLOT_FNUM3[i] : -1;
        s->fnum = own < 0 ? ch->fnum : y->fnum3[own];
        s->block = own < 0 ? ch->block : y->block3[own];
        update_slot(y, ch, s);
    }
}

/* ---- The envelope ----------------------------------------------------------------- */

static bool ssg_on(const Ym2612Slot *s)
{
    return (s->ssg & 0x08u) != 0;
}

static void start_attack(Ym2612Slot *s, bool restart)
{
    if (s->state == EG_ATTACK) {
        return;
    }
    s->state = EG_ATTACK;
    if (!restart) {
        s->inverted = ssg_on(s) && (s->ssg & 0x04u);
        s->phase = 0;
    }
    if (s->rate[EG_ATTACK] >= 62u) {
        s->att = 0;
    }
}

static void start_release(Ym2612Slot *s)
{
    if (s->state == EG_RELEASE) {
        return;
    }
    s->state = EG_RELEASE;
    if (s->inverted) {
        s->att = (uint16_t)((SSG_MID - s->att) & ATT_MAX);
        s->inverted = false;
    }
}

/* Keyed by 28h or CSM: on, an attack from the start; off, the release. */
static void set_key(Ym2612Slot *s, bool was, bool now)
{
    if (now && !was) {
        start_attack(s, false);
    } else if (!now && was) {
        start_release(s);
    }
}

/* SSG-EG past the middle: a hold, or a repeat (the phase from 0 unless alternating). */
static void ssg_step(Ym2612Slot *s)
{
    unsigned mode = s->ssg & 7u;
    if (!(s->att & SSG_MID)) {
        return;
    }
    if (mode & 1u) {
        s->inverted = ((mode >> 2) ^ (mode >> 1)) & 1u;
        if (s->state != EG_ATTACK) {
            s->att = s->inverted ? SSG_MID : ATT_MAX;
        }
    } else {
        s->inverted ^= (mode >> 1) & 1u;
        if (s->state == EG_DECAY || s->state == EG_SUSTAIN) {
            start_attack(s, true);
        }
        if (!(mode & 2u)) {
            s->phase = 0;
        }
    }
    if (s->state == EG_RELEASE) {
        s->att = ATT_MAX;
    }
}

/* An envelope's clock (`count`, 12 bits). */
static void eg_step(Ym2612Slot *s, uint32_t count)
{
    unsigned rate, shift, inc;
    uint32_t at;
    if (s->state == EG_ATTACK && s->att == 0) {
        s->state = EG_DECAY;
    }
    if (s->state == EG_DECAY && s->att >= s->sl) {
        s->state = EG_SUSTAIN;
    }
    rate = s->rate[s->state];
    shift = rate >> 2;
    at = count << shift;
    if ((at & 0x7FFu) != 0) {
        return;
    }
    inc = (EG_STEPS[rate] >> (4u * ((at >> (shift <= 11u ? 11u : shift)) & 7u))) & 0x0Fu;
    if (s->state == EG_ATTACK) {
        if (rate < 62u) {                             /* down by (att + 1) x inc / 16 */
            int32_t att = (int32_t)s->att + ((-(int32_t)s->att - 1) * (int32_t)inc >> 4);
            s->att = (uint16_t)(att < 0 ? 0 : att);
        }
        return;
    }
    if (!ssg_on(s)) {
        s->att = (uint16_t)(s->att + inc);
    } else if (s->att < SSG_MID) {
        s->att = (uint16_t)(s->att + 4u * inc);
    }
    if (s->att > ATT_MAX) {
        s->att = ATT_MAX;
    }
}

static bool silent(const Ym2612Slot *s)
{
    return s->state == EG_RELEASE && s->att >= ATT_MAX;
}

/* ---- A sample --------------------------------------------------------------------- */

/* An operator's output (14 bits) with its phase moved by `mod` (10 bits a cycle). */
static int32_t op_out(const Ym2612Slot *s, int32_t mod, unsigned am)
{
    unsigned att = s->inverted ? (SSG_MID - s->att) & ATT_MAX : s->att;
    unsigned index = ((s->phase >> 10) + (unsigned)mod) & 0x3FFu, quarter, level;
    int32_t v;
    att += s->tl + (s->am ? am : 0u);
    if (att >= ATT_MAX) {
        return 0;
    }
    quarter = (index & 0x100u) ? ~index & 0xFFu : index & 0xFFu;
    level = EMU_FM_LOG_SIN[quarter] + (att << 2);
    if (level >= (13u << 8)) {
        return 0;
    }
    v = (int32_t)(((uint32_t)EMU_FM_EXP[level & 0xFFu] << 1) >> (level >> 8));
    return (index & 0x200u) ? -v : v;
}

/* A carrier's 14 bits into the channel's 9. */
static int32_t carried(int32_t out)
{
    return out >> 5;
}

/* A channel's output, 9 bits. */
static int32_t channel_out(Ym2612Channel *ch, unsigned am_level)
{
    const Algorithm *a = &ALGORITHM[ch->algorithm];
    unsigned am = am_level >> AM_SHIFT[ch->ams];
    int32_t to[PLACES] = { 0 };
    int32_t out = 0, fb = ch->s1_out[0] + ch->s1_out[1];
    Ym2612Slot *slot = ch->slot;
    to[a->mem] = ch->mem;
    ch->s1_out[0] = ch->s1_out[1];
    if (a->s1 == TO_ALL) {
        to[TO_S2] = to[TO_MEM] = to[TO_S4] = ch->s1_out[0];   /* S3 by the late one */
    } else if (a->s1 == TO_OUT) {
        out += carried(ch->s1_out[0]);
    } else {
        to[a->s1] += ch->s1_out[0];
    }
    ch->s1_out[1] = silent(&slot[S1]) ? 0
                    : op_out(&slot[S1], ch->feedback ? fb >> (10u - ch->feedback) : 0, am);
    if (!silent(&slot[S3])) {
        int32_t v = op_out(&slot[S3], to[TO_S3] >> 1, am);
        if (a->s3 == TO_OUT) {
            out += carried(v);
        } else {
            to[a->s3] += v;
        }
    }
    if (!silent(&slot[S2])) {
        int32_t v = op_out(&slot[S2], to[TO_S2] >> 1, am);
        if (a->s2 == TO_OUT) {
            out += carried(v);
        } else {
            to[a->s2] += v;
        }
    }
    if (!silent(&slot[S4])) {
        out += carried(op_out(&slot[S4], to[TO_S4] >> 1, am));
    }
    ch->mem = to[TO_MEM];
    return out > 255 ? 255 : out < -256 ? -256 : out;
}

/* The DAC's multiplexing: a channel's 9 bits a quarter of its time on each side it is on,
 * its sign the rest (and all of it on a side it is off); 0 and up one more. */
static void dac_out(const Ym2612Channel *ch, int32_t out, int32_t *left, int32_t *right)
{
    int32_t sign = out < 0 ? -1 : 0, value = out < 0 ? out : out + 1;
    *left += (ch->left ? value : sign) + 3 * sign;
    *right += (ch->right ? value : sign) + 3 * sign;
}

/* The LFO a sample on: its step, the tremolo and the vibrato (the phase steps it moves). */
static void lfo_step(Ym2612 *y)
{
    unsigned c, i, pm;
    if (!(y->reg[0x22] & 0x08u) || ++y->lfo_wait < LFO_PERIOD[y->reg[0x22] & 7u]) {
        return;
    }
    y->lfo_wait = 0;
    y->lfo_count = (uint8_t)((y->lfo_count + 1u) & 0x7Fu);
    y->lfo_am = (uint8_t)(((y->lfo_count & 0x40u) ? y->lfo_count & 0x3Fu
                                                    : (y->lfo_count ^ 0x3Fu) & 0x3Fu) << 1);
    pm = y->lfo_count >> 2;
    if (pm == y->lfo_pm) {
        return;
    }
    y->lfo_pm = (uint8_t)pm;
    for (c = 0; c < YM2612_CHANNELS; c++) {
        Ym2612Channel *ch = &y->ch[c];
        for (i = 0; ch->pms != 0 && i < YM2612_SLOTS; i++) {
            ch->slot[i].step = phase_step(&ch->slot[i], ch->pms, pm);
        }
    }
}

/* Timer A's overflow: its flag, and in CSM channel 3's keys for a sample. */
static void timer_a_overflow(Ym2612 *y)
{
    unsigned i;
    y->timer_a += 1024u - ((unsigned)y->reg[0x24] << 2 | (y->reg[0x25] & 3u));
    if (y->reg[0x27] & TIMER_A_FLAG) {
        y->status |= 1u;
    }
    if ((y->reg[0x27] >> MODE_SHIFT) != MODE_CSM) {
        return;
    }
    for (i = 0; i < YM2612_SLOTS; i++) {
        Ym2612Slot *s = &y->ch[CH3].slot[i];
        set_key(s, s->key || s->csm, true);
        s->csm = true;
    }
    y->csm_on = true;
}

static void timer_b_overflow(Ym2612 *y)
{
    y->timer_b += (256u - y->reg[0x26]) * 16u;
    if (y->reg[0x27] & TIMER_B_FLAG) {
        y->status |= 2u;
    }
}

/* CSM's keys let go a sample after. */
static void csm_off(Ym2612 *y)
{
    unsigned i;
    for (i = 0; i < YM2612_SLOTS; i++) {
        Ym2612Slot *s = &y->ch[CH3].slot[i];
        set_key(s, true, s->key);
        s->csm = false;
    }
    y->csm_on = false;
}

/* The timers up to sample `n` (its overflows before it), the last of each overflowed. */
static void timers_to(Ym2612 *y, uint64_t n)
{
    if (y->timer_a < n) {
        uint64_t period = 1024u - ((unsigned)y->reg[0x24] << 2 | (y->reg[0x25] & 3u));
        y->timer_a += (n - 1u - y->timer_a) / period * period;
        timer_a_overflow(y);
    }
    if (y->timer_b < n) {
        uint64_t period = (256u - y->reg[0x26]) * 16u;
        y->timer_b += (n - 1u - y->timer_b) / period * period;
        timer_b_overflow(y);
    }
}

/* A sample: the timers, the counters, the envelopes and phases a step on; each side's sum. */
static void make_sample(Ym2612 *y, int32_t *left, int32_t *right)
{
    unsigned c, i;
    bool eg = false;
    if (y->csm_on) {
        csm_off(y);
    }
    if (y->timer_a <= y->sample) {
        timer_a_overflow(y);
    }
    if (y->timer_b <= y->sample) {
        timer_b_overflow(y);
    }
    lfo_step(y);
    if (++y->eg_third == 3u) {
        y->eg_third = 0;
        y->eg_count = (y->eg_count + 1u) & 0xFFFu;
        eg = true;
    }
    *left = 0;
    *right = 0;
    for (c = 0; c < YM2612_CHANNELS; c++) {
        Ym2612Channel *ch = &y->ch[c];
        for (i = 0; i < YM2612_SLOTS; i++) {
            Ym2612Slot *s = &ch->slot[i];
            if (ssg_on(s)) {
                ssg_step(s);
            }
            if (eg) {
                eg_step(s, y->eg_count);
            }
            s->phase = (s->phase + s->step) & PHASE_MASK;
        }
        if (c == DAC_CHANNEL && y->dac_on) {
            dac_out(ch, ((int32_t)y->dac - 128) * 2, left, right);
        } else {
            dac_out(ch, channel_out(ch, y->lfo_am), left, right);
        }
    }
}

/* No operator sounds and the DAC is off: every channel's output 0. */
static bool quiet(const Ym2612 *y)
{
    unsigned c, i;
    if (y->dac_on || y->csm_on) {
        return false;
    }
    for (c = 0; c < YM2612_CHANNELS; c++) {
        const Ym2612Channel *ch = &y->ch[c];
        for (i = 0; i < YM2612_SLOTS; i++) {
            if (!silent(&ch->slot[i]) || ch->slot[i].inverted) {
                return false;
            }
        }
        if (ch->s1_out[0] != 0 || ch->s1_out[1] != 0 || ch->mem != 0) {
            return false;
        }
    }
    return true;
}

/* What the DAC gives with every channel at 0, one side. */
static int32_t quiet_level(const Ym2612 *y, bool left)
{
    unsigned c;
    int32_t level = 0;
    for (c = 0; c < YM2612_CHANNELS; c++) {
        level += left ? y->ch[c].left : y->ch[c].right;
    }
    return level;
}

/* `n` samples of silence: the counters and the timers on. */
static void skip(Ym2612 *y, uint64_t n)
{
    unsigned rate = y->reg[0x22] & 7u, c;
    uint64_t thirds = y->eg_third + n;
    y->eg_count = (uint32_t)((y->eg_count + thirds / 3u) & 0xFFFu);
    y->eg_third = (uint8_t)(thirds % 3u);
    if (y->reg[0x22] & 0x08u) {
        uint64_t waits = y->lfo_wait + n;
        y->lfo_count = (uint8_t)((y->lfo_count + waits / LFO_PERIOD[rate]) & 0x7Fu);
        y->lfo_wait = (uint8_t)(waits % LFO_PERIOD[rate]);
        y->lfo_am = (uint8_t)(((y->lfo_count & 0x40u) ? y->lfo_count & 0x3Fu
                                                        : (y->lfo_count ^ 0x3Fu) & 0x3Fu) << 1);
        y->lfo_pm = (uint8_t)(y->lfo_count >> 2);
        for (c = 0; c < YM2612_CHANNELS; c++) {
            update_frequency(y, c);
        }
    }
    timers_to(y, y->sample + n);
}

/* ---- Output --------------------------------------------------------------------- */

static void emit_frame(Ym2612 *y)
{
    int32_t *mix = emu_sound_at(y->sound, y->frame);
    unsigned side;
    for (side = 0; side < 2u; side++) {
        int32_t level = y->summed != 0 ? (int32_t)(y->sum[side] / (int64_t)y->summed) : 0;
        mix[side] += emu_high_pass(&y->filter[side], level * LEVEL_SCALE);
        y->sum[side] = 0;
    }
    y->summed = 0;
    y->frame++;
}

/* The chip up to master time `to`, mixing every frame done. */
static void advance(Ym2612 *y, EmuTime to)
{
    EmuSound *sound = y->sound;
    uint64_t target = emu_clock_ticks(&y->samples, to);
    if (!emu_sound_on(sound)) {
        if (target > y->sample) {
            if (y->csm_on) {
                csm_off(y);
            }
            skip(y, target - y->sample);
            y->sample = target;
        }
        y->frame = emu_clock_ticks(&sound->clock, to);
        y->sum[0] = y->sum[1] = 0;
        y->summed = 0;
        return;
    }
    if (y->frame < sound->base) {
        y->frame = sound->base;
        y->sum[0] = y->sum[1] = 0;
        y->summed = 0;
    }
    while (y->sample < target) {
        uint64_t frame_end = emu_clock_ticks(&y->samples,
                                             emu_clock_time(&sound->clock, y->frame + 1));
        uint64_t until = target < frame_end ? target : frame_end;
        if (until > y->sample) {
            uint32_t n = (uint32_t)(until - y->sample), k;
            int32_t left = quiet_level(y, true), right = quiet_level(y, false);
            bool csm_due = (y->reg[0x27] >> MODE_SHIFT) == MODE_CSM && y->timer_a < until;
            if (quiet(y) && !csm_due
                && emu_high_pass_at_rest(&y->filter[0], left * LEVEL_SCALE)
                && emu_high_pass_at_rest(&y->filter[1], right * LEVEL_SCALE)) {
                skip(y, n);
                y->sum[0] += (int64_t)left * n;
                y->sum[1] += (int64_t)right * n;
                y->sample = until;
            } else {
                for (k = 0; k < n; k++) {
                    make_sample(y, &left, &right);
                    y->sum[0] += left;
                    y->sum[1] += right;
                    y->sample++;
                }
            }
            y->summed += n;
        }
        if (y->sample >= frame_end) {
            emit_frame(y);
        }
    }
}

static void update(void *user, uint64_t frame)
{
    Ym2612 *y = (Ym2612 *)user;
    advance(y, emu_clock_time(&y->sound->clock, frame));
}

/* ---- Registers -------------------------------------------------------------------- */

/* 30h-9Fh: slot `i` of channel `c`, row `row`. */
static void write_slot(Ym2612 *y, unsigned c, unsigned i, unsigned row, unsigned v)
{
    Ym2612Channel *ch = &y->ch[c];
    Ym2612Slot *s = &ch->slot[i];
    unsigned sl = v >> 4;
    switch (row) {
    case ROW_DT_MUL:
        s->dt = (uint8_t)((v >> 4) & 7u);
        s->mul2 = (uint8_t)((v & 0x0Fu) ? (v & 0x0Fu) << 1 : 1u);
        break;
    case ROW_TL:
        s->tl = (uint16_t)((v & 0x7Fu) << 3);
        break;
    case ROW_KS_AR:
        s->ks = (uint8_t)(v >> 6);
        s->raw[EG_ATTACK] = (uint8_t)((v & 0x1Fu) << 1);
        break;
    case ROW_AM_D1R:
        s->am = (v & 0x80u) != 0;
        s->raw[EG_DECAY] = (uint8_t)((v & 0x1Fu) << 1);
        break;
    case ROW_D2R:
        s->raw[EG_SUSTAIN] = (uint8_t)((v & 0x1Fu) << 1);
        break;
    case ROW_SL_RR:
        s->sl = (uint16_t)((sl == 15u ? 31u : sl) << 5);
        s->raw[EG_RELEASE] = (uint8_t)((v & 0x0Fu) << 2 | 2u);
        break;
    default:
        s->ssg = (uint8_t)(v & 0x0Fu);
        if (!ssg_on(s)) {
            s->inverted = false;
        }
        break;
    }
    update_slot(y, ch, s);
}

/* 28h: the keys of a channel's operators. */
static void write_keys(Ym2612 *y, unsigned v)
{
    unsigned c = v & 3u, k;
    if (c == 3u) {
        return;
    }
    c += (v & 4u) ? 3u : 0u;
    for (k = 0; k < 4u; k++) {
        Ym2612Slot *s = &y->ch[c].slot[KEY_SLOT[k]];
        bool key = (v >> (4u + k) & 1u) != 0;
        set_key(s, s->key || s->csm, key || s->csm);
        s->key = key;
    }
}

/* 27h: channel 3's mode, the timers. */
static void write_timers(Ym2612 *y, unsigned v, unsigned old)
{
    if ((v & TIMER_A_RUN) && !(old & TIMER_A_RUN)) {
        y->timer_a = y->sample + 1024u - ((unsigned)y->reg[0x24] << 2 | (y->reg[0x25] & 3u));
    } else if (!(v & TIMER_A_RUN)) {
        y->timer_a = NEVER;
    }
    if ((v & TIMER_B_RUN) && !(old & TIMER_B_RUN)) {
        y->timer_b = ((y->sample + 16u) & ~(uint64_t)15u) + (255u - y->reg[0x26]) * 16u;
    } else if (!(v & TIMER_B_RUN)) {
        y->timer_b = NEVER;
    }
    if (v & TIMER_A_RESET) {
        y->status &= (uint8_t)~1u;
    }
    if (v & TIMER_B_RESET) {
        y->status &= (uint8_t)~2u;
    }
    if ((v ^ old) >> MODE_SHIFT) {
        update_frequency(y, CH3);
    }
}

/* 21h-2Bh (the first part's). */
static void write_chip(Ym2612 *y, unsigned r, unsigned v, unsigned old)
{
    unsigned c;
    switch (r) {
    case 0x22:
        if (!(v & 0x08u)) {
            y->lfo_count = 0;
            y->lfo_wait = 0;
            y->lfo_am = 0x7E;
            y->lfo_pm = 0;
            for (c = 0; c < YM2612_CHANNELS; c++) {
                update_frequency(y, c);
            }
        }
        break;
    case 0x27:
        write_timers(y, v, old);
        break;
    case 0x28:
        write_keys(y, v);
        break;
    case 0x2A:
        y->dac = (uint8_t)v;
        break;
    case 0x2B:
        y->dac_on = (v & 0x80u) != 0;
        break;
    default:
        break;
    }
}

/* A0h-B6h of channel `c` (`r` the first part's register). */
static void write_channel(Ym2612 *y, unsigned c, unsigned r, unsigned v)
{
    Ym2612Channel *ch = &y->ch[c];
    unsigned i;
    switch (r & 0xFCu) {
    case 0xA0:
        ch->fnum = (uint16_t)((y->latch & 7u) << 8 | v);
        ch->block = (uint8_t)((y->latch >> 3) & 7u);
        update_frequency(y, c);
        break;
    case 0xA4:
        y->latch = (uint8_t)v;
        break;
    case 0xB0:
        ch->feedback = (uint8_t)((v >> 3) & 7u);
        ch->algorithm = (uint8_t)(v & 7u);
        break;
    default:                                          /* B4h */
        ch->left = (v & 0x80u) != 0;
        ch->right = (v & 0x40u) != 0;
        ch->ams = (uint8_t)((v >> 4) & 3u);
        ch->pms = (uint8_t)(v & 7u);
        for (i = 0; i < YM2612_SLOTS; i++) {
            ch->slot[i].step = phase_step(&ch->slot[i], ch->pms, y->lfo_pm);
        }
        break;
    }
}

/* A8h-AEh: channel 3's operators' own frequencies (the first part only). */
static void write_ch3(Ym2612 *y, unsigned r, unsigned v)
{
    unsigned i = r & 3u;
    if (r >= 0xACu) {
        y->latch3 = (uint8_t)v;
        return;
    }
    y->fnum3[i] = (uint16_t)((y->latch3 & 7u) << 8 | v);
    y->block3[i] = (uint8_t)((y->latch3 >> 3) & 7u);
    update_frequency(y, CH3);
}

static void write_register(Ym2612 *y, unsigned address, unsigned v)
{
    unsigned part = address >> 8, r = address & 0xFFu, old = y->reg[address];
    unsigned c = (r & 3u) + part * 3u;
    y->reg[address] = (uint8_t)v;
    if (r < 0x30u) {
        if (part == 0) {
            write_chip(y, r, v, old);
        }
    } else if ((r & 3u) == 3u || r >= 0xB8u) {
        return;
    } else if (r < 0xA0u) {
        write_slot(y, c, (r >> 2) & 3u, (r >> 4) - 3u, v);
    } else if (r >= 0xA8u && r < 0xB0u) {
        if (part == 0) {
            write_ch3(y, r, v);
        }
    } else {
        write_channel(y, c, r, v);
    }
}

/* ---- API ---------------------------------------------------------------------------- */

void ym2612_init(Ym2612 *y, EmuSound *sound, uint64_t master_hz, unsigned divider)
{
    memset(y, 0, sizeof *y);
    y->sound = sound;
    emu_clock_init(&y->samples, master_hz, (uint64_t)SAMPLE_CLOCKS * divider, master_hz);
    y->busy_length = (EmuTime)BUSY_CLOCKS * divider;
    emu_sound_add_source(sound, update, y);
    ym2612_reset(y, 0);
}

void ym2612_reset(Ym2612 *y, EmuTime now)
{
    unsigned c, i;
    advance(y, now);
    memset(y->reg, 0, sizeof y->reg);
    memset(y->ch, 0, sizeof y->ch);
    y->address = 0;
    y->latch = y->latch3 = 0;
    memset(y->fnum3, 0, sizeof y->fnum3);
    memset(y->block3, 0, sizeof y->block3);
    y->lfo_count = 0;
    y->lfo_wait = 0;
    y->lfo_am = 0x7E;
    y->lfo_pm = 0;
    y->timer_a = y->timer_b = NEVER;
    y->status = 0;
    y->csm_on = false;
    y->dac = 0;
    y->dac_on = false;
    y->busy_until = 0;
    memset(y->filter, 0, sizeof y->filter);
    for (c = 0; c < YM2612_CHANNELS; c++) {
        Ym2612Channel *ch = &y->ch[c];
        y->reg[(c / 3u) << 8 | (0xB4u + c % 3u)] = 0xC0;
        y->filter[0].last_in += LEVEL_SCALE;                    /* at rest: each channel's 0 */
        y->filter[1].last_in += LEVEL_SCALE;
        ch->left = ch->right = true;
        for (i = 0; i < YM2612_SLOTS; i++) {
            Ym2612Slot *s = &ch->slot[i];
            s->att = ATT_MAX;
            s->state = EG_RELEASE;
            s->mul2 = 1;
            s->raw[EG_RELEASE] = 2;
        }
        update_frequency(y, c);
    }
}

void ym2612_write(Ym2612 *y, EmuTime when, unsigned port, uint8_t value)
{
    advance(y, when);
    if ((port & 1u) == 0) {
        y->address = (uint16_t)((port & 2u) << 7 | value);
        return;
    }
    y->busy_until = when + y->busy_length;
    write_register(y, y->address, value);
}

uint8_t ym2612_read(Ym2612 *y, EmuTime when)
{
    advance(y, when);
    return (uint8_t)(y->status | (when < y->busy_until ? 0x80u : 0u));
}
