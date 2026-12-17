/*
 * emu/snes/snes_apu.c - The SNES's APU (snes_apu.h).
 */
#include "emu/snes/snes_apu.h"

#include <string.h>

const char snes_apu_ipl_sha1s[] = "97e352553e94242ae823547cd853eecda55c20f0";

/* snes_ipl.s assembled (test_z51's z51_asm checks it). */
const uint8_t snes_apu_ipl_own[SNES_APU_IPL_SIZE] = {
    0xCD, 0xEF, 0xBD, 0xE8, 0x00, 0xC6, 0x1D, 0xD0, 0xFC, 0x8F, 0xAA, 0xF4, 0x8F, 0xBB, 0xF5, 0x78,
    0xCC, 0xF4, 0xD0, 0xFB, 0xBA, 0xF6, 0xDA, 0x00, 0xBA, 0xF4, 0xC4, 0xF4, 0xDD, 0xD0, 0x03, 0x1F,
    0x00, 0x00, 0xEB, 0xF4, 0xD0, 0xFC, 0x7E, 0xF4, 0xD0, 0x0B, 0xE4, 0xF5, 0xCB, 0xF4, 0xD7, 0x00,
    0xFC, 0xD0, 0xF3, 0xAB, 0x01, 0x10, 0xEF, 0x7E, 0xF4, 0x10, 0xEB, 0x2F, 0xD7, 0x00, 0xC0, 0xFF
};

#define SAMPLE_CLOCKS 64u   /* the DSP's sample, in the APU's clocks */
#define STEP_CLOCKS   2u    /* a DSP step: an SPC700 cycle at full speed */

/* An access's length by TEST's wait states (the last two as the chip's glitch makes them:
 * 10 and 20 clocks for 8 and 16). */
static const uint8_t WAIT_CLOCKS[4] = { 2, 4, 10, 20 };

static uint64_t now_clock(const SnesApu *apu)
{
    return apu->base + apu->smp.t;
}

/* ---- The DSP and its sound -------------------------------------------------------- */

/* The DSP's held sample into the sound up to `pos` (1/128 of a frame). */
static void mix_until(SnesApu *apu, uint64_t pos)
{
    EmuSound *sound = apu->sound;
    uint64_t from = apu->mixed, base;
    if (pos <= from) {
        return;
    }
    apu->mixed = pos;
    if (!emu_sound_on(sound) || (apu->level[0] == 0 && apu->level[1] == 0)) {
        return;
    }
    base = sound->base << 7;
    from = from > base ? from : base;
    while (from < pos) {
        uint64_t frame = from >> 7, end = (frame + 1u) << 7;
        int32_t *mix = emu_sound_at(sound, frame);
        end = end < pos ? end : pos;
        mix[0] += (int32_t)((int64_t)apu->level[0] * (int64_t)(end - from) / 128);
        mix[1] += (int32_t)((int64_t)apu->level[1] * (int64_t)(end - from) / 128);
        from = end;
    }
}

static void on_sample(void *user, int16_t left, int16_t right)
{
    SnesApu *apu = (SnesApu *)user;
    uint64_t at = apu->dsp_at + (uint64_t)(apu->dsp.ran + 1u) * STEP_CLOCKS;
    mix_until(apu, at * 3u);
    apu->level[0] = left;
    apu->level[1] = right;
}

static void on_sound(void *user, uint64_t frame)
{
    mix_until((SnesApu *)user, frame << 7);
}

static void dsp_catch_up(SnesApu *apu)
{
    uint64_t now = now_clock(apu);
    if (now >= apu->dsp_at + STEP_CLOCKS) {
        unsigned steps = (unsigned)((now - apu->dsp_at) / STEP_CLOCKS);
        sdsp_run(&apu->dsp, steps);
        apu->dsp_at += (uint64_t)steps * STEP_CLOCKS;
    }
}

/* ---- Timers ------------------------------------------------------------------------ */

static bool timers_gate(const SnesApu *apu)
{
    return apu->timers_enable && !apu->timers_disable;
}

/* `edges` falls of a timer's input: its stage 2 counted up to the target, stage 3 then. */
static void timer_count(SnesApuTimer *tm, uint64_t edges)
{
    uint64_t to_match;
    unsigned target = tm->target != 0 ? tm->target : 256u;
    if (!tm->enable || edges == 0) {
        return;
    }
    to_match = ((tm->target - tm->stage2 - 1u) & 255u) + 1u;
    if (edges < to_match) {
        tm->stage2 = (tm->stage2 + (unsigned)edges) & 255u;
        return;
    }
    edges -= to_match;
    tm->stage3 = (unsigned)(tm->stage3 + 1u + edges / target) & 15u;
    tm->stage2 = (unsigned)(edges % target);
}

static void timers_update(SnesApu *apu)
{
    uint64_t now = now_clock(apu);
    unsigned i;
    if (timers_gate(apu)) {
        for (i = 0; i < 3u; i++) {
            SnesApuTimer *tm = &apu->timer[i];
            timer_count(tm, now / tm->period - apu->timers_at / tm->period);
        }
    }
    apu->timers_at = now;
}

/* ---- The S-SMP's bus ---------------------------------------------------------------- */

/* Which pages go through the bus: the registers and the IPL ROM, or every page while
 * TEST makes the RAM's or the internal accesses' timing differ. */
static void update_traps(SnesApu *apu)
{
    Spc700 *c = &apu->smp;
    bool all = apu->ram_disable || !apu->ram_writable || apu->internal_ws != apu->external_ws;
    memset(c->trap_read, all ? SPC700_TRAP_PAGE : SPC700_TRAP_NONE, sizeof c->trap_read);
    memset(c->trap_write, all ? SPC700_TRAP_PAGE : SPC700_TRAP_NONE, sizeof c->trap_write);
    if (!all) {
        c->trap_read[0x00] = SPC700_TRAP_IO;
        c->trap_write[0x00] = SPC700_TRAP_IO;
        c->trap_read[0xFF] = apu->ipl_on ? SPC700_TRAP_ROM : SPC700_TRAP_NONE;
    }
    c->ram_cycle = WAIT_CLOCKS[apu->external_ws];
    c->idle_cycle = WAIT_CLOCKS[apu->internal_ws];
}

static bool internal(const SnesApu *apu, uint16_t address)
{
    return (address & 0xFFF0u) == 0x00F0u || (address >= 0xFFC0u && apu->ipl_on);
}

static uint8_t io_read(SnesApu *apu, uint16_t address)
{
    unsigned v;
    switch (address & 15u) {
    case 0x2: return (uint8_t)apu->dsp_address;
    case 0x3:
        dsp_catch_up(apu);
        return sdsp_read(&apu->dsp, apu->dsp_address);
    case 0x8: case 0x9: return apu->aux[address & 1u];
    case 0xD: case 0xE: case 0xF:
        timers_update(apu);
        v = apu->timer[(address & 15u) - 0xDu].stage3;
        apu->timer[(address & 15u) - 0xDu].stage3 = 0;
        return (uint8_t)v;
    default: return 0;   /* TEST, CONTROL and the targets: write-only */
    }
}

static void write_test(SnesApu *apu, uint8_t value)
{
    bool gate = timers_gate(apu);
    unsigned i;
    if (apu->smp.r.psw & SPC700_FLAG_P) {
        return;   /* written only with P clear */
    }
    timers_update(apu);
    apu->timers_disable = (value & 1u) != 0;
    apu->ram_writable = (value & 2u) != 0;
    apu->ram_disable = (value & 4u) != 0;
    apu->timers_enable = (value & 8u) != 0;
    apu->external_ws = (value >> 4) & 3u;
    apu->internal_ws = value >> 6;
    if (gate && !timers_gate(apu)) {   /* the inputs forced low: a fall where they were high */
        for (i = 0; i < 3u; i++) {
            SnesApuTimer *tm = &apu->timer[i];
            if ((apu->timers_at / (tm->period / 2u)) & 1u) {
                timer_count(tm, 1);
            }
        }
    }
    update_traps(apu);
}

static void write_control(SnesApu *apu, uint8_t value)
{
    unsigned i;
    timers_update(apu);
    for (i = 0; i < 3u; i++) {
        bool on = ((value >> i) & 1u) != 0;
        if (on && !apu->timer[i].enable) {   /* restarted */
            apu->timer[i].stage2 = 0;
            apu->timer[i].stage3 = 0;
        }
        apu->timer[i].enable = on;
    }
    if (value & 0x10u) {
        apu->from_cpu[0] = apu->from_cpu[1] = 0;
    }
    if (value & 0x20u) {
        apu->from_cpu[2] = apu->from_cpu[3] = 0;
    }
    apu->ipl_on = (value & 0x80u) != 0;
    update_traps(apu);
}

static void io_write(SnesApu *apu, uint16_t address, uint8_t value)
{
    switch (address & 15u) {
    case 0x0: write_test(apu, value); break;
    case 0x1: write_control(apu, value); break;
    case 0x2: apu->dsp_address = value; break;
    case 0x3:
        dsp_catch_up(apu);
        sdsp_write(&apu->dsp, apu->dsp_address, value);
        break;
    case 0x4: case 0x5: case 0x6: case 0x7: apu->to_cpu[address & 3u] = value; break;
    case 0x8: case 0x9: apu->aux[address & 1u] = value; break;
    case 0xA: case 0xB: case 0xC:
        timers_update(apu);
        apu->timer[(address & 15u) - 0xAu].target = value;
        break;
    default: break;   /* the counters: read-only */
    }
}

static uint8_t on_read(void *user, Spc700 *c, uint16_t address)
{
    SnesApu *apu = (SnesApu *)user;
    if ((address & 0xFFF0u) == 0x00F0u) {
        unsigned length = WAIT_CLOCKS[apu->internal_ws];
        uint8_t v;
        if (address >= 0xF4u && address <= 0xF7u) {   /* the ports: read mid-cycle */
            c->t += length / 2u;
            v = apu->from_cpu[address & 3u];
            c->t += length - length / 2u;
            return v;
        }
        c->t += length;
        return io_read(apu, address);
    }
    if (address >= 0xFFC0u && apu->ipl_on) {
        c->t += WAIT_CLOCKS[apu->internal_ws];
        return apu->ipl[address & 63u];
    }
    c->t += WAIT_CLOCKS[apu->external_ws];
    return apu->ram_disable ? 0x5A : apu->ram[address];
}

static void on_write(void *user, Spc700 *c, uint16_t address, uint8_t value)
{
    SnesApu *apu = (SnesApu *)user;
    c->t += WAIT_CLOCKS[internal(apu, address) ? apu->internal_ws : apu->external_ws];
    if (apu->ram_writable && !apu->ram_disable) {   /* the registers' RAM too, and the ROM's */
        apu->ram[address] = value;
    }
    if ((address & 0xFFF0u) == 0x00F0u) {
        io_write(apu, address, value);
    }
}

/* ---- API --------------------------------------------------------------------------- */

void snes_apu_init(SnesApu *apu, EmuSound *sound, uint64_t master_hz)
{
    static const Spc700Bus BUS = { NULL, on_read, on_write };
    Spc700Bus bus = BUS;
    memset(apu, 0, sizeof *apu);
    memcpy(apu->ipl, snes_apu_ipl_own, SNES_APU_IPL_SIZE);
    bus.user = apu;
    spc700_init(&apu->smp, &bus, apu->ram);
    sdsp_init(&apu->dsp, apu->ram, on_sample, apu);
    emu_clock_init(&apu->clock, SNES_APU_HZ, 1, master_hz);
    apu->sound = sound;
    apu->timer[0].period = 256;
    apu->timer[1].period = 256;
    apu->timer[2].period = 32;
    emu_sound_add_source(sound, on_sound, apu);
}

void snes_apu_set_ipl(SnesApu *apu, const uint8_t ipl[SNES_APU_IPL_SIZE])
{
    memcpy(apu->ipl, ipl, SNES_APU_IPL_SIZE);
}

void snes_apu_power_on(SnesApu *apu, EmuTime now)
{
    memset(apu->ram, 0, sizeof apu->ram);
    sdsp_init(&apu->dsp, apu->ram, on_sample, apu);
    apu->smp.r.a = apu->smp.r.x = apu->smp.r.y = 0;
    apu->smp.r.sp = 0xEF;
    apu->smp.r.psw = SPC700_FLAG_Z;
    snes_apu_reset(apu, now);
}

void snes_apu_reset(SnesApu *apu, EmuTime now)
{
    unsigned i;
    snes_apu_catch_up(apu, now);
    apu->ipl_on = true;
    apu->timers_disable = false;
    apu->ram_writable = true;
    apu->ram_disable = false;
    apu->timers_enable = true;
    apu->external_ws = apu->internal_ws = 0;
    apu->dsp_address = 0;
    memset(apu->from_cpu, 0, sizeof apu->from_cpu);
    memset(apu->to_cpu, 0, sizeof apu->to_cpu);
    memset(apu->aux, 0, sizeof apu->aux);
    for (i = 0; i < 3u; i++) {
        apu->timer[i].target = 0;
        apu->timer[i].stage2 = 0;
        apu->timer[i].stage3 = 0;
        apu->timer[i].enable = false;
    }
    update_traps(apu);
    sdsp_reset(&apu->dsp);
    apu->dsp_at = now_clock(apu);
    spc700_reset(&apu->smp);
}

void snes_apu_catch_up(SnesApu *apu, EmuTime now)
{
    uint64_t target = emu_clock_ticks(&apu->clock, now);
    Spc700 *c = &apu->smp;
    while (apu->base + c->t < target) {   /* a sample at a time, the DSP behind it */
        uint64_t end = apu->base + c->t + SAMPLE_CLOCKS;
        spc700_run(c, (uint32_t)((end < target ? end : target) - apu->base));
        dsp_catch_up(apu);
    }
    apu->base += c->t;
    c->t = 0;
}

uint8_t snes_apu_port_read(SnesApu *apu, unsigned port, EmuTime now)
{
    snes_apu_catch_up(apu, now);
    return apu->to_cpu[port & 3u];
}

void snes_apu_port_write(SnesApu *apu, unsigned port, uint8_t value, EmuTime now)
{
    snes_apu_catch_up(apu, now);
    apu->from_cpu[port & 3u] = value;
}
