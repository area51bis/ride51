/*
 * emu/zx/zx_beeper.c - The beeper (see zx_beeper.h).
 */
#include "emu/zx/zx_beeper.h"

#include <string.h>

#define EAR_LEVEL 8000   /* of 32767: room for the AY and the tape */
#define MIC_LEVEL 700
#define TAPE_LEVEL 5000

/* Integrates the level up to master time `to`, mixing every frame it
 * completes. */
static void advance(ZxBeeper *b, EmuTime to)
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
    ZxBeeper *b = (ZxBeeper *)user;
    advance(b, emu_clock_time(&b->sound->clock, frame));
}

void zx_beeper_init(ZxBeeper *beeper, EmuSound *sound)
{
    memset(beeper, 0, sizeof *beeper);
    beeper->sound = sound;
    emu_sound_add_source(sound, update, beeper);
}

/* The level is the sum of its parts; from `when` on. */
static void change(ZxBeeper *b, EmuTime when)
{
    int32_t level = b->port_level + b->tape_level;
    if (level != b->level) {
        advance(b, when);
        b->level = level;
    }
}

void zx_beeper_set(ZxBeeper *beeper, EmuTime when, uint8_t port_fe)
{
    bool ear = (port_fe & 0x10u) != 0, mic = (port_fe & 0x08u) != 0;
    beeper->port_level = beeper->ear_xor_mic ? ((ear != mic) ? EAR_LEVEL : 0)
                                             : (ear ? EAR_LEVEL : 0) + (mic ? MIC_LEVEL : 0);
    change(beeper, when);
}

void zx_beeper_set_tape(ZxBeeper *beeper, EmuTime when, bool high)
{
    beeper->tape_level = high ? TAPE_LEVEL : 0;
    change(beeper, when);
}
