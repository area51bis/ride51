#include "ide/lang/IDEHeaders.h"

#include "core/alloc.h"
#include "core/path.h"
#include "ide/lang/IDECAnalysis.h"
#include "ide/lang/IDELanguages.h"
#include "plat/fs.h"

#include <string.h>

enum { MAX_DEPTH = 32 };

/* A header read: its symbols and what it includes, as of `mtime`. */
struct IDEHeaders::Entry {
    UIString       path;
    int64_t        mtime;
    IDESymbolTable symbols;
    IDEFileIndex   index;
    UIStringList   includes;
};

IDEBuildContext::~IDEBuildContext() {}

const IDELanguageService &IDEHeaders::languageOf(const char *file) const
{
    UIString assembly;
    if (_provider != NULL) {
        _provider->assemblyLanguage(file, &assembly);
    }
    return IDELanguages::forFile(file, assembly.cStr());
}

void IDEBuildContext::compileTool(const char *file, UIString *out)
{
    (void)file;
    out->set("");
}

void IDEBuildContext::compilePlatform(const char *file, UIString *out)
{
    (void)file;
    out->set("");
}

void IDEBuildContext::assemblyLanguage(const char *file, UIString *out)
{
    CORE_UNUSED(file);
    out->set("");
}

void IDEBuildContext::sources(const char *file, UIStringList *out)
{
    CORE_UNUSED(file);
    CORE_UNUSED(out);
}

void IDEBuildContext::buildDir(const char *file, UIString *out)
{
    CORE_UNUSED(file);
    out->set("");
}

void IDEBuildContext::commandTools(const char *file, UIString *out)
{
    CORE_UNUSED(file);
    out->set("");
}

IDEHeaders::IDEHeaders() : _provider(NULL), _reads(0)
{
    core_array_init(&_entries, sizeof(Entry *));
}

IDEHeaders::~IDEHeaders()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        delete *CORE_ARRAY_AT(&_entries, Entry *, i);
    }
    core_array_fini(&_entries);
}

static bool isFile(const char *path, int64_t *mtime)
{
    PlatFileInfo info;
    if (plat_file_info(path, &info, NULL) != CORE_STATUS_OK || info.is_dir) {
        return false;
    }
    if (mtime) {
        *mtime = info.mtime_ns;
    }
    return true;
}

/* Whether `name` is a file in `dir`; its path in `candidate`. */
static bool foundIn(CoreStr dir, CoreStr name, CoreStrBuf *candidate)
{
    core_strbuf_clear(candidate);
    core_strbuf_append_str(candidate, dir);
    core_path_append(candidate, name);
    core_path_normalize(candidate);
    return isFile(core_strbuf_cstr(candidate), NULL);
}

/* Where `include` ("<x.h>" or "\"x.h\"") is, from the file `from`: a
 * quoted one beside it, then in the include directories, then in the
 * directories above it (a tree that includes from its root, as
 * "emu/dos/dos.h" from src/emu/dos/dos.c built with -Isrc); one in <>
 * only in the include directories. */
bool IDEHeaders::resolve(const char *from, const char *include, const UIStringList &dirs,
                         UIString *path) const
{
    size_t     len = strlen(include);
    bool       quoted = len >= 2 && include[0] == '"';
    CoreStr    name = core_str_make(include + 1, len >= 2 ? len - 2 : 0);
    CoreStr    here = core_path_parent(core_str_from_cstr(from));
    CoreStrBuf candidate;
    int        i;
    bool       found = false;

    if (len < 3 || !(quoted || include[0] == '<')) {
        return false;
    }
    core_strbuf_init(&candidate);
    found = quoted && foundIn(here, name, &candidate);
    for (i = 0; i < dirs.count() && !found; i++) {
        found = foundIn(core_str_from_cstr(dirs.at(i).cStr()), name, &candidate);
    }
    while (quoted && !found && here.len > 0) {
        CoreStr up = core_path_parent(here);
        if (up.len == here.len) {
            break;   /* the root */
        }
        here = up;
        found = foundIn(here, name, &candidate);
    }
    if (found) {
        path->set(core_strbuf_cstr(&candidate));
    }
    core_strbuf_fini(&candidate);
    return found;
}

/* The header at `path`, analysed again if it changed since. */
IDEHeaders::Entry *IDEHeaders::load(const char *path, const IDESpecLexer &lexer)
{
    Entry  *entry = NULL;
    int64_t mtime = 0;
    char   *data = NULL;
    size_t  size = 0, i, start = 0;
    CoreArray lines;

    for (i = 0; i < _entries.count && !entry; i++) {
        Entry *e = *CORE_ARRAY_AT(&_entries, Entry *, i);
        if (e->path.equals(path)) {
            entry = e;
        }
    }
    if (!isFile(path, &mtime)) {
        return NULL;
    }
    if (entry && entry->mtime == mtime) {
        return entry;
    }
    if (plat_file_read_all(path, &data, &size, NULL) != CORE_STATUS_OK) {
        return entry;
    }
    if (!entry) {
        entry = new Entry();
        entry->path.set(path);
        core_array_append(&_entries, &entry);
    }
    entry->mtime = mtime;
    _reads++;
    core_array_init(&lines, sizeof(CoreStr));
    for (i = 0; i <= size; i++) {
        if (i == size || data[i] == '\n') {
            size_t  end = i > start && data[i - 1] == '\r' ? i - 1 : i;
            CoreStr line = core_str_make(data + start, end - start);
            core_array_append(&lines, &line);
            start = i + 1;
        }
    }
    {
        IDECAnalysis analysis(lexer);
        analysis.analyze(CORE_ARRAY_DATA(&lines, CoreStr), (int)lines.count, path, NULL);
        entry->symbols.clear();
        entry->symbols.addAll(analysis.symbols());
        entry->symbols.seal();
        analysis.takeIndex(&entry->index);
        entry->includes.assign(analysis.includes());
    }
    core_array_fini(&lines);
    core_free(data);
    return entry;
}

void IDEHeaders::gather(const char *from, const UIStringList &includes,
                        const UIStringList &dirs, const IDESpecLexer &lexer, UIStringList *seen,
                        IDESymbolTable *out, CoreArray *indexes, int depth)
{
    int i;
    for (i = 0; i < includes.count() && depth < MAX_DEPTH; i++) {
        UIString path;
        Entry   *entry;
        if (!resolve(from, includes.at(i).cStr(), dirs, &path) || seen->find(path.cStr()) >= 0) {
            continue;
        }
        seen->add(path.cStr());
        entry = load(path.cStr(), lexer);
        if (entry) {
            UIStringList        nested;
            const IDEFileIndex *index = &entry->index;
            nested.assign(entry->includes);   /* the entry may be read again below */
            out->addAll(entry->symbols);
            if (indexes) {
                core_array_append(indexes, &index);
            }
            gather(path.cStr(), nested, dirs, lexer, seen, out, indexes, depth + 1);
        }
    }
}

void IDEHeaders::collect(const char *file, const UIStringList &includes,
                         const IDESpecLexer &lexer, IDESymbolTable *out, CoreArray *indexes)
{
    UIStringList dirs, seen;
    if (_provider) {
        _provider->includeDirs(file, &dirs);
    }
    gather(file, includes, dirs, lexer, &seen, out, indexes, 0);
}

/* The entries of the sources the build of `file` compiles in its language (`file`'s own too,
 * `withFile`). */
void IDEHeaders::sourceEntries(const char *file, const IDESpecLexer &lexer, bool withFile,
                               CoreArray *out)
{
    UIStringList sources;
    const IDELanguageService *language = &languageOf(file);
    if (_provider == NULL) {
        return;
    }
    _provider->sources(file, &sources);
    for (int i = 0; i < sources.count(); i++) {
        const char *path = sources.at(i).cStr();
        Entry      *e;
        if ((withFile || strcmp(path, file) != 0) && &languageOf(path) == language &&
            (e = load(path, lexer)) != NULL) {
            core_array_append(out, &e);
        }
    }
}

void IDEHeaders::definitions(const char *file, CoreStr name, const IDESpecLexer &lexer,
                             CoreArray *out)
{
    CoreArray entries;   /* Entry * */
    core_array_init(&entries, sizeof(Entry *));
    sourceEntries(file, lexer, false, &entries);
    for (size_t i = 0; i < entries.count; i++) {
        const Entry *e = *CORE_ARRAY_AT(&entries, Entry *, i);
        int          first, n = e->index.named(name, &first);
        for (int k = 0; k < n; k++) {
            IDESymbolRef r;
            r.index = &e->index;
            r.def = e->index.byName(first + k);
            if (r->body) {
                core_array_append(out, &r);
            }
        }
    }
    core_array_fini(&entries);
}

void IDEHeaders::indexes(const char *file, const IDESpecLexer &lexer, bool withFile,
                         CoreArray *out)
{
    CoreArray      entries;   /* Entry * */
    UIStringList   dirs, seen;
    IDESymbolTable symbols;
    core_array_init(&entries, sizeof(Entry *));
    sourceEntries(file, lexer, withFile, &entries);
    for (size_t i = 0; i < entries.count; i++) {   /* their includes read too */
        const Entry *e = *CORE_ARRAY_AT(&entries, Entry *, i);
        UIStringList includes;
        includes.assign(e->includes);   /* (an entry may be read again in gather) */
        dirs.clear();
        _provider->includeDirs(e->path.cStr(), &dirs);
        gather(e->path.cStr(), includes, dirs, lexer, &seen, &symbols, NULL, 0);
    }
    core_array_fini(&entries);
    for (size_t i = 0; i < _entries.count; i++) {   /* every file read so far */
        const IDEFileIndex *ix = &(*CORE_ARRAY_AT(&_entries, Entry *, i))->index;
        if (withFile || !ix->path().equals(file)) {
            core_array_append(out, &ix);
        }
    }
}

void IDEHeaders::declarations(CoreStr name, CoreArray *out) const
{
    for (size_t i = 0; i < _entries.count; i++) {
        const Entry *e = *CORE_ARRAY_AT(&_entries, const Entry *, i);
        int          first, n = e->index.named(name, &first);
        for (int k = 0; k < n; k++) {
            IDESymbolRef r;
            r.index = &e->index;
            r.def = e->index.byName(first + k);
            if (!r->body && r->kind == UI_TOKEN_FUNCTION) {
                core_array_append(out, &r);
            }
        }
    }
}
