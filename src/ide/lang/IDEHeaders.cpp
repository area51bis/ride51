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
    const IDESpecLexer *lexer;   /* a reader's (_sources), NULL: read as C */

    Entry() : mtime(0), lexer(NULL) {}
};

IDEBuildContext::~IDEBuildContext() {}

const char IDEBuildContext::NOT_TRUSTED[] = "its commands run only in a trusted project";

const char *IDEBuildContext::commandsRefused(const char *file)
{
    CORE_UNUSED(file);
    return NOT_TRUSTED;
}

void IDEBuildContext::madeFiles(const char *file, UIStringList *paths, UIStringList *texts)
{
    CORE_UNUSED(file);
    CORE_UNUSED(paths);
    CORE_UNUSED(texts);
}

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
    core_array_init(&_sources, sizeof(Entry *));
}

IDEHeaders::~IDEHeaders()
{
    size_t i;
    for (i = 0; i < _entries.count; i++) {
        delete *CORE_ARRAY_AT(&_entries, Entry *, i);
    }
    for (i = 0; i < _sources.count; i++) {
        delete *CORE_ARRAY_AT(&_sources, Entry *, i);
    }
    core_array_fini(&_entries);
    core_array_fini(&_sources);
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

/* The entry of `list` for `path` (read with `lexer`; NULL: as C), made when new; NULL when it is
 * no file. When it is new or its file changed, `text` holds the file's lines (CoreStr into
 * `*data`) to analyse, then ended by endText; else `text` is left empty. */
IDEHeaders::Entry *IDEHeaders::entryFor(CoreArray *list, const char *path,
                                        const IDESpecLexer *lexer, char **data, CoreArray *text)
{
    Entry  *entry = NULL;
    int64_t mtime = 0;
    size_t  size = 0;
    *data = NULL;
    core_array_init(text, sizeof(CoreStr));
    for (size_t i = 0; i < list->count && !entry; i++) {
        Entry *e = *CORE_ARRAY_AT(list, Entry *, i);
        entry = e->lexer == lexer && e->path.equals(path) ? e : NULL;
    }
    if (!isFile(path, &mtime)) {
        return NULL;
    }
    if ((entry && entry->mtime == mtime) ||
        plat_file_read_all(path, data, &size, NULL) != CORE_STATUS_OK) {
        return entry;
    }
    if (!entry) {
        entry = new Entry();
        entry->path.set(path);
        entry->lexer = lexer;
        core_array_append(list, &entry);
    }
    entry->mtime = mtime;
    _reads++;
    splitLines(*data, size, text);
    return entry;
}

void IDEHeaders::endText(char *data, CoreArray *text)
{
    core_array_fini(text);
    core_free(data);
}

/* The header at `path`, analysed again if it changed since. */
IDEHeaders::Entry *IDEHeaders::load(const char *path, const IDESpecLexer &lexer)
{
    char     *data;
    CoreArray lines;
    Entry    *entry = entryFor(&_entries, path, NULL, &data, &lines);
    if (lines.count > 0) {
        IDECAnalysis analysis(lexer);
        analysis.analyze(CORE_ARRAY_DATA(&lines, CoreStr), (int)lines.count, path, NULL);
        entry->symbols.clear();
        entry->symbols.addAll(analysis.symbols());
        entry->symbols.seal();
        analysis.takeIndex(&entry->index);
        entry->includes.assign(analysis.includes());
    }
    endText(data, &lines);
    return entry;
}

void IDEHeaders::splitLines(const char *data, size_t size, CoreArray *lines)
{
    size_t start = 0;
    for (size_t i = 0; i <= size; i++) {
        if (i == size || data[i] == '\n') {
            size_t  end = i > start && data[i - 1] == '\r' ? i - 1 : i;
            CoreStr line = core_str_make(data + start, end - start);
            core_array_append(lines, &line);
            start = i + 1;
        }
    }
}

IDEHeaders::Entry *IDEHeaders::loadSource(const char *path, const IDESourceReader &reader)
{
    char     *data;
    CoreArray lines;
    Entry    *entry = entryFor(&_sources, path, &reader.sourceLexer(), &data, &lines);
    if (lines.count > 0) {
        entry->index.clear();
        entry->index.setPath(path);
        entry->includes.clear();
        reader.readSource(CORE_ARRAY_DATA(&lines, CoreStr), (int)lines.count, &entry->index,
                          &entry->includes);
        entry->index.seal();
    }
    endText(data, &lines);
    return entry;
}

/* The files `includes` names from `from` and theirs, read by `reader`, into `out` (Entry *)
 * when not there yet. */
void IDEHeaders::gatherSources(const char *from, const UIStringList &includes,
                               const IDESourceReader &reader, CoreArray *out, int depth)
{
    for (int i = 0; i < includes.count() && depth < MAX_DEPTH; i++) {
        UIString path;
        Entry   *e;
        bool     seen = false;
        if (!find(from, includes.at(i).cStr(), &path)) {
            continue;
        }
        for (size_t k = 0; k < out->count && !seen; k++) {
            seen = (*CORE_ARRAY_AT(out, Entry *, k))->path.equals(path.cStr());
        }
        if (!seen && (e = loadSource(path.cStr(), reader)) != NULL) {
            core_array_append(out, &e);
            gatherSources(e->path.cStr(), e->includes, reader, out, depth + 1);
        }
    }
}

void IDEHeaders::sourceIndexes(const char *file, const IDESourceReader &reader, bool withFile,
                               CoreArray *out)
{
    UIStringList              sources;
    CoreArray                 entries;   /* Entry * */
    const IDELanguageService *language = &languageOf(file);
    if (_provider == NULL) {
        return;
    }
    core_array_init(&entries, sizeof(Entry *));
    _provider->sources(file, &sources);
    for (int i = 0; i < sources.count(); i++) {
        const char *path = sources.at(i).cStr();
        Entry      *e;
        if (&languageOf(path) == language && (e = loadSource(path, reader)) != NULL) {
            core_array_append(&entries, &e);
        }
    }
    for (size_t i = 0, n = entries.count; i < n; i++) {   /* what they include */
        Entry *e = *CORE_ARRAY_AT(&entries, Entry *, i);
        gatherSources(e->path.cStr(), e->includes, reader, &entries, 0);
    }
    for (size_t i = 0; i < entries.count; i++) {
        const Entry *e = *CORE_ARRAY_AT(&entries, Entry *, i);
        if (withFile || !e->path.equals(file)) {
            const IDEFileIndex *ix = &e->index;
            core_array_append(out, &ix);
        }
    }
    core_array_fini(&entries);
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
