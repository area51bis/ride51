/*
 * emu/common/emu_sound.c - The machine's mix and its ring to the host.
 */
#include "emu/common/emu_sound.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

#define RING_FRAMES 16384u   /* about a third of a second */

void emu_sound_init(EmuSound *s, EmuSched *sched, uint64_t master_hz)
{
    memset(s, 0, sizeof(*s));
    s->sched = sched;
    emu_clock_init(&s->clock, EMU_SOUND_RATE, 1, master_hz);
    core_ring_init(&s->out, RING_FRAMES, 2 * sizeof(int16_t));
}

void emu_sound_fini(EmuSound *s)
{
    core_free(s->mix);
    core_ring_fini(&s->out);
    s->mix = NULL;
}

void emu_sound_set_low_pass(EmuSound *s, unsigned hz)
{
    uint64_t w = (uint64_t)hz * 205887u / 32768u;      /* 2 pi in Q15 */
    s->low_pass = hz == 0 ? 0 : (int32_t)(w * 32768u / (EMU_SOUND_RATE + w));
    s->low_state[0] = 0;
    s->low_state[1] = 0;
}

/* The low-pass over `n` frames of the mix (in place). */
static void low_pass(EmuSound *s, int32_t *mix, size_t n)
{
    size_t i;
    for (i = 0; i < n * 2; i++) {
        int32_t *y = &s->low_state[i & 1u];
        *y += (int32_t)(((int64_t)mix[i] * 256 - *y) * s->low_pass / 32768);
        mix[i] = *y / 256;
    }
}

void emu_sound_add_source(EmuSound *s, EmuSoundUpdate update, void *user)
{
    CORE_ASSERT(s->source_count < EMU_SOUND_SOURCES);
    s->sources[s->source_count].update = update;
    s->sources[s->source_count].user = user;
    s->source_count++;
}

void emu_sound_set_on(EmuSound *s, bool on)
{
    if (on && !s->on) {
        s->base = emu_sound_frame(s);
        if (s->mix != NULL) {
            memset(s->mix, 0, s->capacity * 2 * sizeof(int32_t));
        }
    }
    s->on = on;
}

int32_t *emu_sound_at(EmuSound *s, uint64_t frame)
{
    size_t index = (size_t)(frame - s->base);
    CORE_ASSERT(frame >= s->base);
    if (index >= s->capacity) {
        size_t old = s->capacity, grown = old == 0 ? 4096 : old;
        while (grown <= index) {
            grown *= 2;
        }
        s->mix = (int32_t *)core_realloc(s->mix, grown * 2 * sizeof(int32_t));
        memset(s->mix + old * 2, 0, (grown - old) * 2 * sizeof(int32_t));
        s->capacity = grown;
    }
    return s->mix + index * 2;
}

void emu_sound_flush(EmuSound *s)
{
    int16_t chunk[256 * 2];
    uint64_t now;
    size_t frames, done = 0, i;
    unsigned k;
    if (!s->on) {
        return;
    }
    now = emu_sound_frame(s);
    if (now <= s->base) {
        return;
    }
    for (k = 0; k < s->source_count; k++) {
        s->sources[k].update(s->sources[k].user, now);
    }
    frames = (size_t)(now - s->base);
    (void)emu_sound_at(s, now - 1);   /* the frames exist, silent if no one wrote */
    if (s->low_pass != 0) {
        low_pass(s, s->mix, frames);
    }
    while (done < frames) {
        size_t n = frames - done < 256 ? frames - done : 256, written;
        const int32_t *in = s->mix + done * 2;
        for (i = 0; i < n * 2; i++) {
            int32_t v = in[i];
            chunk[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        written = core_ring_write(&s->out, chunk, n);
        s->dropped += n - written;
        done += n;
    }
    /* what lies beyond now (a source ahead) moves to the front */
    memmove(s->mix, s->mix + frames * 2, (s->capacity - frames) * 2 * sizeof(int32_t));
    memset(s->mix + (s->capacity - frames) * 2, 0, frames * 2 * sizeof(int32_t));
    s->base = now;
}

size_t emu_sound_read(EmuSound *s, int16_t *frames, size_t count)
{
    return core_ring_read(&s->out, frames, count);
}
