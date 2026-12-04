#include "ide/workspace/IDEWorkspace.h"

#include "app/config_store.h"
#include "core/path.h"
#include "ide/build/IDEToolchains.h"
#include "plat/fs.h"

#include <string.h>

const char IDEWorkspace::STATE_FILE[] = ".ride51/workspace.json";

static const int  STATE_FORMAT = 1;
/* The state file's members naming the active entries, by IDEProjectList. */
static const char *const STATE_KEYS[IDE_LIST_COUNT] = { "config", "target", "run" };
static const char LOOSE_PLATFORM[] = "msdos";   /* the global selector, for now */

/* A first source a new project may have: per toolchain, the file, the
 * project's settings it needs (JSON) and its text; it is the project's
 * main when the toolchain uses one (IDEToolchains::usesMain). */
struct IDEWorkspace::Starter {
    const char *platform;
    const char *toolchain;
    const char *file;
    const char *settings;
    const char *text;
};

/* The C programs' start: the same on every platform. */
#define HELLO_C                                                                          \
    "#include <stdio.h>\n"                                                               \
    "\n"                                                                                 \
    "int main(void)\n"                                                                   \
    "{\n"                                                                                \
    "    printf(\"Hello, world!\\n\");\n"                                                \
    "    return 0;\n"                                                                    \
    "}\n"

const IDEWorkspace::Starter IDEWorkspace::STARTERS[] = {
    { "msdos", "openwatcom", "src/main.c", "{}", HELLO_C },
    { "msdos", "djgpp", "src/main.c", "{\"cpu\": \"386\"}", HELLO_C },
    { "msdos", "nasm", "src/main.asm", "{\"dos.format\": \"com\"}",
      "; A .COM program: DOS loads it at offset 100h of its segment.\n"
      "        org     100h\n"
      "\n"
      "        mov     dx, message\n"
      "        mov     ah, 09h         ; DOS: write the string up to '$'\n"
      "        int     21h\n"
      "        mov     ax, 4C00h       ; DOS: end the program, exit code 0\n"
      "        int     21h\n"
      "\n"
      "message db      \"Hello, world!\", 13, 10, \"$\"\n" },
    { "zxspectrum", "z51", "src/main.z51", "{}",
      "// A Z51 program for the Spectrum (14-z51-language.md).\n"
      "\n"
      "import \"screen\"\n"
      "import \"text\"\n"
      "\n"
      "fn main() {\n"
      "    clear_screen()\n"
      "    set_cursor_pos((COLUMNS - 13) / 2, ROWS / 2)\n"
      "    print(\"Hello, world!\\0\")\n"
      "    loop { halt() }\n"
      "}\n" },
    { "zxspectrum", "sjasmplus", "src/main.asm", "{}",
      "; A Spectrum program in SjASMPlus. It saves itself where RIDE51 says and as\n"
      "; the settings say (D-064): RIDE51_OUTPUT, RIDE51_SNA, RIDE51_TAP, or\n"
      "; RIDE51_DISK (a TR-DOS or +3DOS disk: the code alone, RIDE51 makes the disk),\n"
      "; RIDE51_ZX48 or RIDE51_ZX128, RIDE51_ORG.\n"
      "        IFDEF RIDE51_ZX128\n"
      "            DEVICE ZXSPECTRUM128\n"
      "        ELSE\n"
      "            DEVICE ZXSPECTRUM48\n"
      "        ENDIF\n"
      "        IFDEF RIDE51_ORG\n"
      "            ORG RIDE51_ORG\n"
      "        ELSE\n"
      "            ORG 8000h\n"
      "        ENDIF\n"
      "\n"
      "main:   ld a,2                  ; the upper screen's stream\n"
      "        call 1601h              ; ROM: CHAN-OPEN\n"
      "        ld hl,message\n"
      ".next:  ld a,(hl)\n"
      "        or a\n"
      "        jr z,.done\n"
      "        rst 10h                 ; ROM: PRINT-A\n"
      "        inc hl\n"
      "        jr .next\n"
      ".done:  jr .done\n"
      "\n"
      "message db \"Hello, world!\", 0\n"
      "\n"
      "        IFDEF RIDE51_SNA\n"
      "            SAVESNA RIDE51_OUTPUT, main\n"
      "        ENDIF\n"
      "        IFDEF RIDE51_TAP\n"
      "            SAVETAP RIDE51_OUTPUT, main\n"
      "        ENDIF\n"
      "        IFDEF RIDE51_DISK\n"
      "            SAVETAP RIDE51_OUTPUT, CODE, \"main\", main, $ - main\n"
      "        ENDIF\n" },
    { "zxspectrum", "z88dk", "src/main.c", "{}", HELLO_C },
    { "amstradcpc", "z51", "src/main.z51", "{}",
      "// A Z51 program for the Amstrad CPC (14-z51-language.md, D-085): it starts in mode 1\n"
      "// (cpc.mode), the firmware's colors; halt() waits for the next frame.\n"
      "\n"
      "import \"screen\"\n"
      "import \"text\"\n"
      "\n"
      "fn main() {\n"
      "    clear_screen()\n"
      "    set_cursor_pos((COLUMNS - 13) / 2, ROWS / 2)\n"
      "    print(\"Hello, world!\\0\")\n"
      "    loop { halt() }\n"
      "}\n" },
    { "amstradcpc", "sjasmplus", "src/main.asm", "{}",
      "; A CPC program in SjASMPlus. It saves itself where RIDE51 says and as the\n"
      "; settings say: RIDE51_OUTPUT, RIDE51_CDT (a tape RUN\" loads) or RIDE51_SNA (a\n"
      "; snapshot: the firmware is not set up in it, so it calls none), RIDE51_CPC464\n"
      "; or RIDE51_CPC6128, RIDE51_ORG.\n"
      "        IFDEF RIDE51_CPC464\n"
      "            DEVICE AMSTRADCPC464\n"
      "        ELSE\n"
      "            DEVICE AMSTRADCPC6128\n"
      "        ENDIF\n"
      "        IFDEF RIDE51_ORG\n"
      "            ORG RIDE51_ORG\n"
      "        ELSE\n"
      "            ORG 4000h\n"
      "        ENDIF\n"
      "\n"
      "main:   ld hl,message\n"
      ".next:  ld a,(hl)\n"
      "        or a\n"
      "        jr z,.done\n"
      "        call 0BB5Ah             ; firmware: TXT OUTPUT\n"
      "        inc hl\n"
      "        jr .next\n"
      ".done:  jr .done\n"
      "\n"
      "message db \"Hello, world!\", 0\n"
      "\n"
      "        IFDEF RIDE51_CDT\n"
      "            SAVECDT FULL RIDE51_OUTPUT, main\n"
      "        ENDIF\n"
      "        IFDEF RIDE51_SNA\n"
      "            SAVECPCSNA RIDE51_OUTPUT, main\n"
      "        ENDIF\n" },
    { "amstradcpc", "z88dk", "src/main.c", "{\"cpc.output\": \"dsk\"}", HELLO_C },
};

IDEWorkspaceListener::~IDEWorkspaceListener() {}

IDEWorkspace::IDEWorkspace(IDEPlatformGlobals *globals)
    : _globals(globals), _editor(NULL), _open(false), _globalPlatform(LOOSE_PLATFORM)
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

bool IDEWorkspace::open(const char *file, CoreError *err)
{
    IDEProject loaded;
    if (!loaded.load(file, err)) {
        return false;
    }
    _project.assign(loaded);
    _open = true;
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
    _project.create("", "");
    readState();   /* the loose files' */
    changed(IDE_WORKSPACE_PROJECT | IDE_WORKSPACE_ACTIVE | IDE_WORKSPACE_CONTENTS);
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

const IDEWorkspace::Starter *IDEWorkspace::starterOf(const char *platform, const char *toolchain)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(STARTERS); i++) {
        if (strcmp(STARTERS[i].platform, platform) == 0 &&
            strcmp(STARTERS[i].toolchain, toolchain) == 0) {
            return &STARTERS[i];
        }
    }
    return NULL;
}

const char *IDEWorkspace::starterFile(const char *platform, const char *toolchain)
{
    const Starter *starter = starterOf(platform, toolchain);
    return starter ? starter->file : NULL;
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

/* Writes the starter's file into the project and sets what it needs. */
bool IDEWorkspace::writeStarter(const Starter &starter, UIString *path, CoreError *err)
{
    CoreArena            arena;
    const CoreJsonValue *settings;
    CoreStrBuf           relative;
    size_t               i;

    core_arena_init(&arena, 0);
    settings = core_json_parse(&arena, starter.settings, strlen(starter.settings), NULL, NULL);
    CORE_ASSERT(settings != NULL && settings->type == CORE_JSON_OBJECT);
    for (i = 0; i < settings->as.object.count; i++) {
        _project.settings().set(settings->as.object.members[i].key.ptr,
                                *settings->as.object.members[i].value);
    }
    core_arena_fini(&arena);
    core_strbuf_init(&relative);
    core_strbuf_append_fmt(&relative, "./%s", starter.file);
    const IDEToolchain *toolchain = IDEToolchains::find(starter.platform, starter.toolchain);
    if (toolchain && IDEToolchains::usesMain(*toolchain, NULL)) {
        _project.setMain(core_strbuf_cstr(&relative));
    }
    _project.absolute(core_strbuf_cstr(&relative), path);
    core_strbuf_fini(&relative);
    return plat_file_write_atomic(path->cStr(), starter.text, strlen(starter.text), err) ==
           CORE_STATUS_OK;
}

bool IDEWorkspace::create(const IDENewProjectSpec &spec, UIString *starter, CoreError *err)
{
    static const char *const DIRS[] = { "src", "res" };
    const Starter *first =
        spec.starter ? starterOf(spec.platform.cStr(), spec.toolchain.cStr()) : NULL;
    CoreStrBuf     dir, sub;
    UIString       file;
    bool           ok = true;
    size_t         i;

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
    return open(file.cStr(), err);
}
