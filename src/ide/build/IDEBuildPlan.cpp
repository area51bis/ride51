#include "ide/build/IDEBuildPlan.h"

#include "ide/build/IDEResources.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/path.h"
#include "core/regex.h"
#include "core/template.h"
#include "ide/tools/IDEProcessRun.h"
#include "ide/workspace/IDEProject.h"
#include "plat/fs.h"

#include <stdlib.h>
#include <string.h>

/* ---- The request --------------------------------------------------------------- */

static int compareTexts(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* `list` in byte order. */
static void sortList(UIStringList *list)
{
    UIStringList sorted;
    const char **texts = (const char **)core_alloc(sizeof(char *) * (size_t)(list->count() + 1));
    int i;
    for (i = 0; i < list->count(); i++) {
        texts[i] = list->at(i).cStr();
    }
    qsort(texts, (size_t)list->count(), sizeof(char *), compareTexts);
    for (i = 0; i < list->count(); i++) {
        sorted.add(texts[i]);
    }
    core_free(texts);
    list->assign(sorted);
}

/* What a walk of the source directories gathers and leaves out. */
struct Walk {
    UIStringList       *files;
    const UIStringList *skip;   /* directories not walked (absolute) */
    CoreStrBuf          dir;
};

static bool walkEntry(const char *name, bool isDir, void *user);

static void walkDir(Walk &w)
{
    UIString dir(core_strbuf_cstr(&w.dir));   /* w.dir changes below it */
    plat_dir_list(dir.cStr(), walkEntry, &w, NULL);
}

static bool walkEntry(const char *name, bool isDir, void *user)
{
    Walk  &w = *(Walk *)user;
    size_t at = w.dir.len;

    if (name[0] == '.') {
        return true;   /* hidden: .obj, .git */
    }
    core_path_append(&w.dir, core_str_from_cstr(name));
    if (!isDir) {
        w.files->add(core_strbuf_cstr(&w.dir));
    } else if (w.skip->find(core_strbuf_cstr(&w.dir)) < 0) {
        walkDir(w);
    }
    core_strbuf_truncate(&w.dir, at);
    return true;
}

void IDEBuildRequest::forProject(const IDEProject &project, int configIndex, int target,
                                 const IDESettingsLayer *globals)
{
    UIStringList skip;
    UIString     path;
    Walk         w;
    CoreStrBuf   text;
    int          i;

    project.resolve(configIndex, target, -1, globals, &config);
    loose = false;
    dir = project.dir();
    name.set(project.name());
    core_strbuf_init(&text);
    core_strbuf_append_fmt(&text, "%s (%s | %s)", project.name(),
                           project.name(IDE_LIST_TARGET, target),
                           project.name(IDE_LIST_CONFIG, configIndex));
    label.set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    project.buildDir(configIndex, target, &build);
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, build.cStr());
    core_path_append(&text, CORE_STR_LIT("obj"));
    objects.set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    main.set("");
    if (!project.main().empty()) {
        project.absolute(project.main().cStr(), &main);
    }
    /* the sources, without the build's own directories */
    project.absolute("build", &path);
    skip.add(path.cStr());
    project.absolute(project.dist().cStr(), &path);
    skip.add(path.cStr());
    /* D-053: the program into the target's dist on every platform; MS-DOS's resources are
     * copied beside it, the Spectrum's are read into the program (INCBIN), from the
     * include path */
    project.distDir(target, &dist);
    resources.clear();
    includes.clear();
    for (i = 0; i < project.resources().count(); i++) {
        UIString resource, folder;
        project.absolute(project.resources().at(i).cStr(), &resource);
        IDEResources::root(resource.cStr(), &folder);   /* where its pattern starts */
        PlatFileInfo info;
        if (strcmp(project.targetPlatform(target), "msdos") == 0) {
            resources.add(resource.cStr());
        } else if (plat_file_info(folder.cStr(), &info, NULL) == CORE_STATUS_OK &&
                   info.is_dir && includes.find(folder.cStr()) < 0) {
            includes.add(folder.cStr());   /* one not made is no place to look in */
        }
    }
    sources.clear();
    w.files = &sources;
    w.skip = &skip;
    core_strbuf_init(&w.dir);
    for (i = 0; i < project.sources().count(); i++) {
        project.absolute(project.sources().at(i).cStr(), &path);
        core_strbuf_clear(&w.dir);
        core_strbuf_append_cstr(&w.dir, path.cStr());
        walkDir(w);
    }
    core_strbuf_fini(&w.dir);
    sortList(&sources);
}

void IDEBuildRequest::forFile(const char *path, const char *platform,
                              const IDESettingsLayer *globals)
{
    const IDESettingsLayer *layers[IDE_ORIGIN_COUNT] = { NULL };
    CoreStr    source = core_str_from_cstr(path);
    CoreStr    file = core_path_filename(source);
    CoreStr    ext = core_path_extension(file);
    CoreStrBuf text;

    layers[IDE_ORIGIN_PLATFORM] = globals;
    config.resolve(platform, layers);
    loose = true;
    dir.set(core_path_parent(source).ptr, core_path_parent(source).len);
    name.set(file.ptr, file.len - (ext.len > 0 ? ext.len + 1 : 0));
    label.set(file.ptr, file.len);
    sources.clear();
    sources.add(path);
    main.set(path);
    build = dir;
    dist.set("");
    resources.clear();
    includes.clear();
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, dir.cStr());
    core_path_append(&text, CORE_STR_LIT(".obj"));
    objects.set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
}

/* ---- Expanding templates ------------------------------------------------------- */

/* What a template of the plan may name. */
struct IDEBuildPlan::Context {
    const IDEBuildRequest *request;
    const IDEToolLocation *location;   /* the step's tool */
    UIString               source, stem, object, objectDir, depfile, item;
    UIString               output, symbols, lines;
    UIString               sourceDir;   /* the directory of `source` */
    UIString               sourceName;  /* its file's name */
    IDEToolLocation        locations[IDE_TOOLCHAIN_MAX_STEPS];   /* one per step */
    /* the tools the options name by ${root:<tool>} (libraries) */
    IDEToolLocation        libraries[IDE_TOOLCHAIN_MAX_LIBRARIES];
    int                    libraryCount;
};

static bool lookup(CoreStr name, CoreStrBuf *out, void *user)
{
    const IDEBuildPlan::Context *c = (const IDEBuildPlan::Context *)user;
    const struct {
        const char     *name;
        const UIString *value;
    } VALUES[] = {
        { "bin", c->location ? &c->location->bin : NULL },
        { "root", c->location ? &c->location->root : NULL },
        { "source", &c->source },
        { "sourceDir", &c->sourceDir },
        { "sourceName", &c->sourceName },
        { "stem", &c->stem },
        { "object", &c->object },
        { "objectDir", &c->objectDir },
        { "depfile", &c->depfile },
        { "item", &c->item },
        { "main", &c->request->main },
        { "build", &c->request->build },
        { "objects", &c->request->objects },
        { "name", &c->request->name },
        { "output", &c->output },
        { "symbols", &c->symbols },
        { "lines", &c->lines },
    };
    const CoreJsonValue *setting;
    size_t i;

    if (core_str_eq_cstr(name, "exe")) {
        core_strbuf_append_cstr(out, CORE_HOST_EXE_SUFFIX);
        return true;
    }
    if (name.len > 5 && memcmp(name.ptr, "root:", 5) == 0) {   /* another tool's root */
        for (i = 0; i < (size_t)c->libraryCount; i++) {
            if (core_str_eq_cstr(core_str_make(name.ptr + 5, name.len - 5),
                                 c->libraries[i].tool->id)) {
                core_strbuf_append_cstr(out, c->libraries[i].root.cStr());
                return true;
            }
        }
        return false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(VALUES); i++) {
        if (core_str_eq_cstr(name, VALUES[i].name)) {
            if (VALUES[i].value) {
                core_strbuf_append_cstr(out, VALUES[i].value->cStr());
            }
            return VALUES[i].value != NULL;
        }
    }
    /* a setting by its key: ${dos.format} */
    {
        UIString key(name.ptr, name.len);
        setting = c->request->config.value(key.cStr());
    }
    if (setting && setting->type == CORE_JSON_STRING) {
        core_strbuf_append_cstr(out, setting->as.string.ptr);
        return true;
    }
    return false;
}

static bool expand(const char *text, IDEBuildPlan::Context &c, UIString *out, CoreError *err)
{
    CoreStrBuf buf;
    bool       ok;
    core_strbuf_init(&buf);
    ok = core_template_expand(core_str_from_cstr(text), lookup, &c, &buf, err) == CORE_STATUS_OK;
    out->set(core_strbuf_cstr(&buf), buf.len);
    core_strbuf_fini(&buf);
    return ok;
}

/* The words of `line`, each expanded, appended to `out` (those that
 * expand to nothing left out). */
/* The words of `line`, each expanded; a word in double quotes keeps its blanks (the quotes
 * go). */
static bool expandWords(const char *line, IDEBuildPlan::Context &c, UIStringList *out,
                        CoreError *err)
{
    const char *p = line;
    UIString    word, value;
    while (*p) {
        size_t len;
        bool   quoted;
        while (*p == ' ') {
            p++;
        }
        quoted = *p == '"';
        p += quoted ? 1 : 0;
        len = strcspn(p, quoted ? "\"" : " ");
        if (len == 0 && !quoted) {
            break;
        }
        word.set(p, len);
        if (!expand(word.cStr(), c, &value, err)) {
            return false;
        }
        if (value.length() > 0) {
            out->add(value.cStr());
        }
        p += len + (quoted && p[len] == '"' ? 1 : 0);
    }
    return true;
}

/* ---- The plan ------------------------------------------------------------------ */

IDEBuildPlan::IDEBuildPlan()
    : _toolchain(NULL), _conversion(NULL), _conversionAddress(0), _missing(NULL)
{
    core_array_init(&_steps, sizeof(IDEPlannedStep *));
}

IDEBuildPlan::~IDEBuildPlan()
{
    clear();
    core_array_fini(&_steps);
}

void IDEBuildPlan::clear()
{
    size_t i;
    for (i = 0; i < _steps.count; i++) {
        delete *CORE_ARRAY_AT(&_steps, IDEPlannedStep *, i);
    }
    core_array_clear(&_steps);
    _toolchain = NULL;
    _missing = NULL;
    _dir.set("");
    _output.set("");
    _program.set("");
    _conversion = NULL;
    _symbols.set("");
    _lines.set("");
    _runtime.clear();
    _problems.clear();
}

const IDEPlannedStep &IDEBuildPlan::at(int index) const
{
    return **CORE_ARRAY_AT(&_steps, IDEPlannedStep *, index);
}

void IDEBuildPlan::problem(const char *text)
{
    if (_problems.find(text) < 0) {
        _problems.add(text);
    }
}

/* Every value a step's options name must have its row; requirements. */
bool IDEBuildPlan::checkSettings(Context &c)
{
    const IDEResolvedConfig &config = c.request->config;
    const IDEToolchainRequirement *r;
    CoreStrBuf why;
    int s;

    core_strbuf_init(&why);
    for (s = 0; s < 2 * count(); s++) {   /* each step's options, then those after its inputs */
        const IDEToolchainStep   *step = at(s / 2).step;
        const IDEToolchainOption *rows = s % 2 == 0 ? step->options : step->after, *row, *other;
        for (row = rows; row != NULL && row->setting; row++) {
            const CoreJsonValue *value = config.value(row->setting);
            bool taken = false;
            if (!value || (row > rows && strcmp(row[-1].setting, row->setting) == 0)) {
                continue;   /* not the platform's, or seen with the first row */
            }
            for (other = row; other->setting && strcmp(other->setting, row->setting) == 0;
                 other++) {
                taken |= IDEToolchains::applies(*other, config);
            }
            if (!taken) {
                core_strbuf_clear(&why);
                core_strbuf_append_fmt(&why, "%s cannot build with %s = ", _toolchain->name,
                                       row->setting);
                core_strbuf_append_cstr(&why, value->type == CORE_JSON_STRING
                                                  ? value->as.string.ptr
                                                  : (value->as.boolean ? "true" : "false"));
                problem(core_strbuf_cstr(&why));
            }
        }
    }
    for (r = _toolchain->requirements; r->setting; r++) {
        bool other = r->needsValue[0] == '!';   /* "!none": anything but none */
        bool equal = strcmp(config.string(r->needs), r->needsValue + (other ? 1 : 0)) == 0;
        if (strcmp(config.string(r->setting), r->value) == 0 && equal == other) {
            problem(r->why);
        }
    }
    core_strbuf_fini(&why);
    return _problems.count() == 0;
}

/* The profile's own environment for its tools, expanded, appended to `out`. */
static bool toolchainEnvironment(const IDEToolchain &t, IDEBuildPlan::Context &c,
                                 UIStringList *out, CoreError *err)
{
    const char *const *e;
    UIString           value;
    for (e = t.environment; e && *e; e++) {
        if (!expand(*e, c, &value, err)) {
            return false;
        }
        out->add(value.cStr());
    }
    return true;
}

/* The tools that rows of `rows` taken by the settings name by ${root:<tool>}, found into
 * c.libraries (once each); the first missing is *missing. */
static void locateLibraries(const IDEToolchainOption *rows, IDEBuildPlan::Context &c,
                            const IDETools &tools, UIStringList *problems,
                            const IDEToolInfo **missing)
{
    for (const IDEToolchainOption *row = rows; row != NULL && row->setting; row++) {
        const IDEToolInfo *tool = IDEToolchains::libraryOf(*row);
        bool               known = false;
        CoreError          err;
        if (tool == NULL || !IDEToolchains::applies(*row, c.request->config)) {
            continue;
        }
        for (int i = 0; i < c.libraryCount; i++) {
            known = known || c.libraries[i].tool == tool;
        }
        if (known || c.libraryCount >= IDE_TOOLCHAIN_MAX_LIBRARIES) {
            continue;
        }
        if (tools.locate(*tool, &c.libraries[c.libraryCount], &err)) {
            c.libraryCount++;
            continue;
        }
        if (problems->find(err.message) < 0) {
            problems->add(err.message);
        }
        if (*missing == NULL) {
            *missing = tool;
        }
    }
}

/* Finds the tool of every step, and the libraries its options name; the first missing is
 * missingTool(). */
bool IDEBuildPlan::locateTools(Context &c, const IDETools &tools)
{
    CoreError err;
    int       s;
    c.libraryCount = 0;
    for (s = 0; s < count(); s++) {
        IDEPlannedStep &p = **CORE_ARRAY_AT(&_steps, IDEPlannedStep *, s);
        locateLibraries(p.step->options, c, tools, &_problems, &_missing);
        locateLibraries(p.step->after, c, tools, &_problems, &_missing);
    }
    for (s = 0; s < count(); s++) {
        IDEPlannedStep &p = **CORE_ARRAY_AT(&_steps, IDEPlannedStep *, s);
        int index = (int)(p.step - _toolchain->steps);
        if (!p.tool) {
            problem("the toolchain names an unknown tool");
        } else if (!tools.locate(*p.tool, &c.locations[index], &err)) {
            problem(err.message);
            if (!_missing) {
                _missing = p.tool;
            }
        } else if (!tools.environment(c.locations[index], &p.environment, &err) ||
                   !toolchainEnvironment(*_toolchain, c, &p.environment, &err)) {
            problem(err.message);
        } else {
            p.location = c.locations[index];
        }
    }
    return _problems.count() == 0;
}

IDEPlannedStep *IDEBuildPlan::addStep(Context &c, const IDEToolchainStep &step)
{
    IDEPlannedStep *p = new IDEPlannedStep;
    p->step = &step;
    p->tool = IDETools::find(step.tool);
    p->workingDir = c.request->dir;
    core_array_append(&_steps, &p);
    return p;
}

static const char INCLUDE_DIRS[] = "build.includeDirs";

/* The arguments of the option rows `rows` (a step's options, or those after its inputs). */
static bool optionArguments(const IDEToolchainOption *rows, IDEBuildPlan::Context &c,
                            UIStringList *out, CoreError *err)
{
    const IDEResolvedConfig  &config = c.request->config;
    const IDEToolchainOption *row;
    UIStringList              items;
    int                       i;

    for (row = rows; row != NULL && row->setting; row++) {
        const CoreJsonValue  *value = config.value(row->setting);
        const IDESettingInfo *info = IDESettingsSchema::find(row->setting);
        if (!info || !IDEToolchains::applies(*row, config)) {
            continue;
        }
        items.clear();
        switch (info->type) {
        case IDE_SETTING_STRING:
            IDEProcessRun::splitArguments(value->as.string.ptr, &items);
            break;
        case IDE_SETTING_STRING_LIST:
            config.list(row->setting, &items);
            break;
        case IDE_SETTING_PATH_LIST: {
            UIStringList relative;
            UIString     path;
            CoreStrBuf   full;
            config.list(row->setting, &relative);
            if (strcmp(row->setting, INCLUDE_DIRS) == 0) {   /* and the request's own */
                for (i = 0; i < c.request->includes.count(); i++) {
                    relative.add(c.request->includes.at(i).cStr());
                }
            }
            core_strbuf_init(&full);
            for (i = 0; i < relative.count(); i++) {
                core_strbuf_clear(&full);
                if (!core_path_is_absolute(core_str_from_cstr(relative.at(i).cStr()))) {
                    core_strbuf_append_cstr(&full, c.request->dir.cStr());
                }
                core_path_append(&full, core_str_from_cstr(relative.at(i).cStr()));
                core_path_normalize(&full);
                items.add(core_strbuf_cstr(&full));
            }
            core_strbuf_fini(&full);
            break;
        }
        default:
            items.add("");   /* a choice or a flag: its row's words, once */
            break;
        }
        for (i = 0; i < items.count(); i++) {
            c.item = items.at(i);
            if (!expandWords(row->arguments, c, out, err)) {
                return false;
            }
        }
    }
    c.item.set("");
    return true;
}

bool IDEBuildPlan::commandOf(Context &c, IDEPlannedStep &p, const UIStringList *objects)
{
    CoreError err;
    int       i;

    core_error_clear(&err);
    c.location = &c.locations[p.step - _toolchain->steps];
    p.arguments.clear();
    if (!expandWords(p.step->command, c, &p.arguments, &err) ||
        !optionArguments(p.step->options, c, &p.arguments, &err)) {
        problem(err.message);
        return false;
    }
    for (i = 0; i < (objects ? objects->count() : 1); i++) {
        if (objects) {
            c.object = objects->at(i);
        }
        if (!expandWords(p.step->inputs, c, &p.arguments, &err)) {
            problem(err.message);
            return false;
        }
    }
    if (!optionArguments(p.step->after, c, &p.arguments, &err)) {
        problem(err.message);
        return false;
    }
    return true;
}

/* Where the object of `source` goes: its place relative to `dir`, or
 * ext/<its absolute path> when it is not under `dir`; `objectDir` and
 * `stem` of `c` set. */
static void placeObject(IDEBuildPlan::Context &c, const char *source)
{
    const UIString &dir = c.request->dir;
    CoreStr         path = core_str_from_cstr(source);
    CoreStr         file = core_path_filename(path);
    CoreStr         ext = core_path_extension(file);
    CoreStr         parent = core_path_parent(path);
    CoreStrBuf      out;

    core_strbuf_init(&out);
    core_strbuf_append_cstr(&out, c.request->objects.cStr());
    if (parent.len >= dir.length() && strncmp(parent.ptr, dir.cStr(), dir.length()) == 0 &&
        (parent.len == dir.length() || parent.ptr[dir.length()] == '/')) {
        size_t skip = dir.length() + (parent.len > dir.length() ? 1 : 0);   /* and its '/' */
        core_path_append(&out, core_str_make(parent.ptr + skip, parent.len - skip));
    } else {
        core_path_append(&out, CORE_STR_LIT("ext"));
        core_strbuf_append_str(&out, parent);
    }
    core_path_normalize(&out);
    c.objectDir.set(core_strbuf_cstr(&out));
    c.stem.set(file.ptr, file.len - (ext.len > 0 ? ext.len + 1 : 0));
    core_strbuf_fini(&out);
}

/* The file the PROGRAM step builds from (see the header); false (told) if none. */
bool IDEBuildPlan::programSource(const IDEBuildRequest &request, const IDEToolchainStep &program,
                                 UIString *out)
{
    CoreStrBuf text;
    CoreRegex *entry;
    bool       found;
    int        i;

    if (request.loose || !_toolchain->entry) {
        if (request.main.empty()) {
            core_strbuf_init(&text);
            core_strbuf_append_fmt(&text, "%s builds the program from one file: the project "
                                          "names no main file", _toolchain->name);
            problem(core_strbuf_cstr(&text));
            core_strbuf_fini(&text);
            return false;
        }
        *out = request.main;
        return true;
    }
    entry = core_regex_compile(_toolchain->entry, strlen(_toolchain->entry), 0, NULL);
    CORE_VERIFY(entry != NULL);   /* the table's own */
    core_strbuf_init(&text);
    out->set("");
    for (i = 0; i < request.sources.count(); i++) {
        const char *path = request.sources.at(i).cStr();
        char       *data = NULL;
        size_t      size = 0, at = 0;
        bool        has = false;
        if (!IDEToolchains::matches(program.sources, path) ||
            plat_file_read_all(path, &data, &size, NULL) != CORE_STATUS_OK) {
            continue;
        }
        while (at < size && !has) {   /* line by line: ^ is a line's start */
            const char    *line = data + at;
            const char    *end = (const char *)memchr(line, '\n', size - at);
            size_t         len = end ? (size_t)(end - line) : size - at;
            CoreRegexMatch m;
            has = core_regex_search(entry, line, len, 0, &m);
            at += len + 1;
        }
        core_free(data);
        if (has && out->empty()) {
            *out = request.sources.at(i);
        } else if (has) {
            core_strbuf_append_fmt(&text, "the program starts in one file: %s and %s both "
                                          "have %s",
                                   out->cStr(), path, _toolchain->entryName);
            break;
        }
    }
    core_regex_destroy(entry);
    if (text.len == 0 && out->empty()) {
        core_strbuf_append_fmt(&text, "no source has %s: the program starts there",
                               _toolchain->entryName);
    }
    found = text.len == 0;
    if (!found) {
        problem(core_strbuf_cstr(&text));
    }
    core_strbuf_fini(&text);
    return found;
}

bool IDEBuildPlan::make(const IDEBuildRequest &request, const IDETools &tools)
{
    const char             *toolchainId = request.config.string("toolchain");
    const char             *assembler = request.config.string("assembler");
    const IDEToolchainStep *program, *link;
    UIStringList            objects;
    CoreError               err;
    CoreStrBuf              text;
    Context                 c;
    int                     i;

    clear();
    c.request = &request;
    c.location = NULL;
    _dir = request.dir;
    core_strbuf_init(&text);
    _toolchain = IDEToolchains::find(request.config.platform(), toolchainId);
    if (!_toolchain) {
        core_strbuf_append_fmt(&text, "%s has no toolchain \"%s\"",
                               IDEToolchains::platformName(request.config.platform()),
                               toolchainId);
        problem(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        _toolchain = NULL;
        return false;
    }
    /* the steps, before any command: their settings and tools first */
    program = IDEToolchains::step(*_toolchain, IDE_STEP_PROGRAM, &request.config);
    link = IDEToolchains::step(*_toolchain, IDE_STEP_LINK, &request.config);
    if (program) {
        UIString source;
        if (programSource(request, *program, &source)) {
            addStep(c, *program)->source = source;
        }
    } else {
        for (i = 0; i < request.sources.count(); i++) {
            const IDEToolchainStep *s =
                IDEToolchains::compileStep(*_toolchain, request.sources.at(i).cStr(), assembler,
                                           &request.config);
            if (s) {
                addStep(c, *s)->source = request.sources.at(i);
            }
        }
        if (count() == 0 && request.loose) {
            core_strbuf_append_fmt(&text, "%s does not build files like %s", _toolchain->name,
                                   request.label.cStr());
            problem(core_strbuf_cstr(&text));
        } else if (count() == 0) {
            core_strbuf_append_fmt(&text, "nothing to build: no source %s takes",
                                   _toolchain->name);
            problem(core_strbuf_cstr(&text));
        } else if (link) {
            addStep(c, *link);
        }
    }
    core_strbuf_fini(&text);
    if (_problems.count() > 0 || !checkSettings(c) || !locateTools(c, tools)) {
        return false;
    }
    /* the program's files, then each step's command */
    core_error_clear(&err);
    c.location = NULL;
    if (!expand(_toolchain->output, c, &_output, &err)) {
        problem(err.message);
        return false;
    }
    _program = _output;
    _conversion = IDEToolchains::conversion(*_toolchain, request.config);
    if (_conversion) {   /* the toolchain makes the file the program is made of */
        const char *at = _conversion->address ? request.config.string(_conversion->address)
                                              : NULL;
        _conversionAddress = at != NULL && *at ? (uint32_t)strtoul(at, NULL, 0)
                                               : _conversion->defaultAddress;
        CoreStr    path = core_str_from_cstr(_program.cStr());
        CoreStrBuf built;
        core_strbuf_init(&built);
        core_strbuf_append_fmt(&built, "%.*s%s", (int)(path.len - core_path_extension(path).len),
                               path.ptr, _conversion->built);   /* "x." + "tap" */
        _output.set(core_strbuf_cstr(&built));
        core_strbuf_fini(&built);
    }
    c.output = _output;   /* (the symbols may be the program itself: DJGPP's) */
    if (_toolchain->symbols && !expand(_toolchain->symbols, c, &_symbols, &err)) {
        problem(err.message);
        return false;
    }
    c.symbols = _symbols;
    if (_toolchain->lines && strcmp(request.config.string("build.debugInfo"), "none") != 0) {
        expand(_toolchain->lines, c, &_lines, &err);
    }
    c.lines = _lines;
    for (i = 0; i < count(); i++) {
        IDEPlannedStep &p = **CORE_ARRAY_AT(&_steps, IDEPlannedStep *, i);
        if (p.step->kind == IDE_STEP_LINK) {
            p.inputs.assign(objects);
            p.output = _output;
            if (!commandOf(c, p, &objects)) {
                return false;
            }
            continue;
        }
        c.source = p.source;
        {
            CoreStr path = core_str_from_cstr(p.source.cStr());
            CoreStr parent = core_path_parent(path), name = core_path_filename(path);
            c.sourceDir.set(parent.ptr, parent.len);
            c.sourceName.set(name.ptr, name.len);
        }
        if (p.step->kind == IDE_STEP_COMPILE) {
            placeObject(c, p.source.cStr());
            expand(_toolchain->object, c, &c.object, &err);
            p.output = c.object;
            objects.add(c.object.cStr());
        } else {
            c.objectDir = request.objects;
            c.stem = request.name;
            p.output = _output;
        }
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s/%s.d", c.objectDir.cStr(), c.stem.cStr());
        c.depfile.set(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        p.depfile.set(p.step->dependencies == IDE_DEPENDENCIES_MAKE ? c.depfile.cStr() : "");
        p.inputs.clear();
        p.inputs.add(p.source.cStr());
        if (!commandOf(c, p, NULL) ||
            (p.step->workingDir && !expand(p.step->workingDir, c, &p.workingDir, &err)) ||
            (p.step->lines && strcmp(request.config.string("build.debugInfo"), "none") != 0 &&
             !expand(p.step->lines, c, &p.lines, &err))) {
            if (err.message[0] != '\0') {
                problem(err.message);
            }
            return false;
        }
    }
    planRuntime(c, request);
    return true;
}

/* The runtime's files of the link (or program) step for the settings. */
void IDEBuildPlan::planRuntime(Context &c, const IDEBuildRequest &request)
{
    const IDEToolchainOption *row, *runtime = NULL;
    int                       i;
    for (i = 0; i < count(); i++) {
        IDEPlannedStep &p = **CORE_ARRAY_AT(&_steps, IDEPlannedStep *, i);
        if (p.step->kind == IDE_STEP_LINK || p.step->kind == IDE_STEP_PROGRAM) {
            c.location = &p.location;
            runtime = p.step->runtime;
        }
    }
    for (row = runtime; row && row->setting; row++) {
        UIString file;
        if (IDEToolchains::applies(*row, request.config) &&
            expand(row->arguments, c, &file, NULL)) {
            _runtime.add(file.cStr());
        }
    }
}

void IDEBuildPlan::includeDirs(const IDEToolchain &toolchain, const IDEToolLocation &location,
                               UIStringList *out)
{
    IDEBuildRequest request;
    Context         c;
    const char     *p = toolchain.includes ? toolchain.includes : "";
    UIString        dir;

    c.request = &request;
    c.location = &location;
    while (*p) {
        const char *end = strchr(p, ';');
        size_t      len = end ? (size_t)(end - p) : strlen(p);
        UIString    pattern(p, len);
        if (expand(pattern.cStr(), c, &dir, NULL)) {
            out->add(dir.cStr());
        }
        p += end ? len + 1 : len;
    }
}

/* Adds `path` (absolute, or relative to `dir`) to `out` unless it is empty or there. */
static void addOutput(const UIString &dir, const UIString &path, UIStringList *out)
{
    CoreStrBuf full;
    if (path.empty()) {
        return;
    }
    core_strbuf_init(&full);
    if (!core_path_is_absolute(core_str_from_cstr(path.cStr()))) {
        core_strbuf_append_cstr(&full, dir.cStr());
    }
    core_path_append(&full, core_str_from_cstr(path.cStr()));
    core_path_normalize(&full);
    if (out->find(core_strbuf_cstr(&full)) < 0) {
        out->add(core_strbuf_cstr(&full));
    }
    core_strbuf_fini(&full);
}

void IDEBuildPlan::outputs(UIStringList *out) const
{
    int i;
    for (i = 0; i < count(); i++) {
        const IDEPlannedStep &p = at(i);
        const UIString &dir = p.workingDir.empty() ? _dir : p.workingDir;
        addOutput(dir, p.output, out);
        addOutput(dir, p.depfile, out);
        addOutput(dir, p.lines, out);
    }
    addOutput(_dir, _output, out);
    addOutput(_dir, _program, out);
    addOutput(_dir, _symbols, out);
    addOutput(_dir, _lines, out);
}
