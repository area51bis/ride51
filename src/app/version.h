/*
 * app/version.h - The versions of RIDE51's programs (D-074).
 *
 * Each program has its own version (the emulators and z51c may evolve
 * apart from the IDE); the product's, RIDE51's, is the IDE's and numbers
 * the release. One definition: VERSION at the root of the source, which
 * build.sh turns into the generated header app_versions.h
 * (APP_VERSION_<PROGRAM>; dos51's DOS reads it too, for VER). A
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
    X(ZX51,   "zx51")       \
    X(DOS51,  "dos51")      \
    X(CPC51,  "cpc51")      \
    X(MSX51,  "msx51")      \
    X(SMS51,  "sms51")      \
    X(NES51,  "nes51")      \
    X(Z51C,   "z51c")       \
    X(IMGCONV, "imgconv")

typedef enum AppProgram {
#define APP_PROGRAM_ENUM(id, name) APP_PROGRAM_##id,
    APP_PROGRAM_LIST(APP_PROGRAM_ENUM)
#undef APP_PROGRAM_ENUM
    APP_PROGRAM_COUNT
} AppProgram;

#define APP_PRODUCT_NAME "RIDE51"

/* The program's executable name ("zx51"). */
const char *app_program_name(AppProgram program);

/* The program's version ("0.1.0", "0.1.0-dev+fcd4ed5"). */
const char *app_version(AppProgram program);

/* What --version prints, without the newline: "zx51 0.1.0 (RIDE51 0.1.0)",
 * the product's own "RIDE51 0.1.0". Truncated to `size`; returns `out`. */
char *app_version_line(AppProgram program, char *out, size_t size);

/* True if the command line is `program --version`; then it has printed
 * app_version_line to stdout and the program ends with 0. */
bool app_version_requested(AppProgram program, int argc, char **argv);

CORE_EXTERN_C_END

#endif /* APP_VERSION_H */
