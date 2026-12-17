/*
 * app/dirs.h - Where a program keeps its own files (D-029).
 *
 * Everything that belongs to a program lives under its program directory
 * (the directory of its executable); nothing is written anywhere else.
 * The layout has one definition, the table in dirs.c:
 *
 *   <program dir>/data/              shipped data, read-only
 *   <program dir>/data/fonts/        the programs' own fonts (font/faces, D-078)
 *   <program dir>/data/icons/        the modern style's icons; apps/, the programs' (D-078)
 *   <program dir>/data/themes/       the built-in themes (D-078)
 *   <program dir>/config/<app>/      user configuration of program <app>
 *   <program dir>/config/themes/     the user's themes, every program's (D-078)
 *   <program dir>/tools/             toolchains installed by the IDE
 *   <program dir>/examples/          the shipped example projects
 *   <program dir>/recovery/          editor recovery files
 *
 * Project files never go here: they live in each project's directory.
 * Directories are not created; the caller creates them when it first writes.
 *
 * Thread-safety: may be called from any thread.
 */
#ifndef APP_DIRS_H
#define APP_DIRS_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

#define APP_DIR_LIST(X)            \
    X(PROGRAM,  NULL,       false) \
    X(DATA,     "data",     false) \
    X(FONTS,    "data/fonts", false) \
    X(ICONS,    "data/icons", false) \
    X(THEMES,   "data/themes", false) \
    X(CONFIG,   "config",   true)  \
    X(USER_THEMES, "config/themes", false) \
    X(TOOLS,    "tools",    false) \
    X(EXAMPLES, "examples", false) \
    X(RECOVERY, "recovery", false)

typedef enum AppDir {
#define APP_DIR_ENUM(name, subdir, per_app) APP_DIR_##name,
    APP_DIR_LIST(APP_DIR_ENUM)
#undef APP_DIR_ENUM
    APP_DIR_COUNT
} AppDir;

/* Absolute path of directory `which`. `app_name` ("ride51", "ride-zx") names the
 * per-program subdirectory of APP_DIR_CONFIG and is ignored for the others. */
CoreStatus app_dir(AppDir which, const char *app_name, CoreStrBuf *out, CoreError *err);

/* Tests only: APP_DIR_CONFIG is `path` (an absolute directory, under the tests' own) instead,
 * in this process alone (a program it starts keeps its own); NULL puts it back. So the
 * programs' windows a test makes keep their settings there, never in the real ones. Call it
 * before any other thread runs. */
void app_dir_set_config(const char *path);

/* Reads file `name` of directory `which` (one without a program's name) whole, NUL-terminated
 * (core_free it). The programs' own files (D-078): an error names the file. */
CoreStatus app_dir_read(AppDir which, const char *name, char **data, size_t *size,
                        CoreError *err);

/* The programs' own fonts (font/faces) from data/fonts, once: what any program that draws
 * text calls before (later calls do nothing). */
CoreStatus app_fonts_load(CoreError *err);

CORE_EXTERN_C_END

#endif /* APP_DIRS_H */
