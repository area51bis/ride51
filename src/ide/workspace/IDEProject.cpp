#include "ide/workspace/IDEProject.h"

#include "app/config_store.h"
#include "core/path.h"
#include "ide/build/IDEToolchains.h"
#include "ide/config/IDESettingsMigration.h"
#include "plat/fs.h"

#include <ctype.h>
#include <string.h>

const char IDEProject::FILE_NAME[] = "ride51.json";

/* An entry of a list: its name, its settings and (a run configuration's, a target's)
 * members it does not know; a target's platform and its own settings for build
 * configurations (`configs`: Named*, each named after its configuration). A resource's
 * properties are one too: its file (or folder, or "*"), those for every target, a
 * platform's own (`platforms`, each named after its platform's short name) and a target's
 * (`configs`, each named after its target). */
struct IDEProject::Named {
    UIString         name;
    IDESettingsLayer settings;
    IDESettingsLayer extra;
    UIString         platform;
    CoreArray        configs;
    CoreArray        platforms;

    Named()
    {
        core_array_init(&configs, sizeof(Named *));
        core_array_init(&platforms, sizeof(Named *));
    }
    ~Named()
    {
        clearNamed(&configs);
        core_array_fini(&configs);
        clearNamed(&platforms);
        core_array_fini(&platforms);
    }
};

/* A list: what its entries are called. */
struct IDEProject::ListInfo {
    const char *what;
};

const IDEProject::ListInfo IDEProject::LISTS[IDE_LIST_COUNT] = {
    { "build configuration" },
    { "target" },
    { "run configuration" },
};

/* A member of the file: how it is read and written, and its default as
 * the compact JSON the writer makes (NULL: none, always written). A
 * member is written when the file had it or it is not its default. */
struct IDEProject::Member {
    const char *key;
    bool (IDEProject::*read)(const CoreJsonValue &value, CoreError *err);
    void (IDEProject::*write)(CoreJsonWriter *w) const;
    const char *defaultJson;
};

const IDEProject::Member IDEProject::MEMBERS[] = {
    { "name", &IDEProject::readName, &IDEProject::writeName, "\"\"" },
    { "sources", &IDEProject::readSources, &IDEProject::writeSources, "[\"./src\"]" },
    { "main", &IDEProject::readMain, &IDEProject::writeMain, "\"\"" },
    { "resources", &IDEProject::readResources, &IDEProject::writeResources, "[\"./res/*\"]" },
    { "resourceKinds", &IDEProject::readResourceKinds, &IDEProject::writeResourceKinds, "{}" },
    { "dist", &IDEProject::readDist, &IDEProject::writeDist, "\"./dist\"" },
    { "settings", &IDEProject::readSettings, &IDEProject::writeSettings, "{}" },
    { "configs", &IDEProject::readConfigs, &IDEProject::writeConfigs,
      "{\"debug\":{\"build.optimize\":\"none\",\"build.debugInfo\":\"full\"},"
      "\"release\":{\"build.optimize\":\"speed\",\"build.debugInfo\":\"none\","
      "\"build.defines\":[\"NDEBUG\"]}}" },
    { "targets", &IDEProject::readTargets, &IDEProject::writeTargets, NULL },
    { "run", &IDEProject::readRuns, &IDEProject::writeRuns,
      "[{\"name\":\"Default\",\"settings\":{}}]" },
    { "codeStyle", &IDEProject::readCodeStyle, &IDEProject::writeCodeStyle, "{}" },
};

static const char FORMAT_KEY[] = "format";

/* Format 1 to 2 (13 §4): the catalog's libraries are items of build.libraries (D-097). */
static CoreJsonValue *migrate(CoreArena *arena, const CoreJsonValue *root, int64_t from,
                              void *user, CoreError *err)
{
    CORE_UNUSED(from);
    CORE_UNUSED(user);
    CORE_UNUSED(err);
    return IDESettingsMigration::librariesToList(arena, root);
}

/* ---- Life --------------------------------------------------------------------- */

IDEProject::IDEProject() : _given(0)
{
    int l;
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        core_array_init(&_lists[l], sizeof(Named *));
    }
    core_array_init(&_resourceEntries, sizeof(Named *));
    core_array_init(&_resourceKinds, sizeof(Named *));
    reset("");
}

IDEProject::~IDEProject()
{
    int l;
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        clearNamed(&_lists[l]);
        core_array_fini(&_lists[l]);
    }
    clearNamed(&_resourceEntries);
    core_array_fini(&_resourceEntries);
    clearNamed(&_resourceKinds);
    core_array_fini(&_resourceKinds);
}

void IDEProject::clearNamed(CoreArray *list)
{
    size_t i;
    for (i = 0; i < list->count; i++) {
        delete *CORE_ARRAY_AT(list, Named *, i);
    }
    core_array_clear(list);
}

IDEProject::Named *IDEProject::addNamed(CoreArray *list, const char *name)
{
    Named *named = new Named;
    named->name.set(name);
    named->settings.setSource(_file.cStr());
    core_array_append(list, &named);
    return named;
}

IDEProject::Named *IDEProject::named(IDEProjectList list, int index) const
{
    return *CORE_ARRAY_AT(&_lists[list], Named *, index);
}

/* Every member at its default, in `dir`; no targets. */
void IDEProject::reset(const char *dir)
{
    size_t    i;
    CoreArena arena;
    CoreStr   dirName = core_path_filename(core_str_from_cstr(dir));

    _dir.set(dir);
    _dirName.set(dirName.ptr, dirName.len);
    clearNamed(&_lists[IDE_LIST_TARGET]);
    _extra.clear();
    _settings.setSource(_file.cStr());
    core_arena_init(&arena, 4096);
    for (i = 0; i < CORE_ARRAY_COUNT(MEMBERS); i++) {
        const CoreJsonValue *value;
        if (!MEMBERS[i].defaultJson) {
            continue;
        }
        value = core_json_parse(&arena, MEMBERS[i].defaultJson,
                                strlen(MEMBERS[i].defaultJson), NULL, NULL);
        CORE_ASSERT(value != NULL);
        (this->*MEMBERS[i].read)(*value, NULL);
    }
    core_arena_fini(&arena);
    _given = 0;
}

void IDEProject::create(const char *dir, const char *platform)
{
    CoreStrBuf file;
    core_strbuf_init(&file);
    core_strbuf_append_cstr(&file, dir);
    core_path_append(&file, CORE_STR_LIT(FILE_NAME));
    _file.set(core_strbuf_cstr(&file));
    core_strbuf_fini(&file);
    reset(dir);
    if (platform[0]) {
        add(IDE_LIST_TARGET, platform, -1, platform);
    }
}

/* `to` takes `from`'s settings, members, platform and own configurations. */
void IDEProject::copyInto(Named *to, const Named &from, const char *source)
{
    to->settings.assign(from.settings);
    to->settings.setSource(source);
    to->extra.assign(from.extra);
    to->platform = from.platform;
    clearNamed(&to->configs);
    copyNamed(&to->configs, from.configs);
    clearNamed(&to->platforms);
    copyNamed(&to->platforms, from.platforms);
}

void IDEProject::copyNamed(CoreArray *to, const CoreArray &from)
{
    size_t i;
    for (i = 0; i < from.count; i++) {
        const Named *other = *CORE_ARRAY_AT(&from, Named *, i);
        Named       *named = new Named;
        named->name = other->name;
        copyInto(named, *other, other->settings.source().cStr());
        core_array_append(to, &named);
    }
}

void IDEProject::assign(const IDEProject &other)
{
    int l;
    if (&other == this) {
        return;
    }
    _file = other._file;
    _dir = other._dir;
    _dirName = other._dirName;
    _name = other._name;
    _sources.assign(other._sources);
    _resources.assign(other._resources);
    clearNamed(&_resourceEntries);
    copyNamed(&_resourceEntries, other._resourceEntries);
    clearNamed(&_resourceKinds);
    copyNamed(&_resourceKinds, other._resourceKinds);
    _main = other._main;
    _dist = other._dist;
    _settings.assign(other._settings);
    _codeStyle.assign(other._codeStyle);
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        clearNamed(&_lists[l]);
        copyNamed(&_lists[l], other._lists[l]);
    }
    _given = other._given;
    _extra.assign(other._extra);
}

/* ---- Reading ------------------------------------------------------------------- */

bool IDEProject::load(const char *file, CoreError *err)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    CoreError            why;
    const CoreJsonValue *root = NULL;
    CoreStr              dir = core_path_parent(core_str_from_cstr(file));
    UIString             dirText(dir.ptr, dir.len);
    bool                 ok = false;

    memset(&spec, 0, sizeof spec);
    spec.path = file;
    spec.current_format = FORMAT;
    spec.migrate = migrate;
    spec.keep_invalid = true;
    core_arena_init(&arena, 0);
    core_error_clear(&why);
    _file.set(file);
    reset(dirText.cStr());
    switch (app_config_load(&spec, &arena, &root, &why)) {
    case APP_CONFIG_LOADED:
        ok = readRoot(*root, err);
        break;
    case APP_CONFIG_DEFAULTS:
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: not found", file);
        break;
    case APP_CONFIG_INVALID:
    case APP_CONFIG_RECOVERED:
    case APP_CONFIG_NEWER:
        /* a parse error starts with its line and column */
        core_error_set(err, why.code, "%s:%s%s", file,
                       why.message[0] >= '0' && why.message[0] <= '9' ? "" : " ", why.message);
        break;
    }
    core_arena_fini(&arena);
    if (!ok) {
        _file.set("");
        reset("");
    }
    return ok;
}

bool IDEProject::fail(CoreError *err, const CoreJsonValue &at, const char *why) const
{
    core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s:%u:%u: %s", _file.cStr(),
                   (unsigned)at.line, (unsigned)at.column, why);
    return false;
}

bool IDEProject::readRoot(const CoreJsonValue &root, CoreError *err)
{
    size_t i, m;
    bool   ok = true;

    for (i = 0; i < root.as.object.count && ok; i++) {
        const CoreJsonMember &member = root.as.object.members[i];
        bool known = false;
        for (m = 0; m < CORE_ARRAY_COUNT(MEMBERS) && !known; m++) {
            known = strcmp(MEMBERS[m].key, member.key.ptr) == 0;
            if (known) {
                ok = (this->*MEMBERS[m].read)(*member.value, err);
                _given |= 1u << m;
            }
        }
        if (!known && strcmp(member.key.ptr, FORMAT_KEY) != 0) {
            _extra.set(member.key.ptr, *member.value);
        }
    }
    if (ok && count(IDE_LIST_TARGET) == 0) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: the project has no targets",
                       _file.cStr());
        ok = false;
    }
    return ok;
}

/* A non-empty string, or false with why. */
static bool isText(const CoreJsonValue &v)
{
    return v.type == CORE_JSON_STRING && v.as.string.len > 0 &&
           strlen(v.as.string.ptr) == v.as.string.len;
}

/* `v` as a list of non-empty strings into `out`; false if it is not. */
static bool readList(const CoreJsonValue &v, UIStringList *out)
{
    size_t i;
    out->clear();
    if (v.type != CORE_JSON_ARRAY) {
        return false;
    }
    for (i = 0; i < v.as.array.count; i++) {
        if (!isText(*v.as.array.items[i])) {
            return false;
        }
        out->add(v.as.array.items[i]->as.string.ptr);
    }
    return true;
}

bool IDEProject::readName(const CoreJsonValue &v, CoreError *err)
{
    if (v.type != CORE_JSON_STRING) {
        return fail(err, v, "name must be a string");
    }
    _name.set(v.as.string.ptr);
    return true;
}

bool IDEProject::readSources(const CoreJsonValue &v, CoreError *err)
{
    return readList(v, &_sources) || fail(err, v, "sources must be a list of directories");
}

/* Whether `v` is an object of named objects (none if `empty`); where it is not in `at`, and
 * the member that is not one in `badMember`. */
static bool readLayers(const CoreJsonValue &v, bool empty, const char **badMember,
                       const CoreJsonValue **at)
{
    size_t i;
    *at = &v;
    if (v.type != CORE_JSON_OBJECT || (!empty && v.as.object.count == 0)) {
        return false;
    }
    for (i = 0; i < v.as.object.count; i++) {
        const CoreJsonMember &m = v.as.object.members[i];
        if (m.value->type != CORE_JSON_OBJECT || m.key.len == 0) {
            *at = m.value;
            *badMember = m.key.ptr;
            return false;
        }
    }
    return true;
}

bool IDEProject::readResources(const CoreJsonValue &v, CoreError *err)
{
    size_t i;
    _resources.clear();
    clearNamed(&_resourceEntries);
    if (v.type != CORE_JSON_ARRAY) {
        return fail(err, v, "resources must be a list of files, folders or patterns");
    }
    for (i = 0; i < v.as.array.count; i++) {
        const CoreJsonValue &item = *v.as.array.items[i];
        if (item.type == CORE_JSON_OBJECT) {
            if (!readResource(item, err)) {
                return false;
            }
        } else if (isText(item)) {
            _resources.add(item.as.string.ptr);
        } else {
            return fail(err, item, "a resource must be a file, a folder, a pattern or a "
                                   "resource's properties");
        }
    }
    return true;
}

/* A resource's properties: {"file": ..., "settings": {...}, "platforms": {"snes": {...}},
 * "targets": {"pal": {...}}}. */
bool IDEProject::readResource(const CoreJsonValue &v, CoreError *err)
{
    const CoreJsonValue *file = core_json_object_get(&v, "file");
    if (!file || !isText(*file) || findNamed(_resourceEntries, file->as.string.ptr) >= 0) {
        return fail(err, file ? *file : v,
                    "a resource's properties must name its file, once");
    }
    if (strcmp(file->as.string.ptr, "*") == 0) {
        return fail(err, *file, "all the resources' properties are their kinds' "
                                "(resourceKinds)");
    }
    return readProperties(v, addNamed(&_resourceEntries, file->as.string.ptr), "file", err);
}

/* The kinds' properties (D-156): {"image": {"settings": ..., "platforms": ..., "targets":
 * ...}}, by IDEProjectResources' kinds' ids. */
bool IDEProject::readResourceKinds(const CoreJsonValue &v, CoreError *err)
{
    size_t i;
    clearNamed(&_resourceKinds);
    if (v.type != CORE_JSON_OBJECT) {
        return fail(err, v, "resourceKinds must be an object of resource kinds");
    }
    for (i = 0; i < v.as.object.count; i++) {
        const CoreJsonMember &m = v.as.object.members[i];
        if (IDEProjectResources::kindOfId(m.key.ptr) < 0) {
            return fail(err, *m.value, "resourceKinds: not a kind of resource (image, "
                                       "palette, binary)");
        }
        if (m.value->type != CORE_JSON_OBJECT) {
            return fail(err, *m.value, "a kind's properties must be an object");
        }
        if (!readProperties(*m.value, addNamed(&_resourceKinds, m.key.ptr), NULL, err)) {
            return false;
        }
    }
    return true;
}

/* An object of properties into `entry`: its "settings", "platforms" and "targets", the rest
 * kept (but `own`, the member naming it: "file"). */
bool IDEProject::readProperties(const CoreJsonValue &v, Named *entry, const char *own,
                                CoreError *err)
{
    const CoreJsonValue *settings = core_json_object_get(&v, "settings");
    const CoreJsonValue *platforms = core_json_object_get(&v, "platforms");
    const CoreJsonValue *targets = core_json_object_get(&v, "targets");
    const CoreJsonValue *at;
    const char          *bad = NULL;
    size_t               i;

    if (settings && settings->type != CORE_JSON_OBJECT) {
        return fail(err, *settings, "a resource's settings must be an object");
    }
    if (platforms && !readLayers(*platforms, true, &bad, &at)) {
        return fail(err, *at, "a resource's platforms must be an object of platforms");
    }
    if (targets && !readLayers(*targets, true, &bad, &at)) {
        return fail(err, *at, "a resource's targets must be an object of targets");
    }
    if (settings) {
        entry->settings.read(*settings);
    }
    for (i = 0; platforms && i < platforms->as.object.count; i++) {
        const CoreJsonMember &m = platforms->as.object.members[i];
        addNamed(&entry->platforms, m.key.ptr)->settings.read(*m.value);
    }
    for (i = 0; targets && i < targets->as.object.count; i++) {
        const CoreJsonMember &t = targets->as.object.members[i];
        addNamed(&entry->configs, t.key.ptr)->settings.read(*t.value);
    }
    for (i = 0; i < v.as.object.count; i++) {
        const char *key = v.as.object.members[i].key.ptr;
        if ((!own || strcmp(key, own) != 0) && strcmp(key, "settings") != 0 &&
            strcmp(key, "platforms") != 0 && strcmp(key, "targets") != 0) {
            entry->extra.set(key, *v.as.object.members[i].value);
        }
    }
    return true;
}

bool IDEProject::readMain(const CoreJsonValue &v, CoreError *err)
{
    if (v.type != CORE_JSON_STRING) {
        return fail(err, v, "main must be a file's path");
    }
    _main.set(v.as.string.ptr);
    return true;
}

bool IDEProject::readDist(const CoreJsonValue &v, CoreError *err)
{
    if (!isText(v) || !setDist(v.as.string.ptr)) {
        return fail(err, v, "dist must be a directory inside the project's");
    }
    return true;
}

bool IDEProject::readSettings(const CoreJsonValue &v, CoreError *err)
{
    if (v.type != CORE_JSON_OBJECT) {
        return fail(err, v, "settings must be an object");
    }
    _settings.read(v);
    _settings.setSource(_file.cStr());
    return true;
}

bool IDEProject::readCodeStyle(const CoreJsonValue &v, CoreError *err)
{
    if (v.type != CORE_JSON_OBJECT) {
        return fail(err, v, "codeStyle must be an object");
    }
    _codeStyle.read(&v, _file.cStr());
    return true;
}

bool IDEProject::readConfigs(const CoreJsonValue &v, CoreError *err)
{
    const char          *bad = NULL;
    const CoreJsonValue *at;
    size_t               i;
    if (!readLayers(v, false, &bad, &at)) {
        return fail(err, *at, bad ? "a build configuration must be a named object"
                                  : "configs must be an object of one build configuration or "
                                    "more");
    }
    clearNamed(&_lists[IDE_LIST_CONFIG]);
    for (i = 0; i < v.as.object.count; i++) {
        const CoreJsonMember &m = v.as.object.members[i];
        addNamed(&_lists[IDE_LIST_CONFIG], m.key.ptr)->settings.read(*m.value);
    }
    return true;
}

bool IDEProject::readTargets(const CoreJsonValue &v, CoreError *err)
{
    size_t i;
    if (v.type != CORE_JSON_OBJECT || v.as.object.count == 0) {
        return fail(err, v, "targets must be an object of one target or more");
    }
    clearNamed(&_lists[IDE_LIST_TARGET]);
    for (i = 0; i < v.as.object.count; i++) {
        if (!readTarget(v.as.object.members[i], err)) {
            return false;
        }
    }
    return true;
}

/* A target: {"platform": ..., "settings": {...}, "configs": {"debug": {...}}}. */
bool IDEProject::readTarget(const CoreJsonMember &m, CoreError *err)
{
    const CoreJsonValue &entry = *m.value;
    const CoreJsonValue *platform, *settings, *configs, *at;
    const char          *bad = NULL;
    Named               *target;
    size_t               i;

    if (entry.type != CORE_JSON_OBJECT || !validName(m.key.ptr, NULL)) {
        return fail(err, entry, "a target must be an object named as a build configuration");
    }
    platform = core_json_object_get(&entry, "platform");
    settings = core_json_object_get(&entry, "settings");
    configs = core_json_object_get(&entry, "configs");
    if (!platform || platform->type != CORE_JSON_STRING ||
        !IDEToolchains::isPlatform(platform->as.string.ptr)) {
        CoreStrBuf why;
        int        p;
        core_strbuf_init(&why);
        core_strbuf_append_cstr(&why, "a target's platform must be one of the IDE's (");
        for (p = 0; p < IDEToolchains::platformCount(); p++) {
            core_strbuf_append_fmt(&why, "%s\"%s\"", p > 0 ? ", " : "",
                                   IDEToolchains::platformId(p));
        }
        core_strbuf_append_cstr(&why, ")");
        fail(err, platform ? *platform : entry, core_strbuf_cstr(&why));
        core_strbuf_fini(&why);
        return false;
    }
    if (settings && settings->type != CORE_JSON_OBJECT) {
        return fail(err, *settings, "a target's settings must be an object");
    }
    if (configs && !readLayers(*configs, true, &bad, &at)) {
        return fail(err, *at, "a target's configs must be an object of build configurations");
    }
    target = addNamed(&_lists[IDE_LIST_TARGET], m.key.ptr);
    target->platform.set(platform->as.string.ptr);
    if (settings) {
        target->settings.read(*settings);
    }
    for (i = 0; configs && i < configs->as.object.count; i++) {
        const CoreJsonMember &c = configs->as.object.members[i];
        addNamed(&target->configs, c.key.ptr)->settings.read(*c.value);
    }
    for (i = 0; i < entry.as.object.count; i++) {
        const char *key = entry.as.object.members[i].key.ptr;
        if (strcmp(key, "platform") != 0 && strcmp(key, "settings") != 0 &&
            strcmp(key, "configs") != 0) {
            target->extra.set(key, *entry.as.object.members[i].value);
        }
    }
    return true;
}

bool IDEProject::readRuns(const CoreJsonValue &v, CoreError *err)
{
    size_t i, j;
    if (v.type != CORE_JSON_ARRAY || v.as.array.count == 0) {
        return fail(err, v, "run must be a list of one run configuration or more");
    }
    clearNamed(&_lists[IDE_LIST_RUN]);
    for (i = 0; i < v.as.array.count; i++) {
        const CoreJsonValue &entry = *v.as.array.items[i];
        const CoreJsonValue *name = core_json_object_get(&entry, "name");
        const CoreJsonValue *settings = core_json_object_get(&entry, "settings");
        Named *run;
        if (!name || !isText(*name)) {
            return fail(err, entry, "a run configuration must have a name");
        }
        if (find(IDE_LIST_RUN, name->as.string.ptr) >= 0) {
            return fail(err, *name, "two run configurations have that name");
        }
        if (settings && settings->type != CORE_JSON_OBJECT) {
            return fail(err, *settings, "a run configuration's settings must be an object");
        }
        run = addNamed(&_lists[IDE_LIST_RUN], name->as.string.ptr);
        if (settings) {
            run->settings.read(*settings);
        }
        for (j = 0; j < entry.as.object.count; j++) {
            const CoreJsonMember &m = entry.as.object.members[j];
            if (strcmp(m.key.ptr, "name") != 0 && strcmp(m.key.ptr, "settings") != 0) {
                run->extra.set(m.key.ptr, *m.value);
            }
        }
    }
    return true;
}

/* ---- Writing ------------------------------------------------------------------- */

static void writeString(CoreJsonWriter *w, const UIString &s)
{
    core_json_write_string(w, core_str_make(s.cStr(), s.length()));
}

static void writeList(CoreJsonWriter *w, const UIStringList &list)
{
    int i;
    core_json_write_begin_array(w);
    for (i = 0; i < list.count(); i++) {
        writeString(w, list.at(i));
    }
    core_json_write_end_array(w);
}

void IDEProject::writeName(CoreJsonWriter *w) const { writeString(w, _name); }
void IDEProject::writeSources(CoreJsonWriter *w) const { writeList(w, _sources); }
void IDEProject::writeMain(CoreJsonWriter *w) const { writeString(w, _main); }
void IDEProject::writeDist(CoreJsonWriter *w) const { writeString(w, _dist); }
void IDEProject::writeSettings(CoreJsonWriter *w) const { _settings.write(w); }

void IDEProject::writeCodeStyle(CoreJsonWriter *w) const { _codeStyle.write(w); }

/* The entries of `list` as an object of their settings, each by its name. */
static void writeLayers(CoreJsonWriter *w, const IDEProject &project, IDEProjectList list)
{
    int i;
    core_json_write_begin_object(w);
    for (i = 0; i < project.count(list); i++) {
        core_json_write_key(w, core_str_from_cstr(project.name(list, i)));
        project.layer(list, i).write(w);
    }
    core_json_write_end_object(w);
}

/* `key` and the layers of `own` that have settings, each by its name (none: nothing). */
void IDEProject::writeOwn(CoreJsonWriter *w, const char *key, const CoreArray &own)
{
    bool   any = false;
    size_t i;
    for (i = 0; i < own.count; i++) {
        const Named *o = *CORE_ARRAY_AT(&own, Named *, i);
        if (o->settings.count() == 0) {
            continue;
        }
        if (!any) {
            core_json_write_key(w, core_str_from_cstr(key));
            core_json_write_begin_object(w);
            any = true;
        }
        core_json_write_key(w, core_str_from_cstr(o->name.cStr()));
        o->settings.write(w);
    }
    if (any) {
        core_json_write_end_object(w);
    }
}

/* The members an entry does not know. */
static void writeExtra(CoreJsonWriter *w, const IDESettingsLayer &extra)
{
    int j;
    for (j = 0; j < extra.count(); j++) {
        core_json_write_key(w, core_str_from_cstr(extra.key(j)));
        core_json_write_value(w, &extra.value(j));
    }
}

void IDEProject::writeConfigs(CoreJsonWriter *w) const
{
    writeLayers(w, *this, IDE_LIST_CONFIG);
}

/* Each target: its platform, its settings and its own for the build configurations that
 * have any. */
void IDEProject::writeTargets(CoreJsonWriter *w) const
{
    int i;
    core_json_write_begin_object(w);
    for (i = 0; i < count(IDE_LIST_TARGET); i++) {
        const Named *t = named(IDE_LIST_TARGET, i);
        core_json_write_key(w, core_str_from_cstr(t->name.cStr()));
        core_json_write_begin_object(w);
        core_json_write_key(w, CORE_STR_LIT("platform"));
        writeString(w, t->platform);
        core_json_write_key(w, CORE_STR_LIT("settings"));
        t->settings.write(w);
        writeOwn(w, "configs", t->configs);
        writeExtra(w, t->extra);
        core_json_write_end_object(w);
    }
    core_json_write_end_object(w);
}

/* Whether an entry of properties has any. */
bool IDEProject::hasProperties(const Named &r)
{
    bool   any = r.settings.count() > 0 || r.extra.count() > 0;
    size_t t;
    for (t = 0; t < r.configs.count; t++) {
        any |= (*CORE_ARRAY_AT(&r.configs, Named *, t))->settings.count() > 0;
    }
    for (t = 0; t < r.platforms.count; t++) {
        any |= (*CORE_ARRAY_AT(&r.platforms, Named *, t))->settings.count() > 0;
    }
    return any;
}

/* An entry's "settings", "platforms", "targets" and the rest it kept, in an object begun. */
void IDEProject::writeProperties(CoreJsonWriter *w, const Named &r)
{
    if (r.settings.count() > 0) {
        core_json_write_key(w, CORE_STR_LIT("settings"));
        r.settings.write(w);
    }
    writeOwn(w, "platforms", r.platforms);
    writeOwn(w, "targets", r.configs);
    writeExtra(w, r.extra);
}

/* The folders and patterns, then each resource's properties (those it has). */
void IDEProject::writeResources(CoreJsonWriter *w) const
{
    size_t i;
    int    k;
    core_json_write_begin_array(w);
    for (k = 0; k < _resources.count(); k++) {
        writeString(w, _resources.at(k));
    }
    for (i = 0; i < _resourceEntries.count; i++) {
        const Named *r = *CORE_ARRAY_AT(&_resourceEntries, Named *, i);
        if (!hasProperties(*r)) {
            continue;
        }
        core_json_write_begin_object(w);
        core_json_write_key(w, CORE_STR_LIT("file"));
        writeString(w, r->name);
        writeProperties(w, *r);
        core_json_write_end_object(w);
    }
    core_json_write_end_array(w);
}

/* Each kind's properties (those it has), in the kinds' order. */
void IDEProject::writeResourceKinds(CoreJsonWriter *w) const
{
    int k;
    core_json_write_begin_object(w);
    for (k = 0; k < IDE_RESOURCE_KIND_COUNT; k++) {
        const char *id = IDEProjectResources::kindId((IDEResourceKind)k);
        int         at = findNamed(_resourceKinds, id);
        const Named *r = at >= 0 ? *CORE_ARRAY_AT(&_resourceKinds, Named *, at) : NULL;
        if (r && hasProperties(*r)) {
            core_json_write_key(w, core_str_from_cstr(id));
            core_json_write_begin_object(w);
            writeProperties(w, *r);
            core_json_write_end_object(w);
        }
    }
    core_json_write_end_object(w);
}

void IDEProject::writeRuns(CoreJsonWriter *w) const
{
    int i;
    core_json_write_begin_array(w);
    for (i = 0; i < count(IDE_LIST_RUN); i++) {
        const Named *r = named(IDE_LIST_RUN, i);
        core_json_write_begin_object(w);
        core_json_write_key(w, CORE_STR_LIT("name"));
        writeString(w, r->name);
        core_json_write_key(w, CORE_STR_LIT("settings"));
        r->settings.write(w);
        writeExtra(w, r->extra);
        core_json_write_end_object(w);
    }
    core_json_write_end_array(w);
}

/* The members after "format": each the file had or not at its default,
 * then those it does not know. */
void IDEProject::writeMembers(CoreJsonWriter *w, void *user)
{
    const IDEProject *p = (const IDEProject *)user;
    CoreStrBuf        compact;
    size_t            i;

    core_strbuf_init(&compact);
    for (i = 0; i < CORE_ARRAY_COUNT(MEMBERS); i++) {
        CoreJsonWriter c;
        core_strbuf_clear(&compact);
        core_json_writer_init(&c, &compact, 0);
        (p->*MEMBERS[i].write)(&c);
        if ((p->_given & (1u << i)) || !MEMBERS[i].defaultJson ||
            strcmp(compact.data, MEMBERS[i].defaultJson) != 0) {
            core_json_write_key(w, core_str_from_cstr(MEMBERS[i].key));
            (p->*MEMBERS[i].write)(w);
        }
    }
    writeExtra(w, p->_extra);
    core_strbuf_fini(&compact);
}

bool IDEProject::save(CoreError *err) const
{
    AppConfigSpec spec;
    memset(&spec, 0, sizeof spec);
    spec.path = _file.cStr();
    spec.current_format = FORMAT;
    return app_config_save(&spec, writeMembers, (void *)this, err) == CORE_STATUS_OK;
}

/* ---- Queries ------------------------------------------------------------------- */

const char *IDEProject::name() const
{
    return _name.empty() ? _dirName.cStr() : _name.cStr();
}

bool IDEProject::setDist(const char *path)
{
    CoreStrBuf normal;
    bool       inside;

    core_strbuf_init(&normal);
    core_strbuf_append_cstr(&normal, path);
    core_path_normalize(&normal);
    inside = !core_path_is_absolute(core_strbuf_view(&normal)) &&
             strcmp(normal.data, ".") != 0 && strncmp(normal.data, "..", 2) != 0;
    core_strbuf_fini(&normal);
    if (inside) {
        _dist.set(path);
    }
    return inside;
}

const char *IDEProject::what(IDEProjectList list)
{
    return LISTS[list].what;
}

int IDEProject::count(IDEProjectList list) const
{
    return (int)_lists[list].count;
}

const char *IDEProject::name(IDEProjectList list, int index) const
{
    return named(list, index)->name.cStr();
}

IDESettingsLayer &IDEProject::layer(IDEProjectList list, int index)
{
    return named(list, index)->settings;
}

const IDESettingsLayer &IDEProject::layer(IDEProjectList list, int index) const
{
    return named(list, index)->settings;
}

int IDEProject::findNamed(const CoreArray &list, const char *name)
{
    size_t i;
    for (i = 0; i < list.count; i++) {
        if (strcmp((*CORE_ARRAY_AT(&list, Named *, i))->name.cStr(), name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

int IDEProject::find(IDEProjectList list, const char *name) const
{
    return findNamed(_lists[list], name);
}

const char *IDEProject::targetPlatform(int target) const
{
    return named(IDE_LIST_TARGET, target)->platform.cStr();
}

void IDEProject::targetText(int target, CoreStrBuf *out) const
{
    core_strbuf_append_fmt(out, "%s: %s", name(IDE_LIST_TARGET, target),
                           IDEToolchains::platformName(targetPlatform(target)));
}

void IDEProject::targetPlatforms(UIStringList *out) const
{
    int i;
    for (i = 0; i < count(IDE_LIST_TARGET); i++) {
        if (out->find(targetPlatform(i)) < 0) {
            out->add(targetPlatform(i));
        }
    }
}

IDESettingsLayer &IDEProject::targetConfig(int target, int config)
{
    Named *t = named(IDE_LIST_TARGET, target);
    int    at = findNamed(t->configs, name(IDE_LIST_CONFIG, config));
    return (at >= 0 ? *CORE_ARRAY_AT(&t->configs, Named *, at)
                    : addNamed(&t->configs, name(IDE_LIST_CONFIG, config)))
        ->settings;
}

const IDESettingsLayer *IDEProject::findTargetConfig(int target, int config) const
{
    const Named *t = named(IDE_LIST_TARGET, target);
    int          at = findNamed(t->configs, name(IDE_LIST_CONFIG, config));
    return at >= 0 ? &(*CORE_ARRAY_AT(&t->configs, Named *, at))->settings : NULL;
}

enum { NAME_MAX_CHARS = 32 };

bool IDEProject::validName(const char *name, CoreError *why)
{
    size_t n = strlen(name), i;
    if (n == 0 || n > NAME_MAX_CHARS) {
        core_error_set(why, CORE_STATUS_INVALID_ARGUMENT, "A name has 1 to %d characters",
                       NAME_MAX_CHARS);
        return false;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c >= 0x80 || !(isalnum(c) || c == ' ' || c == '-' || c == '_' || c == '.')) {
            core_error_set(why, CORE_STATUS_INVALID_ARGUMENT,
                           "A name has only letters, digits, blanks, '-', '_' and '.'");
            return false;
        }
    }
    if (!isalnum((unsigned char)name[0]) || name[n - 1] == ' ') {
        core_error_set(why, CORE_STATUS_INVALID_ARGUMENT,
                       "A name starts with a letter or a digit and does not end with a blank");
        return false;
    }
    return true;
}

int IDEProject::add(IDEProjectList list, const char *name, int from, const char *platform)
{
    CoreArray *entries = &_lists[list];
    Named     *entry;
    if (!validName(name, NULL) || findNamed(*entries, name) >= 0 ||
        (list == IDE_LIST_TARGET && !platform && from < 0)) {
        return -1;
    }
    entry = addNamed(entries, name);
    if (from >= 0 && from < (int)entries->count - 1) {
        copyInto(entry, *named(list, from), _file.cStr());
    }
    if (platform) {
        entry->platform.set(platform);
    }
    if (list == IDE_LIST_CONFIG && from >= 0) {
        /* the targets' own settings for it, a copy of theirs for `from` */
        int t;
        for (t = 0; t < count(IDE_LIST_TARGET); t++) {
            const IDESettingsLayer *own = findTargetConfig(t, from);
            if (own) {
                targetConfig(t, (int)entries->count - 1).assign(*own);
            }
        }
    }
    return (int)entries->count - 1;
}

/* The entries that keep settings of their own for each entry of `list`, by its name, in lists
 * `which` 0 and 1: the targets for build configurations; the resources' and the kinds'
 * properties for targets. */
const CoreArray *IDEProject::ownersOf(IDEProjectList list, int which) const
{
    static const CoreArray none = { NULL, 0, 0, sizeof(Named *) };
    return list == IDE_LIST_CONFIG && which == 0   ? &_lists[IDE_LIST_TARGET]
           : list == IDE_LIST_TARGET && which == 0 ? &_resourceEntries
           : list == IDE_LIST_TARGET && which == 1 ? &_resourceKinds
                                                   : &none;
}

bool IDEProject::rename(IDEProjectList list, int index, const char *name)
{
    int other = find(list, name);
    int t, w;
    if (!validName(name, NULL) || (other >= 0 && other != index)) {
        return false;
    }
    for (w = 0; w < 2; w++) {
        for (t = 0; t < (int)ownersOf(list, w)->count; t++) {
            Named *owner = *CORE_ARRAY_AT(ownersOf(list, w), Named *, t);
            int    own = findNamed(owner->configs, this->name(list, index));
            if (own >= 0) {
                (*CORE_ARRAY_AT(&owner->configs, Named *, own))->name.set(name);
            }
        }
    }
    named(list, index)->name.set(name);
    return true;
}

bool IDEProject::remove(IDEProjectList list, int index)
{
    CoreArray *entries = &_lists[list];
    int        t, w;
    if (entries->count <= 1) {
        return false;
    }
    for (w = 0; w < 2; w++) {
        for (t = 0; t < (int)ownersOf(list, w)->count; t++) {
            Named *owner = *CORE_ARRAY_AT(ownersOf(list, w), Named *, t);
            int    own = findNamed(owner->configs, name(list, index));
            if (own >= 0) {
                delete *CORE_ARRAY_AT(&owner->configs, Named *, own);
                core_array_remove(&owner->configs, (size_t)own);
            }
        }
    }
    delete named(list, index);
    core_array_remove(entries, (size_t)index);
    return true;
}

void IDEProject::absolute(const char *path, UIString *out) const
{
    CoreStrBuf full;
    core_strbuf_init(&full);
    core_path_resolve(&full, core_str_make(_dir.cStr(), _dir.length()), core_str_from_cstr(path));
    out->set(core_strbuf_cstr(&full));
    core_strbuf_fini(&full);
}

void IDEProject::buildDir(int config, int target, UIString *out) const
{
    CoreStrBuf dir;
    core_strbuf_init(&dir);
    core_strbuf_append_cstr(&dir, _dir.cStr());
    core_path_append(&dir, CORE_STR_LIT("build"));
    core_path_append(&dir, core_str_from_cstr(name(IDE_LIST_TARGET, target)));
    core_path_append(&dir, core_str_from_cstr(name(IDE_LIST_CONFIG, config)));
    out->set(core_strbuf_cstr(&dir));
    core_strbuf_fini(&dir);
}

void IDEProject::distDir(int target, UIString *out) const
{
    CoreStrBuf dir;
    absolute(_dist.cStr(), out);
    core_strbuf_init(&dir);
    core_strbuf_append_cstr(&dir, out->cStr());
    core_path_append(&dir, core_str_from_cstr(name(IDE_LIST_TARGET, target)));
    out->set(core_strbuf_cstr(&dir));
    core_strbuf_fini(&dir);
}

void IDEProject::resolve(int config, int target, int run,
                         const IDESettingsLayer *platformGlobals, IDEResolvedConfig *out) const
{
    const IDESettingsLayer *layers[IDE_ORIGIN_COUNT];
    UIStringList            shared;
    layers[IDE_ORIGIN_DEFAULT] = NULL;
    layers[IDE_ORIGIN_PLATFORM] = platformGlobals;
    layers[IDE_ORIGIN_PROJECT] = &_settings;
    layers[IDE_ORIGIN_CONFIG] = config >= 0 ? &layer(IDE_LIST_CONFIG, config) : NULL;
    layers[IDE_ORIGIN_TARGET] = &layer(IDE_LIST_TARGET, target);
    layers[IDE_ORIGIN_TARGET_CONFIG] = config >= 0 ? findTargetConfig(target, config) : NULL;
    layers[IDE_ORIGIN_RUN] = run >= 0 ? &layer(IDE_LIST_RUN, run) : NULL;
    targetPlatforms(&shared);
    out->resolve(targetPlatform(target), layers, &shared);
}

/* ---- Resources' properties ------------------------------------------------- */

/* An entry's layer of `scope`, of the platform or target `name`; made when it has none. */
IDESettingsLayer &IDEProject::ownLayer(Named *entry, IDEResourceScope scope, const char *name)
{
    CoreArray *own = scope == IDE_SCOPE_PLATFORM ? &entry->platforms : &entry->configs;
    int        at;
    if (scope == IDE_SCOPE_ALL) {
        return entry->settings;
    }
    at = findNamed(*own, name);
    return (at >= 0 ? *CORE_ARRAY_AT(own, Named *, at) : addNamed(own, name))->settings;
}

/* The same, or NULL when it has none (or no entry). */
const IDESettingsLayer *IDEProject::findOwnLayer(const Named *entry, IDEResourceScope scope,
                                                 const char *name)
{
    const CoreArray *own;
    int              at;
    if (!entry || scope == IDE_SCOPE_ALL) {
        return entry ? &entry->settings : NULL;
    }
    own = scope == IDE_SCOPE_PLATFORM ? &entry->platforms : &entry->configs;
    at = findNamed(*own, name);
    return at >= 0 ? &(*CORE_ARRAY_AT(own, Named *, at))->settings : NULL;
}

IDESettingsLayer &IDEProject::resourceLayer(const char *file, IDEResourceScope scope,
                                            const char *name)
{
    int at = findNamed(_resourceEntries, file);
    return ownLayer(at >= 0 ? *CORE_ARRAY_AT(&_resourceEntries, Named *, at)
                            : addNamed(&_resourceEntries, file),
                    scope, name);
}

const IDESettingsLayer *IDEProject::findResourceLayer(const char *file, IDEResourceScope scope,
                                                      const char *name) const
{
    int at = findNamed(_resourceEntries, file);
    return findOwnLayer(at >= 0 ? *CORE_ARRAY_AT(&_resourceEntries, Named *, at) : NULL, scope,
                        name);
}

IDESettingsLayer &IDEProject::kindLayer(IDEResourceKind kind, IDEResourceScope scope,
                                        const char *name)
{
    const char *id = IDEProjectResources::kindId(kind);
    int         at = findNamed(_resourceKinds, id);
    return ownLayer(at >= 0 ? *CORE_ARRAY_AT(&_resourceKinds, Named *, at)
                            : addNamed(&_resourceKinds, id),
                    scope, name);
}

const IDESettingsLayer *IDEProject::findKindLayer(IDEResourceKind kind, IDEResourceScope scope,
                                                  const char *name) const
{
    int at = findNamed(_resourceKinds, IDEProjectResources::kindId(kind));
    return findOwnLayer(at >= 0 ? *CORE_ARRAY_AT(&_resourceKinds, Named *, at) : NULL, scope,
                        name);
}

const char *IDEProject::resourceFile(int index) const
{
    return (*CORE_ARRAY_AT(&_resourceEntries, Named *, index))->name.cStr();
}

bool IDEProject::moveResources(const char *from, const char *to)
{
    size_t n = strlen(from), i;
    bool   moved = false;
    for (i = _resourceEntries.count; i-- > 0;) {
        Named      *entry = *CORE_ARRAY_AT(&_resourceEntries, Named *, i);
        const char *file = entry->name.cStr();
        if (strncmp(file, from, n) != 0 || (file[n] != '\0' && file[n] != '/')) {
            continue;
        }
        moved = true;
        if (to) {
            CoreStrBuf name;
            core_strbuf_init(&name);
            core_strbuf_append_fmt(&name, "%s%s", to, file + n);
            entry->name.set(core_strbuf_cstr(&name));
            core_strbuf_fini(&name);
        } else {
            delete entry;
            core_array_remove(&_resourceEntries, i);
        }
    }
    return moved;
}

void IDEProject::resolveResource(IDEResourceKind kind, const char *file, int target,
                                 IDEResolvedConfig *out, int edited) const
{
    const IDESettingsLayer *layers[IDE_RESOURCE_ORIGIN_COUNT];
    const char             *names[IDE_SCOPE_COUNT];
    UIStringList            shared;
    int                     s;
    names[IDE_SCOPE_ALL] = "";
    names[IDE_SCOPE_PLATFORM] = IDEToolchains::platformShortName(targetPlatform(target));
    names[IDE_SCOPE_TARGET] = name(IDE_LIST_TARGET, target);
    layers[IDE_RESOURCE_ORIGIN_DEFAULT] = NULL;
    for (s = 0; s < IDE_SCOPE_COUNT; s++) {
        int k = IDE_RESOURCE_ORIGIN_KIND + s, f = IDE_RESOURCE_ORIGIN_FILE + s;
        layers[k] = edited < 0 || k < edited
                        ? findKindLayer(kind, (IDEResourceScope)s, names[s]) : NULL;
        layers[f] = file && (edited < 0 || f < edited)
                        ? findResourceLayer(file, (IDEResourceScope)s, names[s]) : NULL;
    }
    targetPlatforms(&shared);
    out->resolveResource(targetPlatform(target), layers, IDE_RESOURCE_ORIGIN_COUNT,
                         (1u << IDE_RESOURCE_ORIGIN_KIND) | (1u << IDE_RESOURCE_ORIGIN_FILE),
                         &shared);
}

/* ---- Files ---------------------------------------------------------------- */

/* Whether `name` is one of `mask`'s ("*.c;*.h"; empty: every name). */
static bool masked(const char *mask, CoreStr name)
{
    const char *p = mask;
    if (!mask[0]) {
        return true;
    }
    while (*p) {
        const char *end = strchr(p, ';');
        size_t      n = end ? (size_t)(end - p) : strlen(p);
        CoreStr     pattern = core_str_make(p, n);
        while (pattern.len > 0 && pattern.ptr[0] == ' ') {
            pattern.ptr++;
            pattern.len--;
        }
        if (pattern.len > 0 && core_path_match(pattern, name, true)) {
            return true;
        }
        p += n + (end != NULL);
    }
    return false;
}

struct Walk {
    CoreStrBuf          dir;
    const char         *mask;
    const UIStringList *skip;
    int                 max;
    UIStringList       *files;
    UIStringList        subdirs;
};

static bool walkEntry(const char *name, bool isDir, void *user)
{
    Walk      *w = (Walk *)user;
    CoreStrBuf path;
    if (name[0] == '.') {
        return true;   /* hidden */
    }
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, core_strbuf_cstr(&w->dir));
    core_path_append(&path, core_str_from_cstr(name));
    if (isDir) {
        if (w->skip->find(core_strbuf_cstr(&path)) < 0) {
            w->subdirs.add(core_strbuf_cstr(&path));
        }
    } else if (masked(w->mask, core_str_from_cstr(name))) {
        w->files->add(core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
    return w->files->count() < w->max;
}

void ideListTree(const char *dir, const char *mask, const UIStringList &skip, int max,
                 UIStringList *out)
{
    Walk w;
    int  i;
    core_strbuf_init(&w.dir);
    core_strbuf_append_cstr(&w.dir, dir);
    w.mask = mask;
    w.skip = &skip;
    w.max = max;
    w.files = out;
    plat_dir_list(dir, walkEntry, &w, NULL);
    core_strbuf_fini(&w.dir);
    for (i = 0; i < w.subdirs.count() && out->count() < max; i++) {
        ideListTree(w.subdirs.at(i).cStr(), mask, skip, max, out);
    }
}

void IDEProject::files(const char *mask, int max, UIStringList *out) const
{
    UIStringList skip, roots;
    UIString     path;
    absolute("build", &path);
    skip.add(path.cStr());
    absolute(_dist.cStr(), &path);
    skip.add(path.cStr());
    for (int g = 0; g < 2; g++) {
        const UIStringList &dirs = g == 0 ? _sources : _resources;
        for (int i = 0; i < dirs.count(); i++) {
            absolute(dirs.at(i).cStr(), &path);
            if (roots.find(path.cStr()) < 0) {
                roots.add(path.cStr());
            }
        }
    }
    for (int i = 0; i < roots.count(); i++) {
        ideListTree(roots.at(i).cStr(), mask, skip, max, out);
    }
}
