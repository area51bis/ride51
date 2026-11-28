/*
 * ide/config/IDEPlatformGlobals.h - Each platform's global settings (05
 * §3, 13 §1): `<config dir>/platforms/<platform>.json`, format 1,
 * {"format": 1, "settings": {...}}, the layer between the built-in
 * defaults and a project's settings.
 *
 * A file that is missing gives no settings; a damaged one is set aside
 * (13 §3) and one of a newer version is used as if missing and never
 * written. layer() reads a platform's file the first time it is asked.
 *
 * Limits: nothing in the IDE edits them yet (the platform's page of
 * Platforms and tools, D-054, will); the files are written by hand.
 * Ownership: owns the layers. Thread-safety: UI thread only.
 */
#ifndef IDE_CONFIG_PLATFORM_GLOBALS_H
#define IDE_CONFIG_PLATFORM_GLOBALS_H

#include "ide/config/IDESettings.h"

class IDEPlatformGlobals {
public:
    /* `configDir`: the IDE's configuration directory. */
    explicit IDEPlatformGlobals(const char *configDir);
    ~IDEPlatformGlobals();

    /* `platform`'s settings (one of the IDE's platforms). */
    const IDESettingsLayer &layer(const char *platform);
    /* Why the last file read could not be used ("" if it could). */
    const UIString         &problem() const { return _problem; }
    /* Writes `platform`'s settings as `settings`; false if they are a
     * newer version's or the file cannot be written. */
    bool save(const char *platform, const IDESettingsLayer &settings, CoreError *err);

private:
    struct Entry;
    UIString  _configDir;
    CoreArray _entries;   /* Entry* */
    UIString  _problem;

    Entry *entry(const char *platform);
    void   path(const char *platform, UIString *out) const;
    static void writeSettings(CoreJsonWriter *w, void *user);

    IDEPlatformGlobals(const IDEPlatformGlobals &);
    IDEPlatformGlobals &operator=(const IDEPlatformGlobals &);
};

#endif /* IDE_CONFIG_PLATFORM_GLOBALS_H */
