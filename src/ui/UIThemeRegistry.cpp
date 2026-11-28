#include "ui/UIThemeRegistry.h"

#include "app/config_store.h"
#include "app/dirs.h"
#include "core/assert.h"
#include "core/arena.h"
#include "core/log.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

#include <stdlib.h>
#include <string.h>

struct UIThemeRegistry::Entry {
    UIString id;
    UIString name;
    UITheme  theme;
    bool     builtin;
};

UIThemeRegistry::UIThemeRegistry()
{
    core_array_init(&_entries, sizeof(Entry *));
}

UIThemeRegistry::~UIThemeRegistry()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        delete *CORE_ARRAY_AT(&_entries, Entry *, i);
    }
    core_array_fini(&_entries);
}


/* The built-in themes (loadBuiltins). */
static CoreArray g_builtins;   /* UIThemeRegistry::Entry* */
static bool      g_builtinsLoaded;

const char *const UIThemeRegistry::DEFAULT_THEME = "borland";

static void ensureBuiltins()
{
    CoreError err;
    if (!g_builtinsLoaded && !UIThemeRegistry::loadBuiltins(&err)) {
        core_panic("%s", err.message);
    }
}

UIThemeRegistry::Entry *UIThemeRegistry::at(int i) const
{
    ensureBuiltins();
    return i < (int)g_builtins.count
               ? *CORE_ARRAY_AT(&g_builtins, Entry *, (size_t)i)
               : *CORE_ARRAY_AT(&_entries, Entry *, (size_t)i - g_builtins.count);
}

int UIThemeRegistry::builtinCount()
{
    ensureBuiltins();
    return (int)g_builtins.count;
}

const char *UIThemeRegistry::builtinId(int i)
{
    ensureBuiltins();
    return (*CORE_ARRAY_AT(&g_builtins, Entry *, (size_t)i))->id.cStr();
}

const char *UIThemeRegistry::builtinName(int i)
{
    ensureBuiltins();
    return (*CORE_ARRAY_AT(&g_builtins, Entry *, (size_t)i))->name.cStr();
}

const UITheme &UIThemeRegistry::builtin(int i)
{
    ensureBuiltins();
    return (*CORE_ARRAY_AT(&g_builtins, Entry *, (size_t)i))->theme;
}

const UITheme &UIThemeRegistry::defaultTheme()
{
    return builtin(0);
}

const char *UIThemeRegistry::id(int i) const
{
    return at(i)->id.cStr();
}

const char *UIThemeRegistry::name(int i) const
{
    return at(i)->name.cStr();
}

const UITheme &UIThemeRegistry::theme(int i) const
{
    return at(i)->theme;
}

bool UIThemeRegistry::isBuiltin(int i) const
{
    return at(i)->builtin;
}

int UIThemeRegistry::find(const char *themeId) const
{
    int i;
    for (i = 0; i < count(); i++) {
        if (at(i)->id.equals(themeId)) {
            return i;
        }
    }
    return -1;
}

bool UIThemeRegistry::add(const char *themeId, const char *themeName, const UITheme &theme)
{
    int i = find(themeId);
    Entry *e;

    if (i >= 0 && isBuiltin(i)) {
        return false;
    }
    e = i >= 0 ? at(i) : new Entry();
    e->id.set(themeId);
    e->name.set(themeName);
    e->theme = theme;
    e->builtin = false;
    if (i < 0) {
        core_array_append(&_entries, &e);
    }
    return true;
}

/* ---- Theme files ------------------------------------------------------- */

static const char *stringMember(const CoreJsonValue *obj, const char *key, const char *fallback)
{
    const CoreJsonValue *v = core_json_object_get(obj, key);
    return v && v->type == CORE_JSON_STRING ? v->as.string.ptr : fallback;
}

/* Applies the "colors" object to `theme`. */
static bool applyColors(const CoreJsonValue *colors, UITheme *theme, const char *path,
                        bool *seen, CoreError *err)
{
    size_t i;

    if (!colors) {
        return true;
    }
    if (colors->type != CORE_JSON_OBJECT) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: \"colors\" must be an object", path);
        return false;
    }
    for (i = 0; i < colors->as.object.count; i++) {
        const CoreJsonMember *m = &colors->as.object.members[i];
        UIRole role;
        UIColor color;
        if (!UITheme::roleFromName(m->key.ptr, &role)) {
            core_log_warn("ui", "%s: unknown role %s ignored", path, m->key.ptr);
            continue;
        }
        if (m->value->type != CORE_JSON_STRING ||
            !UITheme::parseColor(m->value->as.string.ptr, &color)) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %s is not a \"#RRGGBB\" colour", path,
                           m->key.ptr);
            return false;
        }
        theme->setColor(role, color);
        seen[role] = true;
    }
    return true;
}

/* Applies the "options" object to `theme`. */
static bool applyOptions(const CoreJsonValue *options, UITheme *theme, const char *path,
                         CoreError *err)
{
    size_t i;

    if (!options) {
        return true;
    }
    if (options->type != CORE_JSON_OBJECT) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: \"options\" must be an object", path);
        return false;
    }
    for (i = 0; i < options->as.object.count; i++) {
        const CoreJsonMember *m = &options->as.object.members[i];
        const CoreJsonValue *v = m->value;
        UIOption option;
        int value = -1;
        if (!UITheme::optionFromName(m->key.ptr, &option)) {
            core_log_warn("ui", "%s: unknown option %s ignored", path, m->key.ptr);
            continue;
        }
        switch (UITheme::optionKind(option)) {
        case UI_OPTION_INT:
            if (v->type == CORE_JSON_NUMBER && v->as.number.is_integer &&
                v->as.number.integer >= UITheme::optionMin(option) &&
                v->as.number.integer <= UITheme::optionMax(option)) {
                value = (int)v->as.number.integer;
            }
            break;
        case UI_OPTION_BOOL:
            if (v->type == CORE_JSON_BOOL) {
                value = v->as.boolean ? 1 : 0;
            }
            break;
        case UI_OPTION_CHOICE:
            if (v->type == CORE_JSON_STRING) {
                value = UITheme::optionChoice(option, v->as.string.ptr);
            }
            break;
        }
        if (value < 0) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: invalid value for option %s",
                           path, m->key.ptr);
            return false;
        }
        theme->setOption(option, value);
    }
    return true;
}

bool UIThemeRegistry::readFile(const char *path, CoreArena *arena, const CoreJsonValue **root,
                               CoreError *err)
{
    AppConfigSpec spec;
    memset(&spec, 0, sizeof spec);
    spec.path = path;
    spec.current_format = 1;
    switch (app_config_load(&spec, arena, root, err)) {
    case APP_CONFIG_LOADED:
        return true;
    case APP_CONFIG_DEFAULTS:
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: not found", path);
        return false;
    case APP_CONFIG_RECOVERED:
    case APP_CONFIG_NEWER:
    case APP_CONFIG_INVALID:
        break;
    }
    return false;   /* `err` says why */
}

bool UIThemeRegistry::parse(const char *path, const CoreJsonValue *root, UITheme *theme,
                            bool whole, CoreError *err)
{
    bool seen[UI_ROLE_COUNT];
    int  i;
    for (i = 0; i < UI_ROLE_COUNT; i++) {
        seen[i] = false;
    }
    if (!applyColors(core_json_object_get(root, "colors"), theme, path, seen, err) ||
        !applyOptions(core_json_object_get(root, "options"), theme, path, err)) {
        return false;
    }
    for (i = 0; whole && i < UI_ROLE_COUNT; i++) {
        if (!seen[i]) {
            core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: no colour for %s", path,
                           UITheme::roleName((UIRole)i));
            return false;
        }
    }
    return true;
}

/* A file's theme id: its name without the extension. */
static UIString themeIdOf(const char *path)
{
    CoreStr file = core_path_filename(core_str_from_cstr(path));
    CoreStr ext = core_path_extension(file);
    return UIString(file.ptr, file.len - (ext.len > 0 ? ext.len + 1 : 0));
}

bool UIThemeRegistry::loadFile(const char *path, CoreError *err)
{
    CoreArena            arena;
    const CoreJsonValue *root = NULL;
    UIString             themeId = themeIdOf(path);
    const char          *base;
    int                  baseIndex;
    UITheme              theme;
    bool                 ok = false;

    core_arena_init(&arena, 0);
    if (!readFile(path, &arena, &root, err)) {
        core_arena_fini(&arena);
        return false;
    }
    base = stringMember(root, "base", DEFAULT_THEME);
    baseIndex = find(base);
    if (themeId.empty()) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "%s: the file name gives no theme id",
                       path);
    } else if (baseIndex < 0) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: unknown base theme \"%s\"", path, base);
    } else {
        theme = this->theme(baseIndex);
        if (parse(path, root, &theme, false, err)) {
            ok = add(themeId.cStr(), stringMember(root, "name", themeId.cStr()), theme);
            if (!ok) {
                core_error_set(err, CORE_STATUS_ALREADY_EXISTS,
                               "%s: \"%s\" is a built-in theme and cannot be replaced", path,
                               themeId.cStr());
            }
        }
    }
    core_arena_fini(&arena);
    return ok;
}

static bool collectJson(const char *name, bool isDir, void *user)
{
    CoreStr ext = core_path_extension(core_str_from_cstr(name));
    if (!isDir && core_str_eq_cstr(ext, "json")) {
        CoreArray *names = static_cast<CoreArray *>(user);
        UIString *s = new UIString(name);
        core_array_append(names, &s);
    }
    return true;
}

static int compareNames(const void *a, const void *b)
{
    return strcmp((*(UIString *const *)a)->cStr(), (*(UIString *const *)b)->cStr());
}

/* The paths of the "*.json" files of `dir`, in name order, into `paths` (UIStringList). */
static void listJson(const char *dir, UIStringList *paths)
{
    CoreArray names;
    size_t    i;
    core_array_init(&names, sizeof(UIString *));
    plat_dir_list(dir, collectJson, &names, NULL);   /* missing directory: none */
    if (names.count > 1) {
        qsort(names.data, names.count, sizeof(UIString *), compareNames);
    }
    for (i = 0; i < names.count; i++) {
        UIString  *name = *CORE_ARRAY_AT(&names, UIString *, i);
        CoreStrBuf path;
        core_strbuf_init(&path);
        core_strbuf_append_cstr(&path, dir);
        core_path_append(&path, core_str_from_cstr(name->cStr()));
        paths->add(core_strbuf_cstr(&path));
        core_strbuf_fini(&path);
        delete name;
    }
    core_array_fini(&names);
}

int UIThemeRegistry::loadDirectory(const char *dir)
{
    UIStringList paths;
    int          i, loaded = 0;
    listJson(dir, &paths);
    for (i = 0; i < paths.count(); i++) {
        CoreError err;
        if (loadFile(paths.at(i).cStr(), &err)) {
            loaded++;
        } else {
            core_log_warn("ui", "theme not loaded: %s", err.message);
        }
    }
    return loaded;
}

/* Every built-in theme is whole (no base), the default one first. */
bool UIThemeRegistry::loadBuiltins(CoreError *err)
{
    UIStringList paths;
    CoreStrBuf   dir;
    CoreArray    loaded;
    size_t       i;
    bool         ok = true;
    if (g_builtinsLoaded) {
        return true;
    }
    core_strbuf_init(&dir);
    if (app_dir(APP_DIR_THEMES, NULL, &dir, err) != CORE_STATUS_OK) {
        core_strbuf_fini(&dir);
        return false;
    }
    listJson(core_strbuf_cstr(&dir), &paths);
    core_array_init(&loaded, sizeof(Entry *));
    for (i = 0; ok && i < (size_t)paths.count(); i++) {
        const char          *path = paths.at((int)i).cStr();
        CoreArena            arena;
        const CoreJsonValue *root = NULL;
        Entry               *e = new Entry();
        core_arena_init(&arena, 0);
        e->id = themeIdOf(path);
        e->builtin = true;
        ok = readFile(path, &arena, &root, err) && parse(path, root, &e->theme, true, err);
        if (ok) {
            e->name.set(stringMember(root, "name", e->id.cStr()));
            if (e->id.equals(DEFAULT_THEME)) {
                core_array_insert(&loaded, 0, &e);
            } else {
                core_array_append(&loaded, &e);
            }
        } else {
            delete e;
        }
        core_arena_fini(&arena);
    }
    if (ok && (loaded.count == 0 ||
               !(*CORE_ARRAY_AT(&loaded, Entry *, 0))->id.equals(DEFAULT_THEME))) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: no %s.json, the default theme",
                       core_strbuf_cstr(&dir), DEFAULT_THEME);
        ok = false;
    }
    if (ok) {
        g_builtins = loaded;
        g_builtinsLoaded = true;
    } else {
        for (i = 0; i < loaded.count; i++) {
            delete *CORE_ARRAY_AT(&loaded, Entry *, i);
        }
        core_array_fini(&loaded);
    }
    core_strbuf_fini(&dir);
    return ok;
}
