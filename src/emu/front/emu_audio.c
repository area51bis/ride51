/*
 * emu/front/emu_audio.c - The machine's sound to the host's audio device
 * (02 §7, D-006, D-010; see emu_front.h).
 *
 * The device's thread pulls frames from the machine's ring (emu_sound) and
 * keeps the ring near a target fill by playing it a little faster or
 * slower (at most 0.5%, linear interpolation), so the emulator's clock and
 * the device's do not drift apart into gaps or delay. If the ring runs
 * dry the last frame is held; if it is far too full (after a pause of the
 * host) the excess is dropped at once.
 *
 * Without an audio library or device the program carries on silent.
 */
#include "emu/front/emu_front.h"

#include "core/alloc.h"
#include "plat/audio.h"

#include <stdio.h>
#include <string.h>

#define LATENCY_MS   40
#define TARGET       (EMU_SOUND_RATE * 60u / 1000u)   /* frames waiting */
#define MAX_SKEW     0.005

struct EmuAudio {
    PlatAudio *device;
    EmuSound  *sound;
    double     pos;          /* between prev (0) and next (1) */
    int16_t    prev[2], next[2];
};

/* The next input frame into `next`; false if the ring is dry. */
static bool take(EmuAudio *a)
{
    int16_t frame[2];
    if (emu_sound_read(a->sound, frame, 1) == 0) {
        return false;
    }
    memcpy(a->prev, a->next, sizeof(a->prev));
    memcpy(a->next, frame, sizeof(a->next));
    return true;
}

static void fill(int16_t *out, size_t frames, void *user)
{
    EmuAudio *a = (EmuAudio *)user;
    size_t waiting = emu_sound_waiting(a->sound), i;
    double skew = ((double)waiting - TARGET) / TARGET * MAX_SKEW, step;
    if (waiting > TARGET * 4) {   /* far behind: drop to the target */
        int16_t scrap[256 * 2];
        size_t drop = waiting - TARGET;
        while (drop > 0) {
            size_t n = emu_sound_read(a->sound, scrap, drop < 256 ? drop : 256);
            if (n == 0) {
                break;
            }
            drop -= n;
        }
        skew = 0;
    }
    skew = skew > MAX_SKEW ? MAX_SKEW : skew < -MAX_SKEW ? -MAX_SKEW : skew;
    step = 1.0 + skew;
    for (i = 0; i < frames; i++) {
        unsigned c;
        while (a->pos >= 1.0) {
            if (!take(a)) {
                memcpy(a->prev, a->next, sizeof(a->prev));   /* dry: hold */
                a->pos = 0.0;
                break;
            }
            a->pos -= 1.0;
        }
        for (c = 0; c < 2; c++) {
            out[i * 2 + c] = (int16_t)(a->prev[c] + (a->next[c] - a->prev[c]) * a->pos);
        }
        a->pos += step;
    }
}

EmuAudio *emu_audio_open(EmuSound *sound, const char *program)
{
    PlatAudioDesc desc;
    CoreError err;
    EmuAudio *a = CORE_NEW(EmuAudio);
    a->sound = sound;
    memset(&desc, 0, sizeof(desc));
    desc.sample_rate = EMU_SOUND_RATE;
    desc.channels = 2;
    desc.latency_ms = LATENCY_MS;
    desc.name = program;
    emu_sound_set_on(sound, true);
    a->device = plat_audio_open(&desc, fill, a, &err);
    if (a->device == NULL) {
        fprintf(stderr, "%s: no sound: %s\n", program, err.message);
        emu_sound_set_on(sound, false);
        core_free(a);
        return NULL;
    }
    return a;
}

void emu_audio_close(EmuAudio *a)
{
    if (a == NULL) {
        return;
    }
    plat_audio_close(a->device);   /* its thread stops before the ring goes */
    emu_sound_set_on(a->sound, false);
    core_free(a);
}
