#include "ide/config/IDEPlatformGlobals.h"

#include "app/config_store.h"
#include "core/path.h"
#include "ide/config/IDESettingsMigration.h"

#include <string.h>

/* 2: the catalog's libraries in build.libraries (D-097). */
static const int FORMAT = 2;

/* Format 1 to 2 (13 §4). */
static CoreJsonValue *migrate(CoreArena *arena, const CoreJsonValue *root, int64_t from,
                              void *user, CoreError *err)
{
    CORE_UNUSED(from);
    CORE_UNUSED(user);
    CORE_UNUSED(err);
    return IDESettingsMigration::librariesToList(arena, root);
}

struct IDEPlatformGlobals::Entry {
    UIString         platform;
    IDESettingsLayer settings;
    bool             newer;   /* the file is a newer version's: never written */
};

IDEPlatformGlobals::IDEPlatformGlobals(const char *configDir) : _configDir(configDir)
{
    core_array_init(&_entries, sizeof(Entry *));
}

IDEPlatformGlobals::~IDEPlatformGlobals()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        delete *CORE_ARRAY_AT(&_entries, Entry *, i);
    }
    core_array_fini(&_entries);
}

void IDEPlatformGlobals::path(const char *platform, UIString *out) const
{
    CoreStrBuf p;
    core_strbuf_init(&p);
    core_strbuf_append_cstr(&p, _configDir.cStr());
    core_path_append(&p, CORE_STR_LIT("platforms"));
    core_path_append(&p, core_str_from_cstr(platform));
    core_strbuf_append_cstr(&p, ".json");
    out->set(core_strbuf_cstr(&p));
    core_strbuf_fini(&p);
}

/* `platform`'s entry, read from its file the first time. */
IDEPlatformGlobals::Entry *IDEPlatformGlobals::entry(const char *platform)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    CoreError            why;
    const CoreJsonValue *root = NULL, *settings;
    UIString             file;
    Entry               *e;
    size_t               i;

    for (i = 0; i < _entries.count; i++) {
        e = *CORE_ARRAY_AT(&_entries, Entry *, i);
        if (strcmp(e->platform.cStr(), platform) == 0) {
            return e;
        }
    }
    e = new Entry;
    e->platform.set(platform);
    e->newer = false;
    core_array_append(&_entries, &e);
    path(platform, &file);
    e->settings.setSource(file.cStr());
    memset(&spec, 0, sizeof spec);
    spec.path = file.cStr();
    spec.current_format = FORMAT;
    spec.migrate = migrate;
    core_arena_init(&arena, 0);
    core_error_clear(&why);
    _problem.set("");
    switch (app_config_load(&spec, &arena, &root, &why)) {
    case APP_CONFIG_LOADED:
        settings = core_json_object_get(root, "settings");
        if (settings && settings->type == CORE_JSON_OBJECT) {
            e->settings.read(*settings);
        } else if (settings) {
            _problem.set("its settings are not an object");
        }
        break;
    case APP_CONFIG_DEFAULTS:
        break;
    case APP_CONFIG_NEWER:
        e->newer = true;
        _problem.set(why.message);
        break;
    case APP_CONFIG_RECOVERED:
    case APP_CONFIG_INVALID:
        _problem.set(why.message);
        break;
    }
    core_arena_fini(&arena);
    return e;
}

const IDESettingsLayer &IDEPlatformGlobals::layer(const char *platform)
{
    return entry(platform)->settings;
}

void IDEPlatformGlobals::writeSettings(CoreJsonWriter *w, void *user)
{
    core_json_write_key(w, CORE_STR_LIT("settings"));
    ((const IDESettingsLayer *)user)->write(w);
}

bool IDEPlatformGlobals::save(const char *platform, const IDESettingsLayer &settings,
                              CoreError *err)
{
    Entry        *e = entry(platform);
    AppConfigSpec spec;
    UIString      file;

    if (e->newer) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED,
                       "the settings of %s were written by a newer version", platform);
        return false;
    }
    path(platform, &file);
    memset(&spec, 0, sizeof spec);
    spec.path = file.cStr();
    spec.current_format = FORMAT;
    if (app_config_save(&spec, writeSettings, (void *)&settings, err) != CORE_STATUS_OK) {
        return false;
    }
    e->settings.assign(settings);
    e->settings.setSource(file.cStr());
    return true;
}
