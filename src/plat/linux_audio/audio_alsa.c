/*
 * ALSA backend (libasound.so.2), loaded at runtime.
 *
 * The declarations below cover only what we call. They follow the public,
 * stable ALSA PCM API (alsa/pcm.h, alsa/error.h); the headers themselves are
 * not needed (D-010).
 */
#define _DEFAULT_SOURCE

#include "plat/linux_audio/audio_backend.h"

#include "core/alloc.h"

#include <dlfcn.h>
#include <errno.h>

#define ALSA_STREAM_PLAYBACK      0   /* SND_PCM_STREAM_PLAYBACK */
#define ALSA_FORMAT_S16_LE        2   /* SND_PCM_FORMAT_S16_LE */
#define ALSA_ACCESS_RW_INTERLEAVED 3  /* SND_PCM_ACCESS_RW_INTERLEAVED */

typedef struct AlsaApi {
    int (*pcm_open)(void **pcm, const char *name, int stream, int mode);
    int (*pcm_set_params)(void *pcm, int format, int access, unsigned channels, unsigned rate,
                          int soft_resample, unsigned latency_us);
    long (*pcm_writei)(void *pcm, const void *buffer, unsigned long frames);
    int (*pcm_recover)(void *pcm, int err, int silent);
    int (*pcm_close)(void *pcm);
    const char *(*strerror)(int errnum);
} AlsaApi;

typedef struct AlsaStream {
    void   *lib;
    AlsaApi api;
    void   *pcm;
} AlsaStream;

static void *alsa_open(int sample_rate, int channels, int latency_ms, const char *stream_name,
                       CoreError *err)
{
    AlsaStream *s;
    int rc;

    CORE_UNUSED(stream_name);   /* ALSA has no per-stream name */
    s = CORE_NEW(AlsaStream);
    s->lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!s->lib) {
        core_free(s);
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "libasound.so.2 not found");
        return NULL;
    }
    if (!LINUX_AUDIO_LOAD(s->lib, "snd_pcm_open", s->api.pcm_open) ||
        !LINUX_AUDIO_LOAD(s->lib, "snd_pcm_set_params", s->api.pcm_set_params) ||
        !LINUX_AUDIO_LOAD(s->lib, "snd_pcm_writei", s->api.pcm_writei) ||
        !LINUX_AUDIO_LOAD(s->lib, "snd_pcm_recover", s->api.pcm_recover) ||
        !LINUX_AUDIO_LOAD(s->lib, "snd_pcm_close", s->api.pcm_close) ||
        !LINUX_AUDIO_LOAD(s->lib, "snd_strerror", s->api.strerror)) {
        dlclose(s->lib);
        core_free(s);
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "libasound lacks required functions");
        return NULL;
    }
    rc = s->api.pcm_open(&s->pcm, "default", ALSA_STREAM_PLAYBACK, 0);
    if (rc >= 0) {
        rc = s->api.pcm_set_params(s->pcm, ALSA_FORMAT_S16_LE, ALSA_ACCESS_RW_INTERLEAVED,
                                   (unsigned)channels, (unsigned)sample_rate, 1,
                                   (unsigned)latency_ms * 1000u);
        if (rc < 0) {
            s->api.pcm_close(s->pcm);
        }
    }
    if (rc < 0) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "cannot open the default device: %s",
                       s->api.strerror(rc));
        dlclose(s->lib);
        core_free(s);
        return NULL;
    }
    return s;
}

static bool alsa_write(void *stream, const int16_t *samples, size_t frames, int channels,
                       bool *underrun)
{
    AlsaStream *s = (AlsaStream *)stream;

    *underrun = false;
    while (frames > 0) {
        long n = s->api.pcm_writei(s->pcm, samples, (unsigned long)frames);
        if (n < 0) {
            if (n == -EPIPE) {
                *underrun = true;
            }
            /* Recovers from underruns (-EPIPE) and suspends (-ESTRPIPE). */
            if (s->api.pcm_recover(s->pcm, (int)n, 1) < 0) {
                return false;
            }
            continue;
        }
        samples += (size_t)n * (size_t)channels;
        frames -= (size_t)n;
    }
    return true;
}

static void alsa_close(void *stream)
{
    AlsaStream *s = (AlsaStream *)stream;
    s->api.pcm_close(s->pcm);
    dlclose(s->lib);
    core_free(s);
}

const PlatAudioBackend linux_audio_alsa = { "alsa", alsa_open, alsa_write, alsa_close };
