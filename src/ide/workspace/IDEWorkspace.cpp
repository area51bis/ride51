#include "ide/workspace/IDEWorkspace.h"

#include "app/config_store.h"
#include "core/alloc.h"
#include "core/path.h"
#include "ide/build/IDEToolchains.h"
#include "plat/fs.h"

#include <string.h>

const char IDEWorkspace::STATE_FILE[] = ".ride51/workspace.json";

static const int  STATE_FORMAT = 1;
/* The state file's members naming the active entries, by IDEProjectList. */
static const char *const STATE_KEYS[IDE_LIST_COUNT] = { "config", "target", "run" };
static const char LOOSE_PLATFORM[] = "msdos";   /* the global selector, for now */

IDEWorkspaceListener::~IDEWorkspaceListener() {}

IDEWorkspace::IDEWorkspace(IDEPlatformGlobals *globals)
    : _globals(globals), _editor(NULL), _open(false), _trusted(false),
      _globalPlatform(LOOSE_PLATFORM)
{
    for (int l = 0; l < IDE_LIST_COUNT; l++) {
        _active[l] = 0;
    }
    core_array_init(&_listeners, sizeof(IDEWorkspaceListener *));
    core_array_init(&_stateClients, sizeof(IDEWorkspaceState *));
}

IDEWorkspace::~IDEWorkspace()
{
    core_array_fini(&_stateClients);
    core_array_fini(&_listeners);
}

void IDEWorkspace::editorSettings(const char *language, IDEResolvedConfig *out) const
{
    IDEEditorLayers::resolve(_editor, _open ? &_project.codeStyle() : NULL, language,
                             IDE_EDITOR_ORIGIN_COUNT, out);
}

void IDEWorkspace::addListener(IDEWorkspaceListener *listener)
{
    core_array_append(&_listeners, &listener);
}

void IDEWorkspace::removeListener(IDEWorkspaceListener *listener)
{
    size_t i;
    for (i = 0; i < _listeners.count; i++) {
        if (*CORE_ARRAY_AT(&_listeners, IDEWorkspaceListener *, i) == listener) {
            core_array_remove(&_listeners, i);
            return;
        }
    }
}

IDEWorkspaceState::~IDEWorkspaceState() {}

void IDEWorkspace::addStateClient(IDEWorkspaceState *client)
{
    core_array_append(&_stateClients, &client);
}

void IDEWorkspace::removeStateClient(IDEWorkspaceState *client)
{
    for (size_t i = 0; i < _stateClients.count; i++) {
        if (*CORE_ARRAY_AT(&_stateClients, IDEWorkspaceState *, i) == client) {
            core_array_remove(&_stateClients, i);
            return;
        }
    }
}

void IDEWorkspace::setLooseStateFile(const char *path)
{
    _looseState.set(path);
    if (!_open) {
        readState();
    }
}

void IDEWorkspace::saveState() const
{
    writeState();
}

void IDEWorkspace::changed(unsigned what)
{
    size_t i;
    for (i = 0; i < _listeners.count; i++) {
        (*CORE_ARRAY_AT(&_listeners, IDEWorkspaceListener *, i))->workspaceChanged(*this, what);
    }
}

/* ---- Opening and closing ------------------------------------------------------- */

bool IDEWorkspace::open(const char *file, CoreError *err, bool trusted)
{
    IDEProject loaded;
    if (!loaded.load(file, err)) {
        return false;
    }
    _project.assign(loaded);
    _open = true;
    _trusted = trusted;
    readState();
    changed(IDE_WORKSPACE_PROJECT | IDE_WORKSPACE_ACTIVE | IDE_WORKSPACE_CONTENTS);
    return true;
}

void IDEWorkspace::close()
{
    if (!_open) {
        return;
    }
    _open = false;
    _trusted = false;
    _project.create("", "");
    readState();   /* the loose files' */
    changed(IDE_WORKSPACE_PROJECT | IDE_WORKSPACE_ACTIVE | IDE_WORKSPACE_CONTENTS);
}

void IDEWorkspace::trust()
{
    if (_open && !_trusted) {
        _trusted = true;
        changed(IDE_WORKSPACE_TRUST);
    }
}

bool IDEWorkspace::save(CoreError *err)
{
    if (!_open || !_project.save(err)) {
        return false;
    }
    changed(IDE_WORKSPACE_CONTENTS);
    return true;
}

/* Where setSetting() keeps `key` in the open project. */
static IDESettingsLayer &settingLayer(IDEProject &project, const int active[IDE_LIST_COUNT],
                                      const char *key)
{
    IDESettingsLayer *layers[3];
    int               i;
    if (IDESettingsSchema::isRunKey(key)) {
        return project.layer(IDE_LIST_RUN, active[IDE_LIST_RUN]);
    }
    /* highest first */
    layers[0] = &project.targetConfig(active[IDE_LIST_TARGET], active[IDE_LIST_CONFIG]);
    layers[1] = &project.layer(IDE_LIST_TARGET, active[IDE_LIST_TARGET]);
    layers[2] = &project.layer(IDE_LIST_CONFIG, active[IDE_LIST_CONFIG]);
    for (i = 0; i < 3; i++) {
        if (layers[i]->find(key)) {
            return *layers[i];
        }
    }
    return project.settings();
}

bool IDEWorkspace::setSetting(const char *key, const char *value, CoreError *err)
{
    if (_open) {
        settingLayer(_project, _active, key).setString(key, value);
        return save(err);
    }
    if (_globals == NULL) {
        return false;
    }
    IDESettingsLayer changedLayer;
    changedLayer.assign(*globals(platform()));
    changedLayer.setString(key, value);
    if (!_globals->save(platform(), changedLayer, err)) {
        return false;
    }
    changed(IDE_WORKSPACE_CONTENTS);
    return true;
}

bool IDEWorkspace::update(const IDEProject &edited, const UIString active[IDE_LIST_COUNT],
                          CoreError *err)
{
    if (!_open) {
        return false;
    }
    _project.assign(edited);
    for (int l = 0; l < IDE_LIST_COUNT; l++) {
        _active[l] = CORE_MAX(_project.find((IDEProjectList)l, active[l].cStr()), 0);
    }
    writeState();
    if (!_project.save(err)) {
        changed(IDE_WORKSPACE_CONTENTS | IDE_WORKSPACE_ACTIVE);
        return false;
    }
    changed(IDE_WORKSPACE_CONTENTS | IDE_WORKSPACE_ACTIVE);
    return true;
}

/* ---- Active entries ------------------------------------------------------------ */

void IDEWorkspace::setActive(IDEProjectList list, int index)
{
    if (_open && index >= 0 && index < _project.count(list) && index != _active[list]) {
        _active[list] = index;
        writeState();
        changed(IDE_WORKSPACE_ACTIVE);
    }
}

void IDEWorkspace::statePath(UIString *out) const
{
    if (_open) {
        _project.absolute(STATE_FILE, out);
    } else {
        *out = _looseState;
    }
}

/* The active configurations from the state file (the first ones when it
 * is missing, damaged or names what the project no longer has), and the
 * clients' parts. */
void IDEWorkspace::readState()
{
    AppConfigSpec        spec;
    CoreArena            arena;
    const CoreJsonValue *root = NULL, *v;
    UIString             path;

    for (int l = 0; l < IDE_LIST_COUNT; l++) {
        _active[l] = 0;
    }
    statePath(&path);
    memset(&spec, 0, sizeof spec);
    spec.path = path.cStr();
    spec.current_format = STATE_FORMAT;
    core_arena_init(&arena, 0);
    if (path.empty() || app_config_load(&spec, &arena, &root, NULL) != APP_CONFIG_LOADED) {
        root = NULL;
    } else if (_open) {
        for (int l = 0; l < IDE_LIST_COUNT; l++) {
            v = core_json_object_get(root, STATE_KEYS[l]);
            if (v && v->type == CORE_JSON_STRING) {
                _active[l] = CORE_MAX(_project.find((IDEProjectList)l, v->as.string.ptr), 0);
            }
        }
    }
    for (size_t i = 0; i < _stateClients.count; i++) {
        (*CORE_ARRAY_AT(&_stateClients, IDEWorkspaceState *, i))
            ->readWorkspaceState(root, _open ? _project.dir().cStr() : "");
    }
    core_arena_fini(&arena);
}

void IDEWorkspace::writeStateMembers(CoreJsonWriter *w, void *user)
{
    const IDEWorkspace *ws = (const IDEWorkspace *)user;
    for (int l = 0; ws->_open && l < IDE_LIST_COUNT; l++) {
        core_json_write_key(w, core_str_from_cstr(STATE_KEYS[l]));
        core_json_write_string(
            w, core_str_from_cstr(ws->_project.name((IDEProjectList)l, ws->_active[l])));
    }
    for (size_t i = 0; i < ws->_stateClients.count; i++) {
        (*CORE_ARRAY_AT(&ws->_stateClients, IDEWorkspaceState *, i))
            ->writeWorkspaceState(w, ws->_open ? ws->_project.dir().cStr() : "");
    }
}

/* The user's state is not worth an error: a project in a place that
 * cannot be written still builds (its build fails there and says so). */
void IDEWorkspace::writeState() const
{
    AppConfigSpec spec;
    UIString      path;
    statePath(&path);
    if (path.empty()) {
        return;   /* no project, no loose state file */
    }
    memset(&spec, 0, sizeof spec);
    spec.path = path.cStr();
    spec.current_format = STATE_FORMAT;
    app_config_save(&spec, writeStateMembers, (void *)this, NULL);
}

/* ---- The context ---------------------------------------------------------------- */

void IDEWorkspace::setLooseFile(const char *path)
{
    const char *before = platform();
    _looseFile.set(path);
    if (strcmp(before, platform()) != 0) {
        changed(IDE_WORKSPACE_ACTIVE);
    }
}

const char *IDEWorkspace::platform() const
{
    return platformOf(_looseFile.cStr());
}

const char *IDEWorkspace::platformOf(const char *file) const
{
    return _open ? _project.targetPlatform(_active[IDE_LIST_TARGET])
                 : IDEToolchains::platformFor(file, _globalPlatform);
}

const IDESettingsLayer *IDEWorkspace::globals(const char *platformId) const
{
    return _globals ? &_globals->layer(platformId) : NULL;
}

void IDEWorkspace::resolve(IDEResolvedConfig *out) const
{
    resolveFor(_looseFile.cStr(), out);
}

void IDEWorkspace::resolveFor(const char *file, IDEResolvedConfig *out) const
{
    const char *platform = platformOf(file);
    if (_open) {
        _project.resolve(_active[IDE_LIST_CONFIG], _active[IDE_LIST_TARGET],
                         _active[IDE_LIST_RUN], globals(platform), out);
    } else {
        const IDESettingsLayer *layers[IDE_ORIGIN_COUNT] = { NULL };
        layers[IDE_ORIGIN_PLATFORM] = globals(platform);
        out->resolve(platform, layers);
    }
}

bool IDEWorkspace::usesMain() const
{
    IDEResolvedConfig   config;
    const IDEToolchain *toolchain;

    resolve(&config);
    toolchain = IDEToolchains::find(config.platform(), config.string("toolchain"));
    return toolchain && IDEToolchains::usesMain(*toolchain, &config);
}

/* ---- New projects ---------------------------------------------------------------- */

bool IDEWorkspace::hasToolchains(const char *platformId)
{
    const IDEToolchain *toolchains[1];
    return IDEToolchains::platformToolchains(platformId, toolchains, 1) > 0;
}

/* The first source of a new project of `toolchain` on `platform` (its profile's starter), or
 * NULL. */
static const IDEToolchainStarter *starterOf(const char *platform, const char *toolchain)
{
    const IDEToolchain *t = IDEToolchains::find(platform, toolchain);
    return t != NULL && t->starter.main != NULL ? &t->starter : NULL;
}

const char *IDEWorkspace::starterFile(const char *platform, const char *toolchain)
{
    const IDEToolchainStarter *starter = starterOf(platform, toolchain);
    return starter ? starter->main : NULL;
}

/* Whether `dir` is missing or empty. */
static bool listOne(const char *name, bool isDir, void *user)
{
    CORE_UNUSED(name);
    CORE_UNUSED(isDir);
    *(bool *)user = true;
    return false;
}

static bool usable(const char *dir)
{
    PlatFileInfo info;
    bool         any = false;
    if (plat_file_info(dir, &info, NULL) != CORE_STATUS_OK) {
        return true;
    }
    return info.is_dir && plat_dir_list(dir, listOne, &any, NULL) == CORE_STATUS_OK && !any;
}

/* Writes template `templateFile` (absolute) to `path`. */
static bool writeTemplate(const char *templateFile, const char *path, CoreError *err)
{
    char  *text = NULL;
    size_t size = 0;
    bool   ok;
    if (plat_file_read_all(templateFile, &text, &size, err) != CORE_STATUS_OK) {
        return false;
    }
    ok = plat_file_write_atomic(path, text, size, err) == CORE_STATUS_OK;
    core_free(text);
    return ok;
}

/* Writes the first source of `toolchain` (its profile's starter) and its other files into the
 * project and sets what it needs. */
bool IDEWorkspace::writeStarter(const IDEToolchain &toolchain, UIString *path, CoreError *err)
{
    const IDEToolchainStarter &starter = toolchain.starter;
    CoreArena                  arena;
    const CoreJsonValue       *settings;
    CoreStrBuf                 relative;
    size_t                     i;

    core_arena_init(&arena, 0);
    settings = core_json_parse(&arena, starter.settings, strlen(starter.settings), NULL, NULL);
    CORE_ASSERT(settings != NULL && settings->type == CORE_JSON_OBJECT);   /* the catalog's */
    for (i = 0; i < settings->as.object.count; i++) {
        _project.settings().set(settings->as.object.members[i].key.ptr,
                                *settings->as.object.members[i].value);
    }
    core_arena_fini(&arena);
    core_strbuf_init(&relative);
    core_strbuf_append_fmt(&relative, "./%s", starter.main);
    if (IDEToolchains::usesMain(toolchain, NULL)) {
        _project.setMain(core_strbuf_cstr(&relative));
    }
    _project.absolute(core_strbuf_cstr(&relative), path);
    core_strbuf_fini(&relative);
    for (const char *const *f = starter.files; f != NULL && *f != NULL; f += 2) {
        UIString other;
        _project.absolute(f[0], &other);
        if (!writeTemplate(f[1], other.cStr(), err)) {
            return false;
        }
    }
    return writeTemplate(starter.templateFile, path->cStr(), err);
}

bool IDEWorkspace::create(const IDENewProjectSpec &spec, UIString *starter, CoreError *err)
{
    static const char *const DIRS[] = { "src", "res" };
    const IDEToolchain *first =
        spec.starter && starterOf(spec.platform.cStr(), spec.toolchain.cStr())
            ? IDEToolchains::find(spec.platform.cStr(), spec.toolchain.cStr())
            : NULL;
    CoreStrBuf          dir, sub;
    UIString            file;
    bool                ok = true;
    size_t              i;

    starter->set("");
    if (!IDEProject::validName(spec.name.cStr(), err)) {
        return false;
    }
    core_strbuf_init(&dir);
    core_strbuf_init(&sub);
    core_strbuf_append_cstr(&dir, spec.location.cStr());
    core_path_append(&dir, core_str_from_cstr(spec.name.cStr()));
    core_path_normalize(&dir);
    if (!usable(core_strbuf_cstr(&dir))) {
        core_error_set(err, CORE_STATUS_ALREADY_EXISTS, "%s exists and is not empty",
                       core_strbuf_cstr(&dir));
        ok = false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(DIRS) && ok; i++) {
        core_strbuf_clear(&sub);
        core_strbuf_append_cstr(&sub, core_strbuf_cstr(&dir));
        core_path_append(&sub, core_str_from_cstr(DIRS[i]));
        ok = plat_dir_create_all(core_strbuf_cstr(&sub), err) == CORE_STATUS_OK;
    }
    if (ok) {
        close();
        _project.create(core_strbuf_cstr(&dir), spec.platform.cStr());
        _project.settings().setString("toolchain", spec.toolchain.cStr());
        ok = (!first || writeStarter(*first, starter, err)) && _project.save(err);
        file = _project.file();
    }
    core_strbuf_fini(&sub);
    core_strbuf_fini(&dir);
    if (!ok) {
        starter->set("");
        _project.create("", "");
        return false;
    }
    return open(file.cStr(), err, true);
}
