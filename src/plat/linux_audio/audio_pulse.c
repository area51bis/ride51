/*
 * PulseAudio backend via the "simple" API (libpulse-simple.so.0), loaded at
 * runtime. PipeWire provides this API too.
 *
 * The declarations below cover only what we call. They follow the public,
 * stable PulseAudio API (pulse/simple.h, pulse/sample.h, pulse/def.h); the
 * headers themselves are not needed (D-010).
 */
#define _DEFAULT_SOURCE

#include "plat/linux_audio/audio_backend.h"

#include "core/alloc.h"

#include <dlfcn.h>

/* pa_sample_spec: { pa_sample_format_t format; uint32_t rate; uint8_t channels; } */
typedef struct PulseSampleSpec {
    int      format;
    uint32_t rate;
    uint8_t  channels;
} PulseSampleSpec;

/* pa_buffer_attr */
typedef struct PulseBufferAttr {
    uint32_t maxlength;
    uint32_t tlength;
    uint32_t prebuf;
    uint32_t minreq;
    uint32_t fragsize;
} PulseBufferAttr;

#define PULSE_SAMPLE_S16LE    3   /* PA_SAMPLE_S16LE */
#define PULSE_STREAM_PLAYBACK 1   /* PA_STREAM_PLAYBACK */
#define PULSE_DEFAULT_VALUE   0xFFFFFFFFu  /* (uint32_t)-1: server default */

typedef struct PulseApi {
    void *(*simple_new)(const char *server, const char *name, int dir, const char *dev,
                        const char *stream_name, const PulseSampleSpec *ss, const void *map,
                        const PulseBufferAttr *attr, int *error);
    int (*simple_write)(void *s, const void *data, size_t bytes, int *error);
    void (*simple_free)(void *s);
    const char *(*strerror)(int error);
} PulseApi;

typedef struct PulseStream {
    void    *lib;
    PulseApi api;
    void    *simple;
} PulseStream;

static void *pulse_open(int sample_rate, int channels, int latency_ms, const char *stream_name,
                        CoreError *err)
{
    PulseStream *s;
    PulseSampleSpec spec;
    PulseBufferAttr attr;
    int error = 0;

    s = CORE_NEW(PulseStream);
    s->lib = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!s->lib) {
        core_free(s);
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "libpulse-simple.so.0 not found");
        return NULL;
    }
    if (!LINUX_AUDIO_LOAD(s->lib, "pa_simple_new", s->api.simple_new) ||
        !LINUX_AUDIO_LOAD(s->lib, "pa_simple_write", s->api.simple_write) ||
        !LINUX_AUDIO_LOAD(s->lib, "pa_simple_free", s->api.simple_free) ||
        !LINUX_AUDIO_LOAD(s->lib, "pa_strerror", s->api.strerror)) {
        dlclose(s->lib);
        core_free(s);
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "libpulse-simple lacks required functions");
        return NULL;
    }

    spec.format = PULSE_SAMPLE_S16LE;
    spec.rate = (uint32_t)sample_rate;
    spec.channels = (uint8_t)channels;
    attr.maxlength = PULSE_DEFAULT_VALUE;
    attr.tlength = (uint32_t)((size_t)sample_rate * (size_t)latency_ms / 1000u *
                              (size_t)channels * sizeof(int16_t));
    attr.prebuf = PULSE_DEFAULT_VALUE;
    attr.minreq = PULSE_DEFAULT_VALUE;
    attr.fragsize = PULSE_DEFAULT_VALUE;

    s->simple = s->api.simple_new(NULL, stream_name, PULSE_STREAM_PLAYBACK, NULL, stream_name,
                                  &spec, NULL, &attr, &error);
    if (!s->simple) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "cannot connect: %s", s->api.strerror(error));
        dlclose(s->lib);
        core_free(s);
        return NULL;
    }
    return s;
}

static bool pulse_write(void *stream, const int16_t *samples, size_t frames, int channels,
                        bool *underrun)
{
    PulseStream *s = (PulseStream *)stream;
    int error = 0;
    /* The simple API hides underruns (the server handles them). */
    *underrun = false;
    return s->api.simple_write(s->simple, samples, frames * (size_t)channels * sizeof(int16_t),
                               &error) >= 0;
}

static void pulse_close(void *stream)
{
    PulseStream *s = (PulseStream *)stream;
    s->api.simple_free(s->simple);
    dlclose(s->lib);
    core_free(s);
}

const PlatAudioBackend linux_audio_pulse = { "pulseaudio", pulse_open, pulse_write, pulse_close };
