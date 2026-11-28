/*
 * emu/pc/pc_speaker.h - The PC speaker (07 §6; D-049 step 3).
 *
 * The speaker is driven by port 61h bit 1 ANDed with counter 2's output.
 * Each output frame is the share of its time the cone was pushed out,
 * integrated exactly from the PIT (pc_pit_high_ticks), so square waves of
 * any pitch and the pulse-width tricks of digitised speech (counter 2
 * reprogrammed per sample, or bit 1 toggled by hand) come out as they
 * sound, without aliasing beyond what a box filter leaves. A high-pass
 * filter takes the steady level away, as the speaker's coupling does.
 *
 * The machine renders it up to now before port 61h or the PIT changes.
 */
#ifndef EMU_PC_PC_SPEAKER_H
#define EMU_PC_PC_SPEAKER_H

#include "emu/common/emu_sound.h"
#include "emu/pc/pc_pit.h"

CORE_EXTERN_C_BEGIN

typedef struct PcSpeaker {
    PcPit    *pit;
    EmuSound *sound;
    bool      data;       /* port 61h bit 1 */
    uint64_t  done;       /* frames rendered */
    EmuHighPass filter;
} PcSpeaker;

void pc_speaker_init(PcSpeaker *speaker, PcPit *pit, EmuSound *sound);
void pc_speaker_reset(PcSpeaker *speaker);

/* Renders up to now (before the PIT or port 61h change). */
void pc_speaker_update(PcSpeaker *speaker);

/* Port 61h bit 1. */
void pc_speaker_set_data(PcSpeaker *speaker, bool data);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_SPEAKER_H */
