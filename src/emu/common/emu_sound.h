/*
 * emu/common/emu_sound.h - A machine's sound, made in emulated time (02 §7,
 * 07 §6; D-049 step 3).
 *
 * Every sound device (sources) adds its samples into the machine's mix at
 * the frames of emulated time they belong to: a device renders up to the
 * current time before anything that changes its sound, and the machine
 * flushes at the end of each run, when every source renders up to then
 * and the mixed frames go to a ring a host audio thread reads. A device's
 * sound depends only on emulated time, never on the host.
 *
 * Frames are stereo, at a fixed rate (48000 Hz for every machine); the
 * host's audio thread adapts to its device (D-006).
 *
 * Off by default: while off, sources make nothing and cost nothing (the
 * headless runs, tests that do not listen).
 *
 * Thread-safety: everything on the machine's thread, except emu_sound_read
 * (the host's audio thread). Ownership: the sound owns its buffers.
 */
#ifndef EMU_COMMON_EMU_SOUND_H
#define EMU_COMMON_EMU_SOUND_H

#include "core/ring.h"
#include "emu/common/emu_sched.h"

CORE_EXTERN_C_BEGIN

#define EMU_SOUND_RATE    48000u
#define EMU_SOUND_SOURCES 8

typedef void (*EmuSoundUpdate)(void *user, uint64_t frame);

typedef struct EmuSoundSource {
    EmuSoundUpdate update;   /* renders the source up to `frame` (not included) */
    void          *user;
} EmuSoundSource;

typedef struct EmuSound {
    EmuClock       clock;          /* frames of the master clock */
    EmuSched      *sched;
    bool           on;
    int32_t       *mix;            /* left, right of frames [base, base + capacity) */
    size_t         capacity;
    uint64_t       base;
    EmuSoundSource sources[EMU_SOUND_SOURCES];
    unsigned       source_count;
    CoreRing       out;            /* int16 left, right frames for the host */
    uint64_t       dropped;        /* frames the host did not take in time */
    int32_t        low_pass;       /* the machine's low-pass: its coefficient (of 32768), 0 none */
    int32_t        low_state[2];   /* its outputs, left and right, times 256 */
} EmuSound;

void emu_sound_init(EmuSound *sound, EmuSched *sched, uint64_t master_hz);
void emu_sound_fini(EmuSound *sound);

void emu_sound_add_source(EmuSound *sound, EmuSoundUpdate update, void *user);

/* The machine's analog low-pass, one pole at `hz` (0: none), on the mix as it is
 * flushed: y += (x - y) * w / (rate + w), w = 2 pi hz. */
void emu_sound_set_low_pass(EmuSound *sound, unsigned hz);

/* Turns making sound on or off (from the current frame). */
void emu_sound_set_on(EmuSound *sound, bool on);

CORE_INLINE bool emu_sound_on(const EmuSound *sound)
{
    return sound->on;
}

/* The frame emulated time is in now. */
CORE_INLINE uint64_t emu_sound_frame(const EmuSound *sound)
{
    return emu_clock_ticks(&sound->clock, emu_sched_now(sound->sched));
}

/* Where frame `frame` (>= the last flush) is mixed: left, right. */
int32_t *emu_sound_at(EmuSound *sound, uint64_t frame);

/* Every source up to now; the frames to the ring (frames that do not fit
 * are dropped and counted). */
void emu_sound_flush(EmuSound *sound);

/* The host's audio thread: up to `count` frames (left, right). */
size_t emu_sound_read(EmuSound *sound, int16_t *frames, size_t count);

/* Frames waiting for the host. */
CORE_INLINE size_t emu_sound_waiting(const EmuSound *sound)
{
    return core_ring_count(&sound->out);
}

/* A high-pass filter of one pole at about 25 Hz (at EMU_SOUND_RATE): the
 * steady level taken away, as a speaker's coupling does. */
#define EMU_HIGH_PASS_POLE 32604   /* of 32768 */

typedef struct EmuHighPass {
    int32_t last_in, last_out;
} EmuHighPass;

CORE_INLINE int32_t emu_high_pass(EmuHighPass *filter, int32_t in)
{
    int32_t out = in - filter->last_in + filter->last_out * EMU_HIGH_PASS_POLE / 32768;
    filter->last_in = in;
    filter->last_out = out;
    return out;
}

/* True when the filter's output is silence and stays so for input `in`. */
CORE_INLINE bool emu_high_pass_at_rest(const EmuHighPass *filter, int32_t in)
{
    return filter->last_out == 0 && filter->last_in == in;
}

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_SOUND_H */
