/*
 * app/config_store.h - Versioned configuration documents (spec §12, D-014).
 *
 * Handles the lifecycle of one JSON configuration file. Its meaning (keys,
 * types, defaults) belongs to the caller (the settings schema, 05 §2).
 *
 * Every document is a JSON object with an integer "format" member, its
 * schema version. Loading:
 *   - missing file              -> APP_CONFIG_DEFAULTS (first run)
 *   - unreadable or invalid     -> the file is kept as "<name>.corrupt-<time>"
 *                                  and APP_CONFIG_RECOVERED is returned: the
 *                                  caller uses defaults and tells the user
 *   - older "format"            -> the caller's migrate step runs once per
 *                                  version until the current one
 *   - newer "format"            -> APP_CONFIG_NEWER: the caller uses
 *                                  defaults and must not save, so a newer
 *                                  program's file is never overwritten
 * A corrupt configuration can therefore never prevent startup. A document
 * the user owns (a project's file, `keep_invalid`) is never moved: an
 * unreadable or invalid one gives APP_CONFIG_INVALID and stays as it is. Comments and
 * trailing commas are accepted, because users may edit these files by hand.
 *
 * Saving writes "format" first, then the caller's members, atomically.
 * Migration rules are documented in docs/13-configuration.md.
 *
 * Thread-safety: none (plain functions over caller-owned data).
 */
#ifndef APP_CONFIG_STORE_H
#define APP_CONFIG_STORE_H

#include "core/json.h"

CORE_EXTERN_C_BEGIN

typedef enum AppConfigLoadResult {
    APP_CONFIG_LOADED,      /* `*root` holds the document, at the current format */
    APP_CONFIG_DEFAULTS,    /* no file: use defaults */
    APP_CONFIG_RECOVERED,   /* the file was corrupt and has been set aside */
    APP_CONFIG_NEWER,       /* written by a newer version: use defaults, do not save */
    APP_CONFIG_INVALID      /* `keep_invalid`: unreadable or invalid, left as it is */
} AppConfigLoadResult;

/* Upgrades `root` from `from_format` to `from_format + 1`. Returns the new
 * root (allocated in `arena`), or NULL with `err` set if the document cannot
 * be migrated, in which case it is treated as corrupt. */
typedef CoreJsonValue *(*AppConfigMigrateFn)(CoreArena *arena, const CoreJsonValue *root,
                                             int64_t from_format, void *user, CoreError *err);

typedef struct AppConfigSpec {
    const char        *path;            /* full path of the file */
    int64_t            current_format;  /* >= 1 */
    AppConfigMigrateFn migrate;         /* NULL if no older format exists */
    void              *user;
    bool               keep_invalid;    /* the user's document: never set aside */
} AppConfigSpec;

/* Loads the document into `arena`. `*root` is set only for APP_CONFIG_LOADED.
 * `err` (if non-NULL) receives the reason for RECOVERED, NEWER and INVALID. */
AppConfigLoadResult app_config_load(const AppConfigSpec *spec, CoreArena *arena,
                                    const CoreJsonValue **root, CoreError *err);

/* Writes the caller's members (excluding "format", added automatically). */
typedef void (*AppConfigWriteFn)(CoreJsonWriter *writer, void *user);

/* Saves atomically, creating the parent directory if needed. */
CoreStatus app_config_save(const AppConfigSpec *spec, AppConfigWriteFn write, void *user,
                           CoreError *err);

CORE_EXTERN_C_END

#endif /* APP_CONFIG_STORE_H */
