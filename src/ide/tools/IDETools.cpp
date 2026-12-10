#include "ide/tools/IDETools.h"

#include "app/config_store.h"
#include "core/json.h"
#include "core/path.h"
#include "core/template.h"
#include "ide/build/IDEToolchains.h"
#include "ide/tools/IDECatalog.h"
#include "ide/tools/IDEToolManifest.h"
#include "plat/fs.h"
#include "plat/process.h"

#include <string.h>

static const char *const SOURCE_NAMES[IDE_TOOL_SOURCE_COUNT] = {
    "configured", "installed by RIDE51", "installed on the system", "comes with RIDE51",
};

int IDETools::count()
{
    return IDECatalog::instance().toolCount();
}

const IDEToolInfo &IDETools::at(int index)
{
    CORE_ASSERT(index >= 0 && index < count());
    return IDECatalog::instance().tool(index);
}

/* `id`'s index in the catalog's tools, or -1. */
static int indexOf(const char *id)
{
    for (int i = 0; i < IDETools::count(); i++) {
        if (strcmp(IDETools::at(i).id, id) == 0) {
            return i;
        }
    }
    return -1;
}

const IDEToolInfo *IDETools::find(const char *id)
{
    int i = indexOf(id);
    return i >= 0 ? &at(i) : NULL;
}

bool IDETools::buildsFor(const IDEToolInfo &tool, const char *platform)
{
    return IDEToolchains::inList(tool.platforms, platform);
}

const char *IDETools::sourceName(IDEToolSource source)
{
    return SOURCE_NAMES[source];
}

const IDEToolHost *IDETools::host(const IDEToolInfo &tool)
{
    const IDEToolHost *any = NULL;
    for (int i = 0; i < tool.hostCount; i++) {
        if (strcmp(tool.hosts[i].host, CORE_HOST_ID) == 0) {
            return &tool.hosts[i];
        }
        any = strcmp(tool.hosts[i].host, "*") == 0 ? &tool.hosts[i] : any;
    }
    return any;
}

const char *IDETools::program(const IDEToolInfo &tool)
{
    const IDEToolHost *here = host(tool);
    return here != NULL && here->program != NULL ? here->program : tool.program;
}

const char *IDETools::suffix(const IDEToolInfo &tool)
{
    return tool.library ? "" : CORE_HOST_EXE_SUFFIX;
}

/* The directory of the tool's programs on this host, or NULL. */
static const char *hostBin(const IDEToolInfo &tool)
{
    const IDEToolHost *host = IDETools::host(tool);
    return host ? host->bin : NULL;
}

static bool isFile(const char *path)
{
    PlatFileInfo info;
    return plat_file_info(path, &info, NULL) == CORE_STATUS_OK && !info.is_dir;
}

/* ---- Configuration ------------------------------------------------------ */

IDETools::IDETools(const char *configFile, const char *installDir)
    : _configFile(configFile), _installDir(installDir), _configured(new UIString[count()])
{
}

IDETools::~IDETools()
{
    delete[] _configured;
}

bool IDETools::load(CoreError *err)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    CoreError            why;
    const CoreJsonValue *root = NULL, *tools;
    bool                 ok = true;
    int                  i;

    memset(&spec, 0, sizeof spec);
    spec.path = _configFile.cStr();
    spec.current_format = 1;
    core_arena_init(&arena, 0);
    core_error_clear(&why);
    for (i = 0; i < count(); i++) {
        _configured[i].set("");
    }
    _loadProblem.set("");
    switch (app_config_load(&spec, &arena, &root, &why)) {
    case APP_CONFIG_LOADED:
        break;
    case APP_CONFIG_DEFAULTS:
        core_arena_fini(&arena);
        return true;
    case APP_CONFIG_RECOVERED:
    case APP_CONFIG_NEWER:
    case APP_CONFIG_INVALID:
        _loadProblem.set(why.message);
        if (err) {
            *err = why;
        }
        core_arena_fini(&arena);
        return false;
    }
    tools = core_json_object_get(root, "tools");
    for (i = 0; i < count() && tools && tools->type == CORE_JSON_OBJECT; i++) {
        const CoreJsonValue *tool = core_json_object_get(tools, at(i).id);
        const CoreJsonValue *path = tool ? core_json_object_get(tool, "path") : NULL;
        if (path && path->type == CORE_JSON_STRING) {
            _configured[i].set(path->as.string.ptr, path->as.string.len);
        } else if (tool) {
            core_error_set(&why, CORE_STATUS_PARSE_ERROR,
                           "%s: tools.%s needs a \"path\" string (line %u)", spec.path,
                           at(i).id, (unsigned)tool->line);
            _loadProblem.set(why.message);
            ok = false;
        }
    }
    if (!ok && err) {
        *err = why;
    }
    core_arena_fini(&arena);
    return ok;
}

const char *IDETools::configuredPath(const char *id) const
{
    int i = indexOf(id);
    return i >= 0 ? _configured[i].cStr() : "";
}

bool IDETools::setConfiguredPath(const char *id, const char *path, CoreError *err)
{
    int            index = indexOf(id);
    CoreStrBuf     text, dir;
    CoreJsonWriter w;
    bool           ok;
    int            i;

    if (index < 0) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no tool %s", id);
        return false;
    }
    _configured[index].set(path);
    core_strbuf_init(&text);
    core_strbuf_init(&dir);
    core_json_writer_init(&w, &text, 1);
    core_json_write_begin_object(&w);
    core_json_write_key(&w, CORE_STR_LIT("format"));
    core_json_write_integer(&w, 1);
    core_json_write_key(&w, CORE_STR_LIT("tools"));
    core_json_write_begin_object(&w);
    for (i = 0; i < count(); i++) {
        if (_configured[i].cStr()[0]) {
            core_json_write_key(&w, core_str_from_cstr(at(i).id));
            core_json_write_begin_object(&w);
            core_json_write_key(&w, CORE_STR_LIT("path"));
            core_json_write_string(&w, core_str_from_cstr(_configured[i].cStr()));
            core_json_write_end_object(&w);
        }
    }
    core_json_write_end_object(&w);
    core_json_write_end_object(&w);
    core_strbuf_append_char(&text, '\n');
    core_strbuf_append_str(&dir, core_path_parent(core_str_from_cstr(_configFile.cStr())));
    ok = plat_dir_create_all(core_strbuf_cstr(&dir), err) == CORE_STATUS_OK &&
         plat_file_write_atomic(_configFile.cStr(), text.data, text.len, err) == CORE_STATUS_OK;
    core_strbuf_fini(&text);
    core_strbuf_fini(&dir);
    return ok;
}

bool IDETools::rootHolds(const IDEToolInfo &tool, const char *root) const
{
    IDEToolLocation unused;
    return holds(tool, root, &unused);
}

/* ---- Locating ----------------------------------------------------------- */

/* Whether `root` holds the tool on this host; fills `out` if so. */
bool IDETools::holds(const IDEToolInfo &tool, const char *root, IDEToolLocation *out) const
{
    const char *bin = hostBin(tool);
    CoreStrBuf  dir, program;
    bool        found;

    if (!bin || !root[0]) {
        return false;
    }
    core_strbuf_init(&dir);
    core_strbuf_init(&program);
    core_strbuf_append_cstr(&dir, root);
    core_path_append(&dir, core_str_from_cstr(bin));
    core_strbuf_append_str(&program, core_strbuf_view(&dir));
    core_path_append(&program, core_str_from_cstr(IDETools::program(tool)));
    core_strbuf_append_cstr(&program, suffix(tool));
    found = isFile(core_strbuf_cstr(&program));
    if (found) {
        out->tool = &tool;
        out->root.set(root);
        out->bin.set(core_strbuf_cstr(&dir));
    }
    core_strbuf_fini(&dir);
    core_strbuf_fini(&program);
    return found;
}

bool IDETools::fromVariable(const IDEToolInfo &tool, IDEToolLocation *out) const
{
    CoreStrBuf value;
    bool       found;

    if (!tool.rootVariable) {
        return false;
    }
    core_strbuf_init(&value);
    found = variable(tool.rootVariable, &value) && holds(tool, core_strbuf_cstr(&value), out);
    core_strbuf_fini(&value);
    return found;
}

#if defined(CORE_OS_MACOS)
/* macOS's /usr/bin is Apple's alone (System Integrity Protection): its programs of
 * developer tools are launchers of Xcode's, which may not be there (nasm's is one), and
 * no tool of ours is installed in it. */
static const char *const SYSTEM_ONLY_DIR = "/usr/bin";
#else
static const char *const SYSTEM_ONLY_DIR = NULL;
#endif

/* The first directory of PATH with the tool's program (not the system's own); its root is
 * the directory above. */
bool IDETools::fromPath(const IDEToolInfo &tool, IDEToolLocation *out) const
{
    CoreStrBuf  path, program;
    const char *start;
    bool        found = false;

    if (tool.library) {
        return false;   /* no programs */
    }
    core_strbuf_init(&path);
    core_strbuf_init(&program);
    variable("PATH", &path);
    for (start = core_strbuf_cstr(&path); *start && !found;) {
        const char *end = strchr(start, CORE_PATH_LIST_SEPARATOR);
        size_t      len = end ? (size_t)(end - start) : strlen(start);
        CoreStr     dir = core_str_make(start, len);
        core_strbuf_clear(&program);
        core_strbuf_append_str(&program, dir);
        core_path_append(&program, core_str_from_cstr(IDETools::program(tool)));
        core_strbuf_append_cstr(&program, CORE_HOST_EXE_SUFFIX);
        if (len > 0 && core_path_is_absolute(dir) &&
            !(SYSTEM_ONLY_DIR && core_str_eq_cstr(dir, SYSTEM_ONLY_DIR)) &&
            isFile(core_strbuf_cstr(&program))) {
            UIString root(core_path_parent(dir).ptr, core_path_parent(dir).len);
            out->tool = &tool;
            out->root = root;
            out->bin.set(dir.ptr, dir.len);
            found = true;
        }
        start = end ? end + 1 : start + len;
    }
    core_strbuf_fini(&path);
    core_strbuf_fini(&program);
    return found;
}

bool IDETools::locate(const IDEToolInfo &tool, IDEToolLocation *out, CoreError *err) const
{
    const char *configured = configuredPath(tool.id);
    CoreStrBuf  installed;
    bool        found;

    if (!hostBin(tool)) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "%s has no programs for %s", tool.name,
                       CORE_HOST_ID);
        return false;
    }
    if (tool.bundled) { /* beside the IDE's program */
        CoreStrBuf dir;
        core_strbuf_init(&dir);
        plat_program_path(&dir, NULL);
        core_strbuf_truncate(&dir, core_path_parent(core_strbuf_view(&dir)).len);
        out->source = IDE_TOOL_BUNDLED;
        found = holds(tool, core_strbuf_cstr(&dir), out);
        if (!found) {
            core_error_set(err, CORE_STATUS_NOT_FOUND, "%s%s is not beside RIDE51's program in %s",
                           program(tool), suffix(tool), core_strbuf_cstr(&dir));
        }
        core_strbuf_fini(&dir);
        return found;
    }
    if (configured[0]) {
        out->source = IDE_TOOL_CONFIGURED;
        if (holds(tool, configured, out)) {
            return true;
        }
        core_error_set(err, CORE_STATUS_NOT_FOUND,
                       "%s is configured at %s, but %s/%s%s is not there", tool.name,
                       configured, hostBin(tool), program(tool), suffix(tool));
        return false;
    }
    core_strbuf_init(&installed);
    core_strbuf_append_cstr(&installed, _installDir.cStr());
    core_path_append(&installed, core_str_from_cstr(tool.id));
    out->source = IDE_TOOL_INSTALLED;
    found = holds(tool, core_strbuf_cstr(&installed), out);
    if (!found) {
        out->source = IDE_TOOL_SYSTEM;
        found = fromVariable(tool, out) || fromPath(tool, out);
    }
    if (!found && tool.library) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s was not found: not configured, not in %s",
                       tool.name, core_strbuf_cstr(&installed));
    } else if (!found) {
        core_error_set(err, CORE_STATUS_NOT_FOUND,
                       "%s was not found: not configured, not in %s, and %s%s is not in PATH",
                       tool.name, core_strbuf_cstr(&installed), program(tool),
                       CORE_HOST_EXE_SUFFIX);
    }
    core_strbuf_fini(&installed);
    return found;
}

bool IDETools::installedVersion(const IDEToolInfo &tool, UIString *version) const
{
    CoreStrBuf      dir;
    IDEToolManifest manifest;
    bool            found;

    core_strbuf_init(&dir);
    core_strbuf_append_cstr(&dir, _installDir.cStr());
    core_path_append(&dir, core_str_from_cstr(tool.id));
    found = manifest.read(core_strbuf_cstr(&dir), NULL) == CORE_STATUS_OK &&
            strcmp(manifest.id.cStr(), tool.id) == 0;
    if (found) {
        *version = manifest.version;
    }
    core_strbuf_fini(&dir);
    return found;
}

/* ---- Environment -------------------------------------------------------- */

struct IDETools::EnvironmentLookup {
    const IDETools        *tools;
    const IDEToolLocation *location;
};

bool IDETools::variable(const char *name, CoreStrBuf *out) const
{
    return plat_env_get(name, out);
}

/* The variables of environment templates (see the header). */
bool IDETools::lookupVariable(CoreStr name, CoreStrBuf *out, void *user)
{
    const EnvironmentLookup *l = (const EnvironmentLookup *)user;
    static const CoreStr ENV = CORE_STR_LIT("env:");

    if (core_str_eq_cstr(name, "root")) {
        core_strbuf_append_cstr(out, l->location->root.cStr());
    } else if (core_str_eq_cstr(name, "bin")) {
        core_strbuf_append_cstr(out, l->location->bin.cStr());
    } else if (core_str_eq_cstr(name, "pathsep")) {
        core_strbuf_append_char(out, CORE_PATH_LIST_SEPARATOR);
    } else if (core_str_starts_with(name, ENV)) {
        UIString var(name.ptr + ENV.len, name.len - ENV.len);
        l->tools->variable(var.cStr(), out);   /* unset: empty */
    } else {
        return false;
    }
    return true;
}

bool IDETools::environment(const IDEToolLocation &location, UIStringList *out,
                           CoreError *err) const
{
    EnvironmentLookup l;
    CoreStrBuf        entry;
    const char *const *e;
    bool              ok = true;

    l.tools = this;
    l.location = &location;
    core_strbuf_init(&entry);
    for (e = location.tool->environment; e && *e && ok; e++) {
        core_strbuf_clear(&entry);
        ok = core_template_expand(core_str_from_cstr(*e), lookupVariable, &l, &entry, err) ==
             CORE_STATUS_OK;
        if (ok) {
            out->add(core_strbuf_cstr(&entry));
        }
    }
    core_strbuf_fini(&entry);
    return ok;
}
