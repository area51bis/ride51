/*
 * plat/audio.h - Audio output (D-006, D-010).
 *
 * Pull model: the platform runs its own audio thread, which calls `fill` to
 * get interleaved signed 16-bit samples and hands them to the OS. `fill`
 * runs on that thread and must never block (it typically reads from the
 * emulator's lock-free ring buffer, 02 §7).
 *
 * Linux: PulseAudio (also provided by PipeWire), else ALSA. Both are loaded
 * at runtime: without either library, plat_audio_open fails with
 * CORE_STATUS_UNSUPPORTED and the program carries on silently.
 * Windows: WASAPI in shared mode; without an output device, the same.
 *
 * Thread-safety: open/close on one thread. The query functions may be called
 * from any thread.
 */
#ifndef PLAT_AUDIO_H
#define PLAT_AUDIO_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatAudio PlatAudio;

typedef struct PlatAudioDesc {
    int sample_rate;    /* e.g. 48000; the OS resamples if the device differs */
    int channels;       /* 1 or 2 */
    int latency_ms;     /* target output latency (buffering), e.g. 40 */
    const char *name;   /* stream name shown by the OS mixer */
} PlatAudioDesc;

typedef void (*PlatAudioFillFn)(int16_t *samples, size_t frames, void *user);

PlatAudio *plat_audio_open(const PlatAudioDesc *desc, PlatAudioFillFn fill, void *user,
                           CoreError *err);
void       plat_audio_close(PlatAudio *audio);

/* Name of the backend in use ("pulseaudio", "alsa", "wasapi"). */
const char *plat_audio_backend_name(const PlatAudio *audio);

/* Number of times the device ran out of samples (where the backend reports
 * it), so the UI can show audio glitches honestly. */
uint64_t plat_audio_underruns(const PlatAudio *audio);

/* True if the audio thread stopped because the device failed (e.g. it was
 * unplugged). The application may close and reopen. */
bool plat_audio_failed(const PlatAudio *audio);

CORE_EXTERN_C_END

#endif /* PLAT_AUDIO_H */
