/*
 * Linux audio output: the backends (PulseAudio, else ALSA), both loaded at
 * runtime. The audio thread is plat/common/audio_output.c's.
 */
#define _DEFAULT_SOURCE

#include "plat/linux_audio/audio_backend.h"

#include <dlfcn.h>
#include <string.h>

/* Backends in order of preference. */
static const PlatAudioBackend *const g_backends[] = {
    &linux_audio_pulse,
    &linux_audio_alsa,
};

const PlatAudioBackend *const *plat_audio_backends(size_t *count)
{
    *count = CORE_ARRAY_COUNT(g_backends);
    return g_backends;
}

bool linux_audio_load_symbol(void *lib, const char *name, void *fn_ptr_out, size_t fn_ptr_size)
{
    void *sym = dlsym(lib, name);
    if (!sym || fn_ptr_size != sizeof sym) {
        return false;
    }
    memcpy(fn_ptr_out, &sym, sizeof sym);
    return true;
}
