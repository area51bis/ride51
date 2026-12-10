/*
 * ide/config/IDESettingsMigration.h - The changes of the settings' keys
 * between formats of the files that hold them (13 §4): a project's
 * ride51.json and a platform's globals.
 *
 * Format 2 (D-097): the libraries of the catalog are items of
 * build.libraries; the settings dos.allegro, dos.jgmod and dos.mikmod
 * ("none", "release", "debug") become its items ("allegro",
 * "allegro:debug"), added after the items the object had.
 *
 * Ownership: what it makes lives in the caller's arena. Thread-safety:
 * none (plain functions over caller-owned data).
 */
#ifndef IDE_CONFIG_SETTINGS_MIGRATION_H
#define IDE_CONFIG_SETTINGS_MIGRATION_H

#include "core/arena.h"
#include "core/json.h"

class IDESettingsMigration {
public:
    /* `document` (any JSON) of format 1 as format 2: every object in it with the old keys
     * changed (see above); made in `arena`. */
    static CoreJsonValue *librariesToList(CoreArena *arena, const CoreJsonValue *document);
};

#endif /* IDE_CONFIG_SETTINGS_MIGRATION_H */
