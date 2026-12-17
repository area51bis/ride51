/*
 * app/roms.h - A machine's ROM that the user puts in a folder (D-029: under
 * the program's config/), found by what it is, not by its name.
 *
 * A real machine's firmware is not shipped; the user drops the file with
 * whatever name the dump came with, and the emulator recognizes it by its
 * size and SHA-1 among the good dumps' (the lists other emulators keep).
 *
 * Ownership: the bytes found are the caller's (core_free). Thread-safety:
 * reentrant.
 */
#ifndef APP_ROMS_H
#define APP_ROMS_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

/* The folder of program `program`'s ROMs appended to `dir`: `given` (its --rom-dir) when not
 * NULL, else config/<program>/roms. */
CoreStatus app_rom_dir(const char *given, const char *program, CoreStrBuf *dir,
                       CoreError *err);

/* The file of folder `dir` (not its subfolders) of `size` bytes whose SHA-1 is one of `sha1s`
 * (lowercase, a space apart), whatever its name, read whole into `*data` (core_free it).
 * CORE_STATUS_NOT_FOUND, saying so, when none is (or `dir` is not there). */
CoreStatus app_rom_find(const char *dir, size_t size, const char *sha1s, char **data,
                        CoreError *err);

CORE_EXTERN_C_END

#endif /* APP_ROMS_H */
