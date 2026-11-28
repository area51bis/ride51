/*
 * emu/pc/pc_speaker.c - The PC speaker.
 */
#include "emu/pc/pc_speaker.h"

#include <string.h>

#define AMPLITUDE 9000   /* of 32767: room for the other sources */

/* The PIT tick at which frame `f` starts. */
static uint64_t pit_tick(uint64_t f)
{
    return emu_muldiv(f, PC_PIT_HZ_NUM, (uint64_t)PC_PIT_HZ_DEN * EMU_SOUND_RATE, false);
}

static void render(void *user, uint64_t to)
{
    PcSpeaker *sp = (PcSpeaker *)user;
    uint64_t f = sp->done > sp->sound->base ? sp->done : sp->sound->base;
    if (!emu_sound_on(sp->sound) || f >= to) {
        sp->done = to > sp->done ? to : sp->done;
        return;
    }
    if (!sp->data && emu_high_pass_at_rest(&sp->filter, 0)) {
        sp->done = to;   /* at rest */
        return;
    }
    for (; f < to; f++) {
        int32_t in = 0, out, *mix;
        if (sp->data) {
            uint64_t t0 = pit_tick(f), t1 = pit_tick(f + 1);
            uint64_t high = t1 > t0 ? pc_pit_high_ticks(sp->pit, 2, t0, t1) : 0;
            in = t1 > t0 ? (int32_t)(high * AMPLITUDE / (t1 - t0)) : 0;
        }
        out = emu_high_pass(&sp->filter, in);
        mix = emu_sound_at(sp->sound, f);
        mix[0] += out;
        mix[1] += out;
    }
    sp->done = to;
}

void pc_speaker_init(PcSpeaker *sp, PcPit *pit, EmuSound *sound)
{
    memset(sp, 0, sizeof(*sp));
    sp->pit = pit;
    sp->sound = sound;
    emu_sound_add_source(sound, render, sp);
}

void pc_speaker_reset(PcSpeaker *sp)
{
    pc_speaker_update(sp);
    sp->data = false;
}

void pc_speaker_update(PcSpeaker *sp)
{
    render(sp, emu_sound_frame(sp->sound));
}

void pc_speaker_set_data(PcSpeaker *sp, bool data)
{
    pc_speaker_update(sp);
    sp->data = data;
}
