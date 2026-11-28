/*
 * Windows audio output: WASAPI in shared mode, event driven. The stream
 * asks for 16-bit PCM at the application's rate and lets the audio engine
 * convert it (AUTOCONVERTPCM), so any rate and channel count works on any
 * device. The audio thread is plat/common/audio_output.c's.
 *
 * COM: the process joins the multithreaded apartment (CoIncrementMTAUsage),
 * so the audio thread uses the objects without initializing COM itself.
 */
#define COBJMACROS
#define CINTERFACE

#include "plat/common/audio_output.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "plat/win/win_internal.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <string.h>

/* The interfaces' and the enumerator's GUIDs, here rather than from uuid.lib. */
static const GUID WIN_CLSID_MMDeviceEnumerator = {
    0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E }
};
static const GUID WIN_IID_IMMDeviceEnumerator = {
    0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 }
};
static const GUID WIN_IID_IAudioClient = {
    0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 }
};
static const GUID WIN_IID_IAudioRenderClient = {
    0xF294ACFC, 0x3146, 0x4483, { 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2 }
};

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#  define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#  define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

typedef struct WasapiStream {
    IMMDevice          *device;
    IAudioClient       *client;
    IAudioRenderClient *render;
    HANDLE              event;
    UINT32              buffer_frames;
    bool                started;
} WasapiStream;

static void wasapi_close(void *stream)
{
    WasapiStream *s = (WasapiStream *)stream;
    if (s->client) {
        if (s->started) {
            IAudioClient_Stop(s->client);
        }
        IAudioClient_Release(s->client);
    }
    if (s->render) {
        IAudioRenderClient_Release(s->render);
    }
    if (s->device) {
        IMMDevice_Release(s->device);
    }
    if (s->event) {
        CloseHandle(s->event);
    }
    core_free(s);
}

static void *wasapi_fail(WasapiStream *s, HRESULT hr, const char *what, CoreError *err)
{
    core_error_set(err, CORE_STATUS_PLATFORM_ERROR, "WASAPI: %s (0x%08lX)", what,
                   (unsigned long)hr);
    wasapi_close(s);
    return NULL;
}

static void *wasapi_open(int sample_rate, int channels, int latency_ms, const char *stream_name,
                         CoreError *err)
{
    static CO_MTA_USAGE_COOKIE mta;   /* kept for the life of the process */
    WasapiStream *s = CORE_NEW(WasapiStream);
    IMMDeviceEnumerator *devices = NULL;
    WAVEFORMATEX format;
    HRESULT hr;

    CORE_UNUSED(stream_name);   /* the mixer shows the program's name */
    if (mta == NULL && FAILED(CoIncrementMTAUsage(&mta))) {
        return wasapi_fail(s, E_FAIL, "cannot join COM's multithreaded apartment", err);
    }
    hr = CoCreateInstance(&WIN_CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                          &WIN_IID_IMMDeviceEnumerator, (void **)&devices);
    if (FAILED(hr)) {
        return wasapi_fail(s, hr, "no device enumerator", err);
    }
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(devices, eRender, eConsole, &s->device);
    IMMDeviceEnumerator_Release(devices);
    if (FAILED(hr)) {
        return wasapi_fail(s, hr, "no output device", err);
    }
    hr = IMMDevice_Activate(s->device, &WIN_IID_IAudioClient, CLSCTX_ALL, NULL,
                            (void **)&s->client);
    if (FAILED(hr)) {
        return wasapi_fail(s, hr, "cannot open the output device", err);
    }
    memset(&format, 0, sizeof format);
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = (WORD)channels;
    format.nSamplesPerSec = (DWORD)sample_rate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = (WORD)(channels * 2);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    hr = IAudioClient_Initialize(s->client, AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                     AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                     AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                 (REFERENCE_TIME)latency_ms * 10000, 0, &format, NULL);
    if (FAILED(hr)) {
        return wasapi_fail(s, hr, "the device refuses 16-bit PCM", err);
    }
    s->event = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (s->event == NULL || FAILED(hr = IAudioClient_SetEventHandle(s->client, s->event)) ||
        FAILED(hr = IAudioClient_GetBufferSize(s->client, &s->buffer_frames)) ||
        FAILED(hr = IAudioClient_GetService(s->client, &WIN_IID_IAudioRenderClient,
                                            (void **)&s->render))) {
        return wasapi_fail(s, hr, "cannot set up the stream", err);
    }
    return s;
}

/* Copies up to `frames` frames into the device's buffer as room allows;
 * returns how many, or -1 if the device failed. */
static long write_some(WasapiStream *s, const int16_t *samples, size_t frames, int channels,
                       bool *underrun)
{
    UINT32 padding = 0, room;
    BYTE *data = NULL;
    HRESULT hr = IAudioClient_GetCurrentPadding(s->client, &padding);
    if (FAILED(hr)) {
        return -1;
    }
    if (s->started && padding == 0) {
        *underrun = true;   /* the device played everything it had */
    }
    room = (UINT32)CORE_MIN((size_t)(s->buffer_frames - padding), frames);
    if (room == 0) {
        return 0;
    }
    if (FAILED(IAudioRenderClient_GetBuffer(s->render, room, &data))) {
        return -1;
    }
    memcpy(data, samples, (size_t)room * (size_t)channels * sizeof(int16_t));
    if (FAILED(IAudioRenderClient_ReleaseBuffer(s->render, room, 0))) {
        return -1;
    }
    return (long)room;
}

static bool wasapi_write(void *stream, const int16_t *samples, size_t frames, int channels,
                         bool *underrun)
{
    WasapiStream *s = (WasapiStream *)stream;
    while (frames > 0) {
        long written = write_some(s, samples, frames, channels, underrun);
        if (written < 0) {
            return false;   /* e.g. the device was unplugged */
        }
        samples += (size_t)written * (size_t)channels;
        frames -= (size_t)written;
        if (!s->started && (written == 0 || frames == 0)) {
            if (FAILED(IAudioClient_Start(s->client))) {
                return false;
            }
            s->started = true;   /* once the buffer holds something */
        }
        if (frames > 0 && written == 0 &&
            WaitForSingleObject(s->event, 2000) != WAIT_OBJECT_0) {
            return false;   /* the engine stopped asking */
        }
    }
    return true;
}

static const PlatAudioBackend WIN_AUDIO_WASAPI = { "wasapi", wasapi_open, wasapi_write,
                                                   wasapi_close };

static const PlatAudioBackend *const g_backends[] = { &WIN_AUDIO_WASAPI };

const PlatAudioBackend *const *plat_audio_backends(size_t *count)
{
    *count = CORE_ARRAY_COUNT(g_backends);
    return g_backends;
}
