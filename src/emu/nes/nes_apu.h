/*
 * emu/nes/nes_apu.h - The NES's APU, in the 2A03 and 2A07 (18 §3, D-109).
 *
 * Five channels, written at 4000h-4013h, enabled at 4015h:
 * - two pulses: a duty of 12.5, 25, 50 or 75 %, an 11-bit period counted
 *   in APU cycles (two CPU cycles), the envelope (a constant volume or a
 *   decay, looped or not), the sweep (the period moved up or down by a
 *   shift of itself each few half frames; muted below 8 or when its
 *   target passes 7FFh), the length counter;
 * - the triangle: 32 steps of 15 to 0 to 15, its period in CPU cycles,
 *   stepping while the linear counter and the length counter are not 0
 *   (its output then holds);
 * - the noise: a 15-bit shift register (a long or a short sequence), a
 *   period from the model's table, the envelope, the length counter;
 * - the DMC: 1-bit deltas from the cartridge's memory (C000h-FFFFh, the
 *   address wrapping to 8000h), read by DMA into a one-byte buffer, a
 *   7-bit level moved by 2 each output cycle (at a rate from the model's
 *   table), written directly at 4011h; looped, or an IRQ at its end.
 *
 * The frame counter (4017h) clocks the envelopes and the triangle's linear
 * counter each quarter frame, the length counters and the sweeps each
 * half frame, in four steps (and the frame IRQ on its last three cycles,
 * unless inhibited) or five (no IRQ); a write takes effect 3 or 4 CPU
 * cycles later (the APU's odd and even cycles: blargg's jitter), five
 * steps clocking at once then; a clock and a write's within 2 cycles are
 * one. A length written in the cycle the counter is clocked is ignored if
 * the clock changed it; the halt bit set there takes effect after the
 * clock (blargg's tests 10 and 11).
 *
 * Lazy: the APU runs up to a CPU cycle at each access to its registers,
 * each DMC fetch and each sound flush; the frame counter's steps, a 4017h
 * write's effect and the lengths written are events in order within their
 * cycle. What the CPU waits for comes ahead of time: nes_apu_frame_irq_at
 * and nes_apu_dmc_irq_at say when the IRQ flags are set if nothing
 * changes, nes_apu_dma_at when the DMC asks for its next byte (the machine
 * halts the CPU then, 18 §3).
 *
 * The sound: each output frame the mean of its CPU cycles, the channels'
 * steps recorded as changes of the pulses' and of the others' outputs,
 * the mixer's two curves (NESdev's, as tables in 16ths of a step) at the
 * means, high-pass filtered (18 §3). A cartridge's sound chip (the
 * expansion sound, D-111: NesApuSound) records its level's changes in the
 * same passes; its mean, low-pass filtered as the chip's output is, is
 * added to the mix. Off (headless), only what the CPU can
 * see runs: the frame counter, the length counters, the DMC.
 *
 * Times are absolute CPU cycles (the machine's slice_start + t).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_NES_NES_APU_H
#define EMU_NES_NES_APU_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define NES_APU_NEVER UINT64_MAX
#define NES_APU_SPAN  48u    /* more CPU cycles than an output frame has (34 to 38) */
#define NES_APU_MIX_STEPS 16u   /* the mixer's tables: a 16th of a step */
#define NES_APU_SQUARE 4167     /* a pulse at full volume alone, in the mix's units */

/* A pass of the sound (nes_apu.c): where a sound chip records its level's changes. */
typedef struct NesApuPass NesApuPass;

/* A cartridge's sound chip, run by the APU's passes (its `user`'s state, current up to the
 * APU's cycle). */
typedef struct NesApuSound {
    /* The CPU cycles from its state's to its next step (NES_APU_NEVER: none while nothing
     * is written). */
    uint64_t (*next)(const void *user);
    /* Its steps in the CPU cycles [start, stop), each change of its level recorded
     * (nes_apu_record), none when `pass` is NULL (the sound off: its state only). */
    void     (*steps)(void *user, NesApuPass *pass, uint64_t start, uint64_t stop);
    /* Its level now, in the mix's units (NES_APU_SQUARE: a pulse's). */
    int32_t  (*level)(const void *user);
    /* Its output's one-pole low-pass, in 65536ths an output frame (0: none). */
    uint16_t lowpass;
} NesApuSound;

/* A region's tables, in CPU cycles. */
typedef struct NesApuRates {
    uint16_t step[2][6];    /* the frame counter's steps, four and five-step modes */
    uint16_t noise[16];     /* the noise's periods */
    uint16_t dmc[16];       /* the DMC's output cycles */
} NesApuRates;

extern const NesApuRates nes_apu_ntsc;   /* the 2A03, the Dendy's too */
extern const NesApuRates nes_apu_pal;    /* the 2A07 */

typedef struct NesLength {
    uint8_t counter;
    bool    enabled;        /* 4015h's bit */
    bool    halt;
    bool    halt_next;      /* the register's bit, taken after a clock in its cycle */
    uint8_t reload;         /* a load waiting for that (0: none) ... */
    uint8_t before;         /* ... and the counter when it was written */
} NesLength;

typedef struct NesEnvelope {
    uint8_t volume;         /* the register's: the constant volume or the decay's period */
    bool    constant;
    bool    start;
    uint8_t divider, decay;
} NesEnvelope;

/* The units a cartridge's pulses share with the APU's (the MMC5's): the length counter's
 * loads (by the register's bits 3-7), the duties (a bit a step, the sequencer counting down
 * from 0), the envelope's volume and clock. */
extern const uint8_t nes_apu_lengths[32];
extern const uint8_t nes_apu_duty[4];

CORE_INLINE uint8_t nes_apu_envelope_volume(const NesEnvelope *e)
{
    return e->constant ? e->volume : e->decay;
}

void nes_apu_clock_envelope(NesEnvelope *e, bool loop);

typedef struct NesPulse {
    NesLength   length;
    NesEnvelope envelope;
    uint16_t    period;     /* 11 bits */
    uint8_t     duty;
    uint8_t     step;       /* the sequencer, 0-7 */
    bool        sweep_on, sweep_negate, sweep_reload;
    uint8_t     sweep_period, sweep_shift, sweep_divider;
    uint8_t     volume;     /* the envelope's now (0 while silent) */
    uint8_t     out;        /* the output now, 0-15 */
    uint32_t    every;      /* CPU cycles between its steps */
    uint64_t    next;       /* the sequencer's next step (NES_APU_NEVER: silent, not run) */
} NesPulse;

typedef struct NesTriangle {
    NesLength length;
    uint16_t  period;
    uint8_t   step;         /* 0-31 */
    uint8_t   linear, linear_load;
    bool      linear_control, linear_reload;
    uint8_t   out;
    /* Its part of the triangle's, noise's and DMC's sum (3 out) in half steps; its mean,
     * 3 x 7.5, while it runs above about 55 kHz (a period below 2: unheard, a level). */
    uint8_t   mix;
    uint32_t  every;
    uint64_t  next;
} NesTriangle;

typedef struct NesNoise {
    NesLength   length;
    NesEnvelope envelope;
    uint8_t     period;     /* the table's index */
    uint8_t     tap;        /* the feedback's bit: 1, or 6 in the short mode */
    uint16_t    shift;      /* 15 bits */
    uint8_t     volume;
    uint8_t     out;
    uint32_t    every;
    uint64_t    next;
} NesNoise;

typedef struct NesDmc {
    bool     irq_on, loop;
    uint8_t  rate;          /* the table's index */
    uint8_t  level;         /* 7 bits: the output */
    uint16_t start, length; /* the sample's, as 4012h and 4013h say */
    uint16_t address, remaining;
    uint8_t  buffer;
    bool     full;          /* the buffer holds a byte */
    uint8_t  shift, bits;   /* the output unit's byte and the bits left in it */
    bool     silent;
    bool     parked;        /* silent, empty, no bytes left: its timer is caught up lazily */
    uint64_t next;          /* the next output cycle (its timer reloads: RDY the next) */
    uint64_t start_at;      /* a 4015h start's delay's end, 2 or 3 cycles after the write:
                             * no DMA before (one then if the buffer is empty) */
    uint64_t request;       /* a DMA asked for and not made yet */
    uint64_t stop_at;       /* a 4015h stop's effect as its cycle starts (a put, 2 or 3 on) */
} NesDmc;

typedef struct NesApu {
    const NesApuRates *rates;
    EmuSound   *sound;
    uint32_t    cpu_div;     /* master ticks a CPU cycle */
    uint64_t    cycle;       /* run up to (not included) */
    NesPulse    pulse[2];
    NesTriangle triangle;
    NesNoise    noise;
    NesDmc      dmc;
    /* The frame counter. */
    bool        five;        /* the five-step mode */
    bool        inhibit;     /* no frame IRQ */
    uint8_t     index;       /* the next step, 0-5 */
    uint64_t    seq_start;   /* its steps are at seq_start + rates->step[five][index] */
    uint64_t    apply_at;    /* a 4017h write's taking effect (NES_APU_NEVER: none) */
    uint8_t     written;     /* that write's value, and the last (for a reset) */
    uint64_t    last_clock;  /* the last quarter or half frame's cycle */
    uint64_t    frame_irq;   /* when the frame IRQ flag was set (NES_APU_NEVER: clear) ... */
    uint64_t    frame_clear; /* ... the cycle a 4015h read clears it after (the next get's) */
    uint64_t    dmc_irq;     /* the DMC's */
    uint64_t    reload_at;   /* the length loads and halts written wait for this cycle */
    /* The sound. */
    bool        rendering;   /* the channels run (the sound is on) */
    /* The mixer: the pulses' sum (0-30) and the triangle's, noise's and DMC's (3t + 2n + d,
     * 0-202), in 16ths. */
    int16_t     pulse_mix[30 * NES_APU_MIX_STEPS + 1];
    int16_t     tnd_mix[202 * NES_APU_MIX_STEPS + 1];
    int32_t     level;       /* the mix's level: the last frame's */
    uint64_t    frame;       /* the output frame being summed ... */
    uint64_t    begin;       /* ... from this CPU cycle (the frame's, or the sound's start) */
    uint64_t    frame_end;   /* ... up to this one (not included) */
    uint64_t    end_rem;     /* the end's remainder, of end_div */
    uint64_t    end_div, end_step, end_step_rem;   /* a frame's length in CPU cycles */
    uint64_t    reciprocal[NES_APU_SPAN];          /* 2^32 / n: a frame's mean */
    uint64_t    sum_pulse;   /* the channels' outputs over the frame's cycles so far */
    uint64_t    sum_tnd;     /* (3 t + 2 n + d), in half steps */
    EmuHighPass filter;
    /* A cartridge's sound chip (NULL: none), its level summed, its low-pass's output. */
    const NesApuSound *chip;
    void       *chip_user;
    uint64_t    sum_chip;
    int32_t     chip_out;
} NesApu;

/* An APU of `rates` making its sound into `sound`; `cpu_div` master ticks a CPU cycle. */
void nes_apu_init(NesApu *apu, const NesApuRates *rates, EmuSound *sound, uint32_t cpu_div);

/* Power on at `cycle`: everything 0, the noise's register 1, as if 00h had been written to
 * 4017h `early` cycles before (at most 2; blargg: 9 to 12 before the first instruction). */
void nes_apu_power_on(NesApu *apu, uint64_t cycle, unsigned early);

/* The reset button: the channels disabled (4015h 0), the DMC's IRQ off, 4017h's last mode
 * written again `early` cycles before `cycle`. */
void nes_apu_reset(NesApu *apu, uint64_t cycle, unsigned early);

/* Register 4000h + `reg` (0-13h, 15h, 17h) written at `cycle`. */
void nes_apu_write(NesApu *apu, uint64_t cycle, unsigned reg, uint8_t value);

/* 4015h read at `cycle` (bit 5 from `bus`): the length counters, the DMC's bytes and the
 * IRQ flags; the frame IRQ's flag cleared as the next get cycle starts (an odd cycle: the
 * DMA's, nes_machine.h), so a read in a get cycle and the next both see it (AccuracyCoin).
 * nes_apu_status: the same, no effect. */
uint8_t nes_apu_read_status(NesApu *apu, uint64_t cycle, uint8_t bus);
uint8_t nes_apu_status(const NesApu *apu, uint64_t cycle, uint8_t bus);

/* When the frame IRQ's flag and the DMC's are set if nothing changes (NES_APU_NEVER); for
 * the frame's, after a clearing already asked for (a 4015h read clears it as the next get
 * cycle starts: nes_apu_frame_irq_held says when it was set and `*until` the cycle it is
 * cleared after, or NES_APU_NEVER). */
uint64_t nes_apu_frame_irq_at(const NesApu *apu);
uint64_t nes_apu_frame_irq_held(const NesApu *apu, uint64_t *until);

CORE_INLINE uint64_t nes_apu_dmc_irq_at(const NesApu *apu)
{
    return apu->dmc_irq;
}

/* When the DMC asks for its next byte (NES_APU_NEVER: it will not, unless written). */
uint64_t nes_apu_dma_at(const NesApu *apu);

/* When a 4015h write stopping the DMC takes effect, as that cycle starts (NES_APU_NEVER):
 * a DMA not halted the CPU yet is dropped, one under way ends (nes_machine.h). */
CORE_INLINE uint64_t nes_apu_dmc_stop_at(const NesApu *apu)
{
    return apu->dmc.stop_at;
}

/* The DMA's read: the address, then the byte read at `cycle` (dropped once stopped). */
CORE_INLINE uint16_t nes_apu_dma_address(const NesApu *apu)
{
    return apu->dmc.address;
}

void nes_apu_dma_done(NesApu *apu, uint64_t cycle, uint8_t value);

/* The APU up to `cycle` (the sound mixed to there). */
void nes_apu_sync(NesApu *apu, uint64_t cycle);

/* A cartridge's sound chip (NULL: none), with its state `user`, from now (the APU synced up
 * to it). */
void nes_apu_set_sound(NesApu *apu, const NesApuSound *chip, void *user);

/* From a chip's steps: its level changed by `delta` `at` cycles after the pass's start. */
void nes_apu_record(NesApuPass *pass, uint32_t at, int32_t delta);

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_APU_H */
