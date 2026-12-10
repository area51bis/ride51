#include "ide/help/IDEHelpZ51.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "ide/lang/IDEHeaders.h"
#include "ide/lang/IDELanguages.h"
#include "plat/fs.h"
#include "z51/z51.h"

#include <stdio.h>
#include <string.h>

/* A machine's library as a build of it sees a module. */
class Z51LibraryContext : public IDEBuildContext {
public:
    explicit Z51LibraryContext(const IDEHelpZ51Machine &m) : _m(m) {}
    virtual void includeDirs(const char *file, UIStringList *out)
    {
        (void)file;
        for (int i = 0; i < _m.dirs.count(); i++) {
            out->add(_m.dirs.at(i).cStr());
        }
    }
    virtual void compileArguments(const char *file, UIStringList *out)
    {
        (void)file;
        for (int i = 0; i < _m.arguments.count(); i++) {
            out->add(_m.arguments.at(i).cStr());
        }
    }

private:
    const IDEHelpZ51Machine &_m;
};

static bool addModule(const char *name, bool isDir, void *user)
{
    UIStringList *names = (UIStringList *)user;
    size_t        n = strlen(name);
    if (!isDir && n > 4 && strcmp(name + n - 4, ".z51") == 0) {
        int at = 0;   /* in the order of their names */
        while (at < names->count() && strcmp(names->at(at).cStr(), name) < 0) {
            at++;
        }
        names->insert(at, name);
    }
    return true;
}

/* `file` as the book keeps it (normalized, IDEHelpLibrary::declared), in `buf`. */
static const char *normalized(const char *file, CoreStrBuf *buf)
{
    core_strbuf_clear(buf);
    core_strbuf_append_cstr(buf, file);
    core_path_normalize(buf);
    return core_strbuf_cstr(buf);
}

/* Whether a definition is one of a module's names a program uses: a function, a type, a
 * constant, a variable, not a member or a local, not the module's own ('_'). */
static bool documented(const IDEDefinition &d)
{
    return d.parent < 0 && !d.isLocal() && d.kind != UI_TOKEN_FIELD && d.name[0] != '_';
}

/* ", " and `name` after `list`, unless it is there. */
static void addName(const char *list, const char *name, CoreStrBuf *out)
{
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, list);
    if (strstr(list, name) == NULL) {
        if (list[0]) {
            core_strbuf_append_cstr(out, ", ");
        }
        core_strbuf_append_cstr(out, name);
    }
}

/* Adds `machine` to topic `t`'s machines (its detail and where). */
static void addMachine(IDEHelpBook *book, int t, const char *machine, const char *module)
{
    CoreStrBuf list;
    core_strbuf_init(&list);
    addName(book->topicAt(t).detail, machine, &list);
    book->topicAt(t).detail = book->keep(core_strbuf_view(&list));
    core_strbuf_clear(&list);
    core_strbuf_append_fmt(&list, "import \"%s\" (%s)", module, book->topicAt(t).detail);
    book->topicAt(t).where = book->keep(core_strbuf_view(&list));
    core_strbuf_fini(&list);
}

/* The names `index` declares, topics of the module `topic` (`module` its name for import). */
static void addNames(IDEHelpBook *book, const IDEFileIndex &index, int topic, const char *module,
                     const char *machine, bool newModule)
{
    CoreArray  order;
    CoreStrBuf path;
    core_strbuf_init(&path);
    core_array_init(&order, sizeof(int));
    index.inFileOrder(&order);
    for (size_t k = 0; k < order.count; k++) {
        const IDEDefinition &d = index.at(*CORE_ARRAY_AT(&order, int, k));
        CoreStr              name = core_str_make(d.name, d.nameLength);
        if (!documented(d)) {
            continue;
        }
        int t = book->declared(normalized(index.path().cStr(), &path), name);
        if (t < 0) {
            t = book->addTopic(name);
            IDEHelpTopic &n = book->topicAt(t);
            n.section = -1;
            n.syntax = book->keep(core_str_from_cstr(d.signature));
            n.text = book->keep(core_str_from_cstr(d.doc));
            n.file = book->keep(core_str_from_cstr(normalized(index.path().cStr(), &path)));
            n.line = d.line;
        }
        addMachine(book, t, machine, module);
        if (newModule) {
            book->addMember(topic, t);
        }
    }
    core_array_fini(&order);
    core_strbuf_fini(&path);
}

/* The module `path` of `m`, imported as `prefix` and its name ("zx/" for a machine's, D-101; ""
 * for the common library's): its topic (one for every machine that reads the file) and those of
 * its names. */
static void addModuleTopic(IDEHelpBook *book, IDEIndexedAnalysis *analysis,
                           const IDEHelpZ51Machine &m, const char *path, const char *prefix)
{
    char      *text = NULL;
    size_t     length = 0;
    CoreArray  lines;
    CoreStrBuf doc;
    IDEHeaders headers;
    Z51LibraryContext context(m);
    CoreStr    base = core_path_filename(core_str_from_cstr(path));
    char       name[64];

    if (plat_file_read_all(path, &text, &length, NULL) != CORE_STATUS_OK) {
        return;
    }
    snprintf(name, sizeof(name), "%s%.*s", prefix, (int)base.len - 4, base.ptr);
    CoreStr module = core_str_from_cstr(name);   /* without .z51 */
    core_array_init(&lines, sizeof(CoreStr));
    CoreStr l;
    for (size_t at = 0; core_str_next_line(text, length, &at, &l);) {
        core_array_append(&lines, &l);
    }
    headers.setProvider(&context);
    analysis->analyze(CORE_ARRAY_DATA(&lines, CoreStr), (int)lines.count, path, &headers);

    core_strbuf_init(&doc);
    const char *file = book->keep(core_str_from_cstr(normalized(path, &doc)));
    int         topic = book->declared(file, module);
    bool        newModule = topic < 0;
    if (newModule) {
        topic = book->addTopic(module);
        core_strbuf_clear(&doc);
        z51_module_doc(text, &doc);
        book->topicAt(topic).text = book->keep(core_strbuf_view(&doc));
        book->topicAt(topic).file = file;
    }
    core_strbuf_fini(&doc);
    addMachine(book, topic, m.name.cStr(), name);
    addNames(book, analysis->index(), topic, name, m.name.cStr(), newModule);
    for (int i = 0; i < analysis->includedCount(); i++) {
        const IDEFileIndex &inc = analysis->included(i);
        CoreStr             f = core_str_from_cstr(inc.path().cStr());
        if (!core_str_ends_with(f, CORE_STR_LIT(".z51"))) {   /* #include'd, not imported */
            addNames(book, inc, topic, name, m.name.cStr(), newModule);
        }
    }
    core_array_fini(&lines);
    core_free(text);
}

/* The modules in `dir` (none when it is not there), imported as `prefix` and their names. */
static void addModules(IDEHelpBook *book, IDEIndexedAnalysis *analysis,
                       const IDEHelpZ51Machine &m, const char *dir, const char *prefix)
{
    UIStringList names;
    plat_dir_list(dir, addModule, &names, NULL);
    for (int k = 0; k < names.count(); k++) {
        CoreStrBuf path;
        core_strbuf_init(&path);
        core_strbuf_append_cstr(&path, dir);
        core_path_append(&path, core_str_from_cstr(names.at(k).cStr()));
        addModuleTopic(book, analysis, m, core_strbuf_cstr(&path), prefix);
        core_strbuf_fini(&path);
    }
}

/* The folder of `m`'s library: its machine's (--machine in its arguments) */
static const char *libraryOf(const IDEHelpZ51Machine &m)
{
    Z51Options options;
    char       err[160];
    z51_options_init(&options);
    for (int i = 1; i < m.arguments.count();) {   /* after the program */
        const char *words[2] = { m.arguments.at(i).cStr(),
                                 i + 1 < m.arguments.count() ? m.arguments.at(i + 1).cStr() : "" };
        int took = z51_options_parse(&options, 2, words, 0, err, sizeof(err));
        i += took > 0 ? took : 1;
    }
    return z51_profile(options.machine)->library;
}

void IDEHelpZ51::make(const IDEHelpZ51Machine *machines, int count, IDEHelpBook *out)
{
    const IDELanguageService *z51 = IDELanguages::byId("z51");
    IDEIndexedAnalysis *analysis = static_cast<IDEIndexedAnalysis *>(z51->createAnalysis());

    out->setTitle("Z51 library");
    out->setLanguages("z51");
    out->setDescription("The modules of Z51's library, as each machine has them: a program "
                        "brings one in with import \"name\" (the common library's) or import "
                        "\"zx/name\" (a machine's) and calls its names.");
    out->addSection("Modules");
    for (int i = 0; i < count; i++) {
        char machine[16];   /* its library's folder in the library's ("zx/") */
        snprintf(machine, sizeof(machine), "%s/", libraryOf(machines[i]));
        for (int d = 0; d < machines[i].dirs.count(); d++) {
            addModules(out, analysis, machines[i], machines[i].dirs.at(d).cStr(), "");
            CoreStrBuf own;
            core_strbuf_init(&own);
            core_strbuf_append_cstr(&own, machines[i].dirs.at(d).cStr());
            core_path_append(&own, core_str_make(machine, strlen(machine) - 1));
            addModules(out, analysis, machines[i], core_strbuf_cstr(&own), machine);
            core_strbuf_fini(&own);
        }
    }
    delete analysis;
}
