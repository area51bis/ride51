/*
 * emu/common/emu_beeper.c - A one-bit speaker (see emu_beeper.h).
 */
#include "emu/common/emu_beeper.h"

#include <string.h>

/* Integrates the level up to master time `to`, mixing every frame it
 * completes. */
static void advance(EmuBeeper *b, EmuTime to)
{
    EmuSound *sound = b->sound;
    if (!emu_sound_on(sound)) {
        b->at = to;
        b->frame = emu_clock_ticks(&sound->clock, to);
        b->sum = 0;
        return;
    }
    if (b->frame < sound->base) {
        b->frame = sound->base;
        b->at = CORE_MAX(b->at, emu_clock_time(&sound->clock, b->frame));
        b->sum = 0;
    }
    while (b->at < to) {
        EmuTime start = emu_clock_time(&sound->clock, b->frame);
        EmuTime end = emu_clock_time(&sound->clock, b->frame + 1);
        EmuTime until = CORE_MIN(end, to);
        if (b->level == 0 && b->sum == 0 && emu_high_pass_at_rest(&b->filter, 0)) {
            /* silence: the frames up to `to` would add nothing */
            b->frame = CORE_MAX(b->frame, emu_clock_ticks(&sound->clock, to));
            b->at = to;
            return;
        }
        b->sum += (int64_t)b->level * (int64_t)(until - b->at);
        b->at = until;
        if (until == end) {
            int32_t out = emu_high_pass(&b->filter, (int32_t)(b->sum / (int64_t)(end - start)));
            int32_t *mix = emu_sound_at(sound, b->frame);
            mix[0] += out;
            mix[1] += out;
            b->frame++;
            b->sum = 0;
        }
    }
}

static void update(void *user, uint64_t frame)
{
    EmuBeeper *b = (EmuBeeper *)user;
    advance(b, emu_clock_time(&b->sound->clock, frame));
}

void emu_beeper_init(EmuBeeper *beeper, EmuSound *sound)
{
    memset(beeper, 0, sizeof *beeper);
    beeper->sound = sound;
    emu_sound_add_source(sound, update, beeper);
}

void emu_beeper_set(EmuBeeper *b, EmuTime when, unsigned part, int32_t level)
{
    int32_t sum = 0;
    unsigned i;
    b->part[part] = level;
    for (i = 0; i < EMU_BEEPER_PARTS; i++) {
        sum += b->part[i];
    }
    if (sum != b->level) {
        advance(b, when);
        b->level = sum;
    }
}
