/*
 * plat/common/audio_output.h - The audio output common to every system
 * (audio_output.c: the audio thread, which pulls samples from the
 * application and writes them to a backend) and what a system's backends
 * give it. Internal to src/plat.
 */
#ifndef PLAT_COMMON_AUDIO_OUTPUT_H
#define PLAT_COMMON_AUDIO_OUTPUT_H

#include "core/status.h"

typedef struct PlatAudioBackend {
    const char *name;
    /* Opens a playback stream (interleaved signed 16-bit samples). On
     * failure returns NULL and sets `err`; the next backend is tried. */
    void *(*open)(int sample_rate, int channels, int latency_ms, const char *stream_name,
                  CoreError *err);
    /* Blocks until all `frames` frames are queued. Returns false on an
     * unrecoverable error. `*underrun` is set when the device starved. */
    bool (*write)(void *stream, const int16_t *samples, size_t frames, int channels,
                  bool *underrun);
    void (*close)(void *stream);
} PlatAudioBackend;

/* This system's backends, in order of preference (the system's file:
 * plat/linux_audio/audio_linux.c, plat/win/win_audio.c). */
const PlatAudioBackend *const *plat_audio_backends(size_t *count);

#endif /* PLAT_COMMON_AUDIO_OUTPUT_H */
