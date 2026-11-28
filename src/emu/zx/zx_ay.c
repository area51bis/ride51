/*
 * emu/zx/zx_ay.c - The AY-3-8912 (see zx_ay.h).
 */
#include "emu/zx/zx_ay.h"

#include <string.h>

/* Bits each register keeps (the others read 0). */
static const uint8_t MASK[16] = {
    0xFF, 0x0F, 0xFF, 0x0F, 0xFF, 0x0F, 0x1F, 0xFF,
    0x1F, 0x1F, 0x1F, 0xFF, 0xFF, 0x0F, 0xFF, 0xFF
};

/* The 16 volumes on the chip's logarithmic scale (measured from an
 * AY-3-8910's output, as fractions of the loudest: 0, 0.0100, 0.0145,
 * 0.0211, 0.0307, 0.0455, 0.0645, 0.1074, 0.1266, 0.2050, 0.2922, 0.3728,
 * 0.4925, 0.6353, 0.8056, 1), for a channel whose loudest is 6800 of
 * 32767: three channels and the beeper fit. */
static const int32_t LEVEL[16] = {
    0, 68, 98, 143, 209, 310, 439, 730, 861, 1394, 1987, 2535, 3349, 4320, 5478, 6800
};

#define REG_MIXER    ZX_AY_MIXER
#define REG_VOLUME   8
#define REG_ENV_LOW  11
#define REG_ENV_HIGH 12
#define REG_SHAPE    13
#define REG_PORT_A   ZX_AY_PORT_A

#define SHAPE_HOLD      0x01u
#define SHAPE_ALTERNATE 0x02u
#define SHAPE_ATTACK    0x04u
#define SHAPE_CONTINUE  0x08u

static const char *const STEREO_NAMES[ZX_AY_STEREO_COUNT] = { "mono", "abc", "acb" };

/* ---- Generators ---------------------------------------------------------------- */

CORE_INLINE unsigned tone_period(const ZxAy *ay, unsigned channel)
{
    unsigned p = ay->regs[channel * 2u] | ((ay->regs[channel * 2u + 1u] & 0x0Fu) << 8);
    return p != 0 ? p : 1u;
}

static void env_restart(ZxAy *ay)
{
    ay->env_count = 0;
    ay->env_step = 0;
    ay->env_holding = false;
    ay->env_attack = (ay->regs[REG_SHAPE] & SHAPE_ATTACK) != 0;
}

/* The envelope's volume now. */
CORE_INLINE unsigned env_volume(const ZxAy *ay)
{
    return ay->env_attack ? ay->env_step : 15u - ay->env_step;
}

/* The end of a ramp: hold, or ramp again (the other way if alternating). */
static void env_ramp_end(ZxAy *ay)
{
    uint8_t shape = ay->regs[REG_SHAPE];
    if (!(shape & SHAPE_CONTINUE)) {
        ay->env_holding = true;               /* at 0 */
        ay->env_attack = false;
        ay->env_step = 15;
    } else if (shape & SHAPE_HOLD) {
        bool high = ((shape & SHAPE_ATTACK) != 0) != ((shape & SHAPE_ALTERNATE) != 0);
        ay->env_holding = true;
        ay->env_attack = high;
        ay->env_step = 15;
    } else {
        if (shape & SHAPE_ALTERNATE) {
            ay->env_attack = !ay->env_attack;
        }
        ay->env_step = 0;
    }
}

/* Noise and envelope: every second step of the generators. */
static void slow_step(ZxAy *ay)
{
    unsigned noise = ay->regs[6] & 0x1Fu, env;
    if (++ay->noise_count >= (noise != 0 ? noise : 1u)) {
        uint32_t l = ay->noise_lfsr;
        ay->noise_count = 0;
        l = (l >> 1) | (((l ^ (l >> 3)) & 1u) << 16);
        ay->noise_lfsr = l;
        ay->noise_out = (uint8_t)(l & 1u);
    }
    if (ay->env_holding) {
        return;
    }
    env = ay->regs[REG_ENV_LOW] | (ay->regs[REG_ENV_HIGH] << 8);
    if (++ay->env_count >= (env != 0 ? env : 1u)) {
        ay->env_count = 0;
        if (ay->env_step == 15) {
            env_ramp_end(ay);
        } else {
            ay->env_step++;
        }
    }
}

/* A channel's level now. */
CORE_INLINE int32_t channel_level(const ZxAy *ay, unsigned c)
{
    uint8_t mixer = ay->regs[REG_MIXER], volume = ay->regs[REG_VOLUME + c];
    unsigned tone = ay->tone_out[c] | ((mixer >> c) & 1u);
    unsigned noise = ay->noise_out | ((mixer >> (3u + c)) & 1u);
    if (!(tone & noise)) {
        return 0;
    }
    return LEVEL[(volume & 0x10u) ? env_volume(ay) : (volume & 0x0Fu)];
}

/* `count` steps, their levels added to the sums. */
static void run_steps(ZxAy *ay, uint64_t count)
{
    unsigned periods[3], c;
    int64_t left = 0, right = 0;
    uint64_t i;
    for (c = 0; c < 3; c++) {
        periods[c] = tone_period(ay, c);
    }
    for (i = 0; i < count; i++) {
        int32_t a, b, cc;
        for (c = 0; c < 3; c++) {
            if (++ay->tone_count[c] >= periods[c]) {
                ay->tone_count[c] = 0;
                ay->tone_out[c] ^= 1u;
            }
        }
        ay->prescale ^= 1u;
        if (ay->prescale == 0) {
            slow_step(ay);
        }
        a = channel_level(ay, 0);
        b = channel_level(ay, 1);
        cc = channel_level(ay, 2);
        switch (ay->stereo) {
        case ZX_AY_ABC: left += 2 * a + b; right += 2 * cc + b; break;
        case ZX_AY_ACB: left += 2 * a + cc; right += 2 * b + cc; break;
        default:        left += a + b + cc; right += a + b + cc; break;
        }
    }
    ay->sum[0] += left;
    ay->sum[1] += right;
    ay->summed += (uint32_t)count;
}

/* Silent with nothing that changes by itself: no volume, no envelope. */
static bool quiet(const ZxAy *ay)
{
    return ((ay->regs[REG_VOLUME] | ay->regs[REG_VOLUME + 1] | ay->regs[REG_VOLUME + 2]) &
            0x1Fu) == 0;
}

/* ---- Output -------------------------------------------------------------------- */

static void emit_frame(ZxAy *ay)
{
    int32_t *mix = emu_sound_at(ay->sound, ay->frame);
    unsigned side;
    for (side = 0; side < 2; side++) {
        int64_t steps = (int64_t)ay->summed * ay->share;
        int32_t level = steps != 0 ? (int32_t)(ay->sum[side] / steps) : 0;
        mix[side] += emu_high_pass(&ay->filter[side], level);
        ay->sum[side] = 0;
    }
    ay->summed = 0;
    ay->frame++;
}

/* Runs the generators up to master time `to`, mixing every frame done. */
static void advance(ZxAy *ay, EmuTime to)
{
    EmuSound *sound = ay->sound;
    uint64_t target = emu_clock_ticks(&ay->steps, to);
    if (!emu_sound_on(sound)) {
        ay->step = CORE_MAX(ay->step, target);
        ay->frame = emu_clock_ticks(&sound->clock, to);
        ay->sum[0] = ay->sum[1] = 0;
        ay->summed = 0;
        return;
    }
    if (ay->frame < sound->base) {
        ay->frame = sound->base;
        ay->sum[0] = ay->sum[1] = 0;
        ay->summed = 0;
    }
    while (ay->step < target) {
        uint64_t frame_end = emu_clock_ticks(&ay->steps,
                                             emu_clock_time(&sound->clock, ay->frame + 1));
        uint64_t until = CORE_MIN(target, frame_end);
        if (until > ay->step) {
            if (quiet(ay) && emu_high_pass_at_rest(&ay->filter[0], 0) &&
                emu_high_pass_at_rest(&ay->filter[1], 0)) {
                ay->summed += (uint32_t)(until - ay->step);   /* silence */
            } else {
                run_steps(ay, until - ay->step);
            }
            ay->step = until;
        }
        if (ay->step >= frame_end) {
            emit_frame(ay);
        }
    }
}

static void update(void *user, uint64_t frame)
{
    ZxAy *ay = (ZxAy *)user;
    advance(ay, emu_clock_time(&ay->sound->clock, frame));
}

/* ---- API ------------------------------------------------------------------------ */

void zx_ay_init(ZxAy *ay, EmuSound *sound, uint32_t clock_hz, uint64_t master_hz,
                unsigned share)
{
    memset(ay, 0, sizeof *ay);
    ay->sound = sound;
    ay->share = (uint8_t)share;
    emu_clock_init(&ay->steps, clock_hz, 8, master_hz);
    emu_sound_add_source(sound, update, ay);
    zx_ay_reset(ay, 0);
}

void zx_ay_reset(ZxAy *ay, EmuTime now)
{
    unsigned c;
    advance(ay, now);
    memset(ay->regs, 0, sizeof ay->regs);
    ay->selected = 0;
    for (c = 0; c < 3; c++) {
        ay->tone_count[c] = 0;
        ay->tone_out[c] = 0;
    }
    ay->noise_count = 0;
    ay->noise_lfsr = 1;
    ay->noise_out = 1;
    env_restart(ay);
}

void zx_ay_select(ZxAy *ay, uint8_t value)
{
    ay->selected = value;        /* above 15: no register (writes and reads go nowhere) */
}

uint8_t zx_ay_port_a(const ZxAy *ay)
{
    return (ay->regs[REG_MIXER] & 0x40u) ? ay->regs[REG_PORT_A] : 0xFFu;
}

uint8_t zx_ay_reg(const ZxAy *ay, unsigned index)
{
    if (index >= 16) {
        return 0xFF;
    }
    if (index == REG_PORT_A) {
        return zx_ay_port_a(ay);
    }
    return ay->regs[index] & MASK[index];
}

uint8_t zx_ay_read(const ZxAy *ay)
{
    return zx_ay_reg(ay, ay->selected);
}

void zx_ay_set_reg(ZxAy *ay, EmuTime when, unsigned index, uint8_t value)
{
    if (index >= 16) {
        return;
    }
    advance(ay, when);
    ay->regs[index] = value;
    if (index == REG_SHAPE) {
        env_restart(ay);
    }
}

void zx_ay_write(ZxAy *ay, EmuTime when, uint8_t value)
{
    zx_ay_set_reg(ay, when, ay->selected, value);
}

void zx_ay_set_stereo(ZxAy *ay, EmuTime when, ZxAyStereo stereo)
{
    advance(ay, when);
    ay->stereo = stereo;
}

const char *zx_ay_stereo_name(ZxAyStereo stereo)
{
    return (unsigned)stereo < ZX_AY_STEREO_COUNT ? STEREO_NAMES[stereo] : "";
}

bool zx_ay_stereo_of(const char *name, ZxAyStereo *stereo)
{
    unsigned i;
    for (i = 0; i < ZX_AY_STEREO_COUNT; i++) {
        if (strcmp(STEREO_NAMES[i], name) == 0) {
            *stereo = (ZxAyStereo)i;
            return true;
        }
    }
    return false;
}
