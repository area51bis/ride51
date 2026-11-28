/*
 * plat/linux_audio/audio_backend.h - The Linux audio backends (PulseAudio,
 * ALSA), for plat/common/audio_output.c (audio_linux.c lists them), and the
 * runtime loading they share.
 */
#ifndef PLAT_LINUX_AUDIO_BACKEND_H
#define PLAT_LINUX_AUDIO_BACKEND_H

#include "plat/common/audio_output.h"

extern const PlatAudioBackend linux_audio_pulse;
extern const PlatAudioBackend linux_audio_alsa;

/* dlsym wrapper: converts the object pointer to a function pointer through
 * memcpy, which ISO C allows (a direct cast does not). Returns false if
 * the symbol is missing. */
bool linux_audio_load_symbol(void *lib, const char *name, void *fn_ptr_out, size_t fn_ptr_size);

#define LINUX_AUDIO_LOAD(lib, name, fn) \
    linux_audio_load_symbol((lib), (name), &(fn), sizeof(fn))

#endif /* PLAT_LINUX_AUDIO_BACKEND_H */
