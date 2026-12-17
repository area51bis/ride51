/*
 * emu/gb/gb_apu.h - The Game Boy's APU (23 §6, D-147).
 *
 * Four channels, written at FF10h-FF26h, their sound at FF30h-FF3Fh:
 * - two pulses (the first with the sweep): a duty of 12.5, 25, 50 or 75 %
 *   stepped each (2048 - frequency) * 4 dots, the envelope, the length
 *   counter (64);
 * - the wave: 32 4-bit samples in wave RAM, one each (2048 - frequency) * 2
 *   dots, the first after a trigger the second (its reload 6 dots longer),
 *   at a volume of 100, 50, 25 or 0 %; the length counter (256);
 * - the noise: a 15-bit shift register (or 7) stepped each divisor << shift
 *   dots (never with a shift of 14 or 15), the envelope, the length counter.
 * A channel is on from its trigger till its length ends, its sweep
 * overflows or its DAC is switched off (NRx2's top five bits, NR30's bit 7);
 * NR52 reads which are on.
 *
 * The frame sequencer steps at each fall of DIV's bit 4 (the counter's bit
 * 12, gb_timer.h; a DIV write that clears it set is a fall): the lengths at
 * steps 0, 2, 4, 6, the sweep at 2 and 6, the envelopes at 7. A length
 * enabled while the next step does not clock lengths counts once at once,
 * and a trigger then of a length at 0 makes it 63 (255); a trigger before
 * step 7 delays the envelope a step. The sweep: its shadow frequency, the
 * overflow checked at the trigger and twice each clock, the negate mode's
 * quirk (a channel that subtracted is switched off when NR10's negate is
 * cleared).
 *
 * NR52's bit 7 switches the APU off: FF10h-FF25h cleared and read-only
 * (but the lengths, NR11's, NR21's, NR31's and NR41's low bits, kept and
 * writable on the DMG), the frame sequencer stopped (from step 0 when
 * switched on again). The DMG's wave RAM, while the wave channel plays, is
 * reached only in the dot its sample is read (the byte read then; FFh and
 * writes lost otherwise), and a trigger just before its read copies the
 * bytes the read was at over the first four.
 *
 * The Color's: the lengths cleared to their full count as NR52 switches it
 * on or off (and not writable while off); wave RAM, while playing, reads
 * and writes the byte the channel last read (no corruption); PCM12 and
 * PCM34 (FF76h, FF77h) read the channels' outputs; in double speed the
 * frame sequencer follows DIV's bit 5 (its rate unchanged).
 *
 * Read masks (unused and write-only bits read 1) as blargg's measurements.
 * Sources: Pan Docs' Audio pages; blargg's dmg_sound tests and their notes.
 *
 * The sound: each output frame (48000 a second) is the mean of its dots,
 * rendered in spans between the channels' changes; each channel's DAC
 * centers its 0-15 (off: silent), NR51 pans and NR50 scales (1-8) each
 * side, the DMG's capacitor takes the steady level away (emu_high_pass).
 * Off (headless), the channels' timers are counted, not stepped.
 *
 * Lazy: it runs up to each register's access, each DIV write and each
 * flush of the sound. Time is EmuTime's dots.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_GB_GB_APU_H
#define EMU_GB_GB_APU_H

#include "emu/common/emu_sound.h"
#include "emu/gb/gb_timer.h"

CORE_EXTERN_C_BEGIN

#define GB_APU_REGS     0x30u      /* FF10h-FF3Fh */
#define GB_APU_CHANNELS 4u
#define GB_WAVE_SIZE    16u

enum { GB_PULSE1, GB_PULSE2, GB_WAVE, GB_NOISE };

typedef struct GbChannel {
    bool     on;             /* NR52's bit */
    uint16_t length;         /* the length counter */
    uint8_t  volume;         /* the envelope's volume (0-15) */
    uint8_t  env_timer;      /* its steps to the next change */
    bool     env_on;
    uint8_t  step;           /* the pulse's duty step (0-7), the wave's sample (0-31) */
    uint32_t delay;          /* dots to its timer's next expiry */
} GbChannel;

typedef struct GbApu {
    EmuSound      *sound;
    const GbTimer *timer;     /* DIV's bit 4: the frame sequencer */
    uint8_t        reg[0x17]; /* FF10h-FF26h as written */
    uint8_t        wave[GB_WAVE_SIZE];
    GbChannel      ch[GB_APU_CHANNELS];
    uint16_t       sweep_freq;   /* the sweep's shadow frequency */
    uint8_t        sweep_timer;
    bool           sweep_on, sweep_neg;   /* NR10 asks for it; it subtracted */
    uint8_t        sample;       /* the wave's last sample read */
    EmuTime        wave_at;      /* ... and when */
    uint16_t       lfsr;         /* the noise's shift register */
    bool           color;        /* the Color's APU */
    uint8_t        seq_bit;      /* the counter's bit the sequencer follows (12, 13) */
    uint8_t        seq;          /* the frame sequencer's next step */
    EmuTime        seq_at;       /* ... and when (EMU_TIME_NEVER: to be found) */
    EmuTime        synced;
    /* output */
    uint64_t       frame;        /* the output frame being summed */
    int64_t        sum[2];       /* left, right */
    uint32_t       summed;
    EmuHighPass    filter[2];
} GbApu;

/* Its sound into `sound`; the frame sequencer on `timer`'s counter. */
void gb_apu_init(GbApu *apu, EmuSound *sound, const GbTimer *timer);

/* Power on at `now`, a Color's (`color`) or not: off and cleared; `booted`: as the boot ROMs
 * leave it (switched on, the pulse's chime written and faded out, NR50 77h, NR51 F3h). */
void gb_apu_power_on(GbApu *apu, bool color, bool booted, EmuTime now);

/* The Color's double speed (`fast`) from `now`: the sequencer on DIV's bit 5. */
void gb_apu_set_double(GbApu *apu, bool fast, EmuTime now);

/* The Color's PCM12 (0) and PCM34 (1) at `now`: two channels' outputs, a nibble each. */
uint8_t gb_apu_read_pcm(GbApu *apu, unsigned which, EmuTime now);

/* FF10h-FF3Fh by offset (0-2Fh) at `now`. */
uint8_t gb_apu_read(GbApu *apu, unsigned reg, EmuTime now);
void    gb_apu_write(GbApu *apu, unsigned reg, uint8_t value, EmuTime now);

/* DIV written at `now`, before the counter is cleared: its bit 4's fall is a step. */
void gb_apu_div_write(GbApu *apu, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_APU_H */
