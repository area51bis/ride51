/*
 * app/version.h - The versions of RIDE51's programs (D-074).
 *
 * Each program has its own version (the emulators and z51c may evolve
 * apart from the IDE); the product's, RIDE51's, is the IDE's and numbers
 * the release. One definition: VERSION at the root of the source, which
 * build.sh turns into the generated header app_versions.h
 * (APP_VERSION_<PROGRAM>; ride-dos's DOS reads it too, for VER). A
 * development build's carries the commit ("0.1.0-dev+fcd4ed5"), a
 * release's is bare ("0.1.0").
 *
 * Thread-safety: may be called from any thread.
 */
#ifndef APP_VERSION_H
#define APP_VERSION_H

#include "core/defs.h"

#include <stddef.h>

CORE_EXTERN_C_BEGIN

/* The programs: the product's first. */
#define APP_PROGRAM_LIST(X) \
    X(RIDE51, "ride51")     \
    X(RIDE_ZX, "ride-zx")   \
    X(RIDE_DOS, "ride-dos") \
    X(RIDE_CPC, "ride-cpc") \
    X(RIDE_MSX, "ride-msx") \
    X(RIDE_SMS, "ride-sms") \
    X(RIDE_NES, "ride-nes") \
    X(RIDE_C64, "ride-c64") \
    X(RIDE_SNES, "ride-snes") \
    X(RIDE_MD, "ride-md")   \
    X(RIDE_ATARI, "ride-atari") \
    X(RIDE_GB, "ride-gb")   \
    X(Z51C,   "z51c")       \
    X(IMGCONV, "imgconv")

typedef enum AppProgram {
#define APP_PROGRAM_ENUM(id, name) APP_PROGRAM_##id,
    APP_PROGRAM_LIST(APP_PROGRAM_ENUM)
#undef APP_PROGRAM_ENUM
    APP_PROGRAM_COUNT
} AppProgram;

#define APP_PRODUCT_NAME "RIDE51"

/* The program's executable name ("ride-zx"). */
const char *app_program_name(AppProgram program);

/* The program's version ("0.1.0", "0.1.0-dev+fcd4ed5"). */
const char *app_version(AppProgram program);

/* What --version prints, without the newline: "ride-zx 0.1.0 (RIDE51 0.1.0)",
 * the product's own "RIDE51 0.1.0". Truncated to `size`; returns `out`. */
char *app_version_line(AppProgram program, char *out, size_t size);

/* True if the command line is `program --version`; then it has printed
 * app_version_line to stdout and the program ends with 0. */
bool app_version_requested(AppProgram program, int argc, char **argv);

CORE_EXTERN_C_END

#endif /* APP_VERSION_H */
