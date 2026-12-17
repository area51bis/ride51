#include "ide/build/IDEBuildPlan.h"

#include "ide/build/IDELibraries.h"
#include "ide/build/IDEProjectResources.h"
#include "ide/build/IDEResources.h"

#include "core/alloc.h"
#include "core/assert.h"
#include "core/path.h"
#include "core/regex.h"
#include "core/str.h"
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

void IDEBuildRequest::modulePath(UIString *out) const
{
    CoreStrBuf file;
    core_strbuf_init(&file);
    core_strbuf_append_cstr(&file, build.cStr());
    core_path_append(&file, core_str_from_cstr(IDEProjectResources::MODULE));
    out->set(core_strbuf_cstr(&file));
    core_strbuf_fini(&file);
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
    /* D-053, D-143: the program into the target's dist on every platform; the resources
     * copied beside it, converted into Z51's module, or read into the program (INCBIN)
     * from the include path */
    project.distDir(target, &dist);
    copyFrom.clear();
    copyTo.clear();
    includes.clear();
    {
        const CoreJsonValue *toolchain = config.value("toolchain");
        IDEProjectResources  found;
        found.find(project, target,
                   toolchain && toolchain->type == CORE_JSON_STRING ? toolchain->as.string.ptr
                                                                    : "");
        for (i = 0; i < found.count(); i++) {
            if (found.at(i).action == IDE_RESOURCE_COPY) {
                copyFrom.add(found.at(i).from.cStr());
                copyTo.add(found.at(i).to.cStr());
            }
        }
        resourceProblems.assign(found.problems());
        module.set("");
        if (found.hasModule()) {
            core_strbuf_init(&text);
            found.module(&text);
            module.set(core_strbuf_cstr(&text));
            core_strbuf_fini(&text);
            includes.add(build.cStr());
        }
    }
    for (i = 0; i < project.resources().count(); i++) {
        UIString resource, folder;
        project.absolute(project.resources().at(i).cStr(), &resource);
        IDEResources::root(resource.cStr(), &folder);   /* where its pattern starts */
        PlatFileInfo info;
        if (strcmp(project.targetPlatform(target), "msdos") != 0 &&
            plat_file_info(folder.cStr(), &info, NULL) == CORE_STATUS_OK && info.is_dir &&
            includes.find(folder.cStr()) < 0) {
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
    copyFrom.clear();
    copyTo.clear();
    module.set("");
    resourceProblems.clear();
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
    Context() : request(NULL), location(NULL), toolchain(NULL), libraryCount(0) {}

    const IDEBuildRequest *request;
    const IDEToolLocation *location;   /* the step's tool */
    const IDEToolchain    *toolchain;  /* its variables (${target}); NULL: none */
    UIString               source, stem, object, objectDir, depfile, item;
    UIString               input;       /* a THEN step's: what the step before it wrote */
    UIString               list;        /* a LINK step's file of its inputs */
    UIString               output, symbols, lines;
    UIString               sourceDir;   /* the directory of `source` */
    UIString               sourceName;  /* its file's name */
    IDEToolLocation        locations[IDE_TOOLCHAIN_MAX_STEPS];   /* one per step */
    /* the libraries of the catalog it links (IDELibraries::choose: the catalog's order), and
     * where each is */
    IDEChosenLibrary       libraries[IDE_LIBRARIES_MAX];
    IDEToolLocation        libraryAt[IDE_LIBRARIES_MAX];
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
        { "input", &c->input },
        { "list", &c->list },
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
    if (core_str_eq_cstr(name, "program") && c->location != NULL && c->location->tool != NULL) {
        core_strbuf_append_cstr(out, IDETools::program(*c->location->tool));   /* asm6f_64 */
        return true;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(VALUES); i++) {
        if (core_str_eq_cstr(name, VALUES[i].name)) {
            if (VALUES[i].value) {
                core_strbuf_append_cstr(out, VALUES[i].value->cStr());
            }
            return VALUES[i].value != NULL;
        }
    }
    /* the profile's variables: ${target} */
    for (const char *const *v = c->toolchain ? c->toolchain->variables : NULL; v && *v; v++) {
        if (strncmp(*v, name.ptr, name.len) == 0 && (*v)[name.len] == '=') {
            core_strbuf_append_cstr(out, *v + name.len + 1);
            return true;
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
    for (s = 0; s < 3 * count(); s++) {   /* each step's options, those after its inputs and
                                             its list's */
        const IDEToolchainStep   *step = at(s / 3).step;
        const IDEToolchainOption *rows = s % 3 == 0   ? step->options
                                         : s % 3 == 1 ? step->after
                                         : step->list ? step->list->after
                                                      : NULL;
        const IDEToolchainOption *row, *other;
        for (row = rows; row != NULL && row->setting; row++) {
            const CoreJsonValue *value = config.value(row->setting);
            bool taken = false, seen = false;
            for (other = rows; other < row && !seen; other++) {
                seen = strcmp(other->setting, row->setting) == 0;
            }
            if (!value || row->setting[0] == '$' || seen) {
                continue;   /* not the platform's, a place, or seen with its first row */
            }
            for (other = row; other->setting; other++) {   /* its rows, wherever they are: one
                                                             of any value takes them all,
                                                             whatever its `when` */
                taken |= strcmp(other->setting, row->setting) == 0 &&
                         (other->value == NULL || IDEToolchains::applies(*other, config));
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
    for (int list = 0; list < 2; list++) {   /* the profile's, then its platform's */
        r = list == 0 ? _toolchain->requirements
                      : IDEToolchains::platformRequirements(_toolchain->platform);
        for (; r != NULL && r->setting; r++) {
            bool other = r->needsValue[0] == '!';   /* "!none": anything but none */
            bool equal = strcmp(config.string(r->needs), r->needsValue + (other ? 1 : 0)) == 0;
            if (strcmp(config.string(r->setting), r->value) == 0 && equal == other) {
                problem(r->why);
            }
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

/* Finds the tool of every step, and the libraries it links; the first missing is
 * missingTool(). */
bool IDEBuildPlan::locateLibraries(Context &c, const IDETools &tools)
{
    CoreError err;
    for (int i = 0; i < c.libraryCount; i++) {
        const IDEToolInfo &tool = *c.libraries[i].library->tool;
        if (!tools.locate(tool, &c.libraryAt[i], &err)) {
            problem(err.message);
            if (!_missing) {
                _missing = &tool;
            }
        }
    }
    return _problems.count() == 0;
}

bool IDEBuildPlan::locateTools(Context &c, const IDETools &tools)
{
    CoreError err;
    int       s;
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
    p->readBy = NULL;
    p->tool = IDETools::find(step.tool);
    p->workingDir = c.request->dir;
    core_array_append(&_steps, &p);
    return p;
}

static const char INCLUDE_DIRS[] = "build.includeDirs";
static const char LIBRARIES[] = "build.libraries";

/* The arguments of the libraries the build links at the place `place` (IDE_LIBRARIES_COMPILE:
 * in the catalog's order; IDE_LIBRARIES_LINK: each before those it needs), ${root} each
 * library's. */
static bool libraryArguments(const char *place, IDEBuildPlan::Context &c, UIStringList *out,
                             CoreError *err)
{
    IDEChosenLibrary       linked[IDE_LIBRARIES_MAX];
    const IDEToolLocation *location = c.location;
    bool                   link = strcmp(place, IDE_LIBRARIES_LINK) == 0, ok = true;
    if (link) {
        IDELibraries::linkOrder(c.libraries, c.libraryCount, linked);
    }
    for (int i = 0; i < c.libraryCount && ok; i++) {
        const IDEChosenLibrary &l = link ? linked[i] : c.libraries[i];
        int at = 0;
        while (c.libraries[at].library != l.library) {
            at++;
        }
        c.location = &c.libraryAt[at];
        ok = expandWords(link ? l.build->link[l.variant] : l.build->compile[l.variant], c, out,
                         err);
    }
    c.location = location;
    return ok;
}

/* The items of `setting` (a list) as a row takes them: build.libraries' without the
 * catalog's (they come at their places, libraryArguments). */
static void listItems(const IDEResolvedConfig &config, const char *setting, UIStringList *out)
{
    UIStringList all;
    config.list(setting, &all);
    for (int i = 0; i < all.count(); i++) {
        IDELibraryVariant variant;
        bool              bad;
        if (strcmp(setting, LIBRARIES) != 0 ||
            (IDELibraries::ofItem(all.at(i).cStr(), &variant, &bad) == NULL && !bad)) {
            out->add(all.at(i).cStr());
        }
    }
}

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
        if (row->setting[0] == '$') {
            if (!libraryArguments(row->setting, c, out, err)) {
                return false;
            }
            continue;
        }
        if (!info || !IDEToolchains::applies(*row, config)) {
            continue;
        }
        items.clear();
        switch (info->type) {
        case IDE_SETTING_STRING:
            IDEProcessRun::splitArguments(value->as.string.ptr, &items);
            break;
        case IDE_SETTING_STRING_LIST:
            listItems(config, row->setting, &items);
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
    /* the objects: in the list's file, its inputs then naming it once */
    const IDEToolchainList *list = p.step->list;
    p.listLines.clear();
    if (list && list->head) {
        p.listLines.add(list->head);
    }
    for (i = 0; list && objects && i < objects->count(); i++) {
        c.object = objects->at(i);
        if (!expandWords(list->line, c, &p.listLines, &err)) {
            problem(err.message);
            return false;
        }
    }
    if (list && !optionArguments(list->after, c, &p.listLines, &err)) {
        problem(err.message);
        return false;
    }
    for (i = 0; i < (objects && !list ? objects->count() : 1); i++) {
        if (objects && !list) {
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
        CoreStr line;
        while (!has && core_str_next_line(data, size, &at, &line)) {   /* ^: a line's start */
            CoreRegexMatch m;
            has = core_regex_search(entry, line.ptr, line.len, 0, &m);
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

/* Whether `name` is the file name of one of `sources`. */
static bool hasNamed(const UIStringList &sources, CoreStr name)
{
    for (int i = 0; i < sources.count(); i++) {
        CoreStr other = core_path_filename(core_str_from_cstr(sources.at(i).cStr()));
        if (core_str_eq(other, name)) {
            return true;
        }
    }
    return false;
}

/* The sources of the libraries it links, after the project's `sources`: those the project
 * has none of the same name of. */
void IDEBuildPlan::librarySources(Context &c, UIStringList *sources)
{
    UIStringList own;
    own.assign(*sources);
    for (int i = 0; i < c.libraryCount; i++) {
        for (const char *const *s = c.libraries[i].build->sources; s && *s; s++) {
            UIString  path;
            CoreError err;
            c.location = &c.libraryAt[i];
            if (!expand(*s, c, &path, &err)) {
                problem(err.message);
            } else if (!hasNamed(own, core_path_filename(core_str_from_cstr(path.cStr())))) {
                sources->add(path.cStr());
            }
        }
    }
    c.location = NULL;
}

/* A COMPILE step for each of `sources` a step takes, each with the THEN steps that go on
 * with it: first the chains that make what others read (readBy), then the rest. */
void IDEBuildPlan::planSources(Context &c, const UIStringList &sources, const char *assembler)
{
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < sources.count(); i++) {
            const IDEToolchainStep *s = IDEToolchains::compileStep(
                *_toolchain, sources.at(i).cStr(), assembler, &c.request->config);
            if (s == NULL || (s->readBy != NULL) != (pass == 0)) {
                continue;
            }
            for (const IDEToolchainStep *t = s; t != NULL;
                 t = t + 1 < _toolchain->steps + _toolchain->stepCount &&
                             t[1].kind == IDE_STEP_THEN
                         ? t + 1
                         : NULL) {
                if (t == s || IDEToolchains::holds(t->when, &c.request->config)) {
                    IDEPlannedStep *p = addStep(c, *t);
                    p->source = sources.at(i);
                    p->readBy = s->readBy;
                }
            }
        }
    }
}

bool IDEBuildPlan::make(const IDEBuildRequest &request, const IDETools &tools)
{
    const char             *toolchainId = request.config.string("toolchain");
    const char             *assembler = request.config.string("assembler");
    const IDEToolchainStep *program, *link;
    UIStringList            objects;
    UIStringList            made, madeFiles;   /* readBy's patterns, and what its chain made */
    CoreError               err;
    CoreStrBuf              text;
    Context                 c;
    int                     i;

    clear();
    c.request = &request;
    c.location = NULL;
    _dir = request.dir;
    core_strbuf_init(&text);
    c.libraryCount = 0;
    _toolchain = IDEToolchains::find(request.config.platform(), toolchainId);
    c.toolchain = _toolchain;
    if (!_toolchain) {
        core_strbuf_append_fmt(&text, "%s has no toolchain \"%s\"",
                               IDEToolchains::platformName(request.config.platform()),
                               toolchainId);
        problem(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        _toolchain = NULL;
        return false;
    }
    /* the libraries it links (their sources are compiled too), then the steps, before any
     * command: their settings and tools first */
    c.libraryCount = IDELibraries::choose(request.config, c.libraries, IDE_LIBRARIES_MAX,
                                          &_problems);
    if (_problems.count() > 0 || !locateLibraries(c, tools)) {
        core_strbuf_fini(&text);
        return false;
    }
    program = IDEToolchains::step(*_toolchain, IDE_STEP_PROGRAM, &request.config);
    link = IDEToolchains::step(*_toolchain, IDE_STEP_LINK, &request.config);
    if (program) {
        UIString source;
        if (programSource(request, *program, &source)) {
            addStep(c, *program)->source = source;
        }
    } else {
        UIStringList sources;
        sources.assign(request.sources);
        librarySources(c, &sources);
        planSources(c, sources, assembler);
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
            /* those that go on with the link (the program made of what it linked) */
            for (const IDEToolchainStep *t = link + 1;
                 t < _toolchain->steps + _toolchain->stepCount && t->kind == IDE_STEP_THEN; t++) {
                if (IDEToolchains::holds(t->when, &request.config)) {
                    addStep(c, *t);
                }
            }
        }
    }
    core_strbuf_fini(&text);
    for (i = 0; i < request.resourceProblems.count(); i++) {
        problem(request.resourceProblems.at(i).cStr());
    }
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
    bool linked = false;   /* past the link: the steps that go on with it */
    for (i = 0; i < count(); i++) {
        IDEPlannedStep &p = **CORE_ARRAY_AT(&_steps, IDEPlannedStep *, i);
        bool            last = i + 1 == count();
        if (linked) {   /* reads what the one before wrote; the last writes the program */
            c.input = at(i - 1).output;
            c.objectDir = request.objects;
            c.stem = request.name;
            if (last) {
                p.output = _output;
            } else if (!p.step->object || !expand(p.step->object, c, &p.output, &err)) {
                problem(p.step->object ? err.message
                                       : "a step that goes on with the link names its object");
                return false;
            }
            p.inputs.clear();
            p.inputs.add(c.input.cStr());
            c.output = p.output;   /* ${output}: what it writes */
            if (!commandOf(c, p, NULL)) {
                return false;
            }
            continue;
        }
        if (p.step->kind == IDE_STEP_LINK) {
            p.inputs.assign(objects);
            p.output = _output;
            if (!last) {   /* steps go on with it: it writes its object */
                if (!p.step->object || !expand(p.step->object, c, &p.output, &err)) {
                    problem(p.step->object ? err.message
                                           : "a link that steps go on with names its object");
                    return false;
                }
                linked = true;
                c.output = p.output;
            }
            c.lines = _lines;
            if (p.step->list && !expand(p.step->list->file, c, &p.list, &err)) {
                problem(err.message);
                return false;
            }
            c.list = p.list;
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
        if (p.step->kind == IDE_STEP_COMPILE || p.step->kind == IDE_STEP_THEN) {
            bool goesOn = p.step->kind == IDE_STEP_THEN;   /* reads what the one before wrote */
            c.input = goesOn ? at(i - 1).output : UIString();
            placeObject(c, p.source.cStr());
            if (!expand(p.step->object ? p.step->object : _toolchain->object, c, &c.object,
                        &err)) {
                problem(err.message);
                return false;
            }
            p.output = c.object;
            if (p.readBy != NULL) {
                /* what others read, not linked: the chain's last file (planned first) */
                if (!goesOn) {
                    made.add(p.readBy);
                    madeFiles.add("");
                }
                madeFiles.set(madeFiles.count() - 1, c.object.cStr());
            } else if (goesOn) {
                objects.set(objects.count() - 1, c.object.cStr());
            } else {
                objects.add(c.object.cStr());
            }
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
        p.inputs.add((p.step->kind == IDE_STEP_THEN ? c.input : p.source).cStr());
        if (p.step->lines && strcmp(request.config.string("build.debugInfo"), "none") != 0 &&
            !expand(p.step->lines, c, &p.lines, &err)) {
            problem(err.message);
            return false;
        }
        c.lines = p.step->lines ? p.lines : _lines;   /* ${lines}: the step's, or the profile's */
        if (!commandOf(c, p, NULL) ||
            (p.step->workingDir && !expand(p.step->workingDir, c, &p.workingDir, &err))) {
            if (err.message[0] != '\0') {
                problem(err.message);
            }
            return false;
        }
        for (int m = 0; m < made.count() && p.step->kind == IDE_STEP_COMPILE; m++) {
            if (IDEToolchains::matches(made.at(m).cStr(), p.source.cStr())) {
                p.inputs.add(madeFiles.at(m).cStr());   /* it reads what a chain made */
            }
        }
    }
    c.output = _output;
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
    UIString        dir;

    c.request = &request;
    c.location = &location;
    c.toolchain = &toolchain;
    for (const char *const *p = toolchain.includes; p && *p; p++) {
        if (expand(*p, c, &dir, NULL)) {
            out->add(dir.cStr());
        }
    }
}

void IDEBuildPlan::libraryIncludeDirs(const IDEResolvedConfig &config, const IDETools &tools,
                                      UIStringList *out)
{
    IDEChosenLibrary chosen[IDE_LIBRARIES_MAX];
    int              n = IDELibraries::choose(config, chosen, IDE_LIBRARIES_MAX, NULL);
    for (int i = 0; i < n; i++) {
        IDEToolLocation location;
        if (tools.locate(*chosen[i].library->tool, &location, NULL)) {
            IDEBuildRequest request;
            Context         c;
            UIString        dir;
            c.request = &request;
            c.location = &location;
            for (const char *const *p = chosen[i].library->includes; p && *p; p++) {
                if (expand(*p, c, &dir, NULL) && out->find(dir.cStr()) < 0) {
                    out->add(dir.cStr());
                }
            }
        }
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
        addOutput(dir, p.list, out);
    }
    addOutput(_dir, _output, out);
    addOutput(_dir, _program, out);
    addOutput(_dir, _symbols, out);
    addOutput(_dir, _lines, out);
}
