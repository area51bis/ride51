/*
 * Audio output common to every system: owns the audio thread and tries the
 * system's backends in order of preference (plat/common/audio_output.h).
 */
#include "plat/audio.h"

#include "core/alloc.h"
#include "core/atomic.h"
#include "core/log.h"
#include "core/str.h"
#include "plat/common/audio_output.h"
#include "plat/thread.h"

struct PlatAudio {
    const PlatAudioBackend *backend;
    void            *stream;
    PlatThread      *thread;
    PlatAudioFillFn  fill;
    void            *user;
    int              channels;
    size_t           period_frames;
    int16_t         *buffer;
    CoreAtomicI32    stop;
    CoreAtomicI32    failed;
    CoreAtomicI64    underruns;
};

static int audio_thread(void *arg)
{
    PlatAudio *a = (PlatAudio *)arg;

    while (!core_atomic_load_i32(&a->stop)) {
        bool underrun = false;
        a->fill(a->buffer, a->period_frames, a->user);
        if (!a->backend->write(a->stream, a->buffer, a->period_frames, a->channels, &underrun)) {
            core_log_error("audio", "%s: device error; audio stopped", a->backend->name);
            core_atomic_store_i32(&a->failed, 1);
            break;
        }
        if (underrun) {
            core_atomic_add_i64(&a->underruns, 1);
        }
    }
    return 0;
}

/* The first backend that opens a stream; NULL (and `err` naming them all) if none. */
static void *open_stream(const PlatAudioDesc *desc, const PlatAudioBackend **backend,
                         CoreError *err)
{
    const char *stream_name = desc->name ? desc->name : "audio";
    size_t count = 0, i;
    const PlatAudioBackend *const *backends = plat_audio_backends(&count);
    CoreStrBuf names;
    void *stream = NULL;

    for (i = 0; i < count && !stream; i++) {
        CoreError backend_err;
        stream = backends[i]->open(desc->sample_rate, desc->channels, desc->latency_ms,
                                   stream_name, &backend_err);
        if (stream) {
            *backend = backends[i];
        } else {
            core_log_info("audio", "%s unavailable: %s", backends[i]->name, backend_err.message);
        }
    }
    if (!stream) {
        core_strbuf_init(&names);
        for (i = 0; i < count; i++) {
            core_strbuf_append_fmt(&names, "%s%s", i > 0 ? ", " : "", backends[i]->name);
        }
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "no audio output available (%s)",
                       core_strbuf_cstr(&names));
        core_strbuf_fini(&names);
    }
    return stream;
}

PlatAudio *plat_audio_open(const PlatAudioDesc *desc, PlatAudioFillFn fill, void *user,
                           CoreError *err)
{
    PlatAudio *a;

    if (desc->channels < 1 || desc->channels > 2 || desc->sample_rate < 8000 ||
        desc->latency_ms < 5) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "invalid audio format (%d Hz, %d ch, %d ms)",
                       desc->sample_rate, desc->channels, desc->latency_ms);
        return NULL;
    }

    a = CORE_NEW(PlatAudio);
    a->stream = open_stream(desc, &a->backend, err);
    if (!a->stream) {
        core_free(a);
        return NULL;
    }

    /* Write in periods of a quarter of the target latency, so the device
     * always holds several periods. */
    a->fill = fill;
    a->user = user;
    a->channels = desc->channels;
    a->period_frames = (size_t)desc->sample_rate * (size_t)desc->latency_ms / 4000u;
    a->period_frames = CORE_MAX(a->period_frames, 64u);
    a->buffer = CORE_NEW_ARRAY(int16_t, a->period_frames * (size_t)a->channels);

    a->thread = plat_thread_create("audio", audio_thread, a, err);
    if (!a->thread) {
        a->backend->close(a->stream);
        core_free(a->buffer);
        core_free(a);
        return NULL;
    }
    core_log_info("audio", "output: %s, %d Hz, %d ch, period %zu frames", a->backend->name,
                  desc->sample_rate, desc->channels, a->period_frames);
    return a;
}

void plat_audio_close(PlatAudio *audio)
{
    if (!audio) {
        return;
    }
    core_atomic_store_i32(&audio->stop, 1);
    plat_thread_join(audio->thread);   /* returns within one period */
    audio->backend->close(audio->stream);
    core_free(audio->buffer);
    core_free(audio);
}

const char *plat_audio_backend_name(const PlatAudio *audio)
{
    return audio->backend->name;
}

uint64_t plat_audio_underruns(const PlatAudio *audio)
{
    return (uint64_t)core_atomic_load_i64(&audio->underruns);
}

bool plat_audio_failed(const PlatAudio *audio)
{
    return core_atomic_load_i32(&audio->failed) != 0;
}
