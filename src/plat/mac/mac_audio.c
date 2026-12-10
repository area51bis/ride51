/*
 * macOS audio output: an AudioQueue (AudioToolbox), which converts the
 * application's rate and channels for the device. Its callback, on the
 * queue's own thread, takes the samples from a ring that the common audio
 * thread (plat/common/audio_output.c) fills: write blocks while the ring is
 * full, so the device paces the application as WASAPI and PulseAudio do.
 */
#include "plat/common/audio_output.h"

#include "core/alloc.h"
#include "plat/thread.h"

#include <AudioToolbox/AudioToolbox.h>
#include <string.h>

#define MAC_AUDIO_BUFFERS 3
/* A write that finds no room for this long: the device stopped taking samples. */
#define MAC_AUDIO_STALL_NS 2000000000u

typedef struct MacAudioStream {
    AudioQueueRef q;
    PlatMutex    *lock;
    PlatCond     *room;       /* signalled when the callback took samples */
    int16_t      *ring;       /* capacity frames, interleaved */
    size_t        capacity;   /* in frames */
    size_t        read;       /* frames taken by the callback (grows forever) */
    size_t        written;    /* frames written (grows forever) */
    int           channels;
    bool          fed;        /* samples were written: an empty ring is a starved device */
    bool          starved;
} MacAudioStream;

/* Where frame `at` (any count: the ring wraps) is, and how many of `frames` fit before the
 * ring's end: a copy is at most two runs. */
static int16_t *ring_at(const MacAudioStream *s, size_t at, size_t frames, size_t *first)
{
    size_t start = at % s->capacity;
    *first = CORE_MIN(frames, s->capacity - start);
    return s->ring + start * (size_t)s->channels;
}

static void ring_put(MacAudioStream *s, size_t at, const int16_t *from, size_t frames)
{
    size_t   first, bytes = (size_t)s->channels * 2u;
    int16_t *to = ring_at(s, at, frames, &first);
    memcpy(to, from, first * bytes);
    memcpy(s->ring, from + first * (size_t)s->channels, (frames - first) * bytes);
}

static void ring_take(const MacAudioStream *s, size_t at, int16_t *to, size_t frames)
{
    size_t         first, bytes = (size_t)s->channels * 2u;
    const int16_t *from = ring_at(s, at, frames, &first);
    memcpy(to, from, first * bytes);
    memcpy(to + first * (size_t)s->channels, s->ring, (frames - first) * bytes);
}

static void mac_audio_callback(void *user, AudioQueueRef q, AudioQueueBufferRef buffer)
{
    MacAudioStream *s = (MacAudioStream *)user;
    int16_t *out = (int16_t *)buffer->mAudioData;
    size_t   frames = buffer->mAudioDataBytesCapacity / ((size_t)s->channels * 2u);
    size_t   have, n;

    plat_mutex_lock(s->lock);
    have = s->written - s->read;
    n = CORE_MIN(have, frames);
    ring_take(s, s->read, out, n);
    s->read += n;
    if (n < frames && s->fed) {
        s->starved = true;
    }
    plat_cond_signal(s->room);
    plat_mutex_unlock(s->lock);
    memset(out + n * (size_t)s->channels, 0, (frames - n) * (size_t)s->channels * 2u);
    buffer->mAudioDataByteSize = (UInt32)(frames * (size_t)s->channels * 2u);
    AudioQueueEnqueueBuffer(q, buffer, 0, NULL);
}

static void mac_audio_close(void *stream)
{
    MacAudioStream *s = (MacAudioStream *)stream;
    if (s->q) {
        AudioQueueStop(s->q, true);
        AudioQueueDispose(s->q, true);
    }
    plat_cond_destroy(s->room);
    plat_mutex_destroy(s->lock);
    core_free(s->ring);
    core_free(s);
}

static void *mac_audio_open(int sample_rate, int channels, int latency_ms, const char *stream_name,
                            CoreError *err)
{
    MacAudioStream *s = CORE_NEW(MacAudioStream);
    AudioStreamBasicDescription format;
    size_t   buffer_frames = (size_t)sample_rate * (size_t)latency_ms / (1000u * MAC_AUDIO_BUFFERS);
    OSStatus status;
    int      i;

    CORE_UNUSED(stream_name);   /* the system's mixer names the program */
    memset(s, 0, sizeof *s);
    s->channels = channels;
    s->capacity = CORE_MAX((size_t)sample_rate * (size_t)latency_ms / 1000u, 256u);
    s->ring = CORE_NEW_ARRAY(int16_t, s->capacity * (size_t)channels);
    s->lock = plat_mutex_create();
    s->room = plat_cond_create();
    buffer_frames = CORE_MAX(buffer_frames, 64u);

    memset(&format, 0, sizeof format);
    format.mSampleRate = sample_rate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    format.mFramesPerPacket = 1;
    format.mChannelsPerFrame = (UInt32)channels;
    format.mBitsPerChannel = 16;
    format.mBytesPerFrame = (UInt32)channels * 2u;
    format.mBytesPerPacket = format.mBytesPerFrame;
    /* NULL run loop: the callback runs on the queue's own thread */
    status = AudioQueueNewOutput(&format, mac_audio_callback, s, NULL, NULL, 0, &s->q);
    for (i = 0; status == noErr && i < MAC_AUDIO_BUFFERS; i++) {
        AudioQueueBufferRef buffer;
        status = AudioQueueAllocateBuffer(s->q, (UInt32)(buffer_frames * format.mBytesPerFrame),
                                          &buffer);
        if (status == noErr) {
            memset(buffer->mAudioData, 0, buffer->mAudioDataBytesCapacity);
            buffer->mAudioDataByteSize = buffer->mAudioDataBytesCapacity;
            status = AudioQueueEnqueueBuffer(s->q, buffer, 0, NULL);
        }
    }
    if (status == noErr) {
        status = AudioQueueStart(s->q, NULL);
    }
    if (status != noErr) {
        mac_audio_close(s);
        core_error_set(err, CORE_STATUS_PLATFORM_ERROR, "AudioQueue error %d", (int)status);
        return NULL;
    }
    return s;
}

static bool mac_audio_write(void *stream, const int16_t *samples, size_t frames, int channels,
                            bool *underrun)
{
    MacAudioStream *s = (MacAudioStream *)stream;
    bool ok = true;

    plat_mutex_lock(s->lock);
    while (frames > 0 && ok) {
        size_t room = s->capacity - (s->written - s->read);
        size_t n = CORE_MIN(room, frames);
        if (n == 0) {
            ok = plat_cond_wait_timeout(s->room, s->lock, MAC_AUDIO_STALL_NS);
            continue;
        }
        ring_put(s, s->written, samples, n);
        s->written += n;
        samples += n * (size_t)channels;
        frames -= n;
        s->fed = true;
    }
    *underrun = s->starved;
    s->starved = false;
    plat_mutex_unlock(s->lock);
    return ok;
}

static const PlatAudioBackend mac_audio_queue = {
    "coreaudio", mac_audio_open, mac_audio_write, mac_audio_close
};

static const PlatAudioBackend *const g_backends[] = { &mac_audio_queue };

const PlatAudioBackend *const *plat_audio_backends(size_t *count)
{
    *count = CORE_ARRAY_COUNT(g_backends);
    return g_backends;
}
