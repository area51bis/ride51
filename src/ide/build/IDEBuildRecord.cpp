#include "ide/build/IDEBuildRecord.h"

#include "app/config_store.h"
#include "core/alloc.h"
#include "core/path.h"
#include "plat/fs.h"

#include <ctype.h>
#include <string.h>

static const int FORMAT = 1;

struct IDEBuildRecord::Record {
    UIString     output;
    UIStringList command;
    UIStringList inputs;
};

IDEBuildRecord::IDEBuildRecord()
{
    core_array_init(&_records, sizeof(Record *));
}

IDEBuildRecord::~IDEBuildRecord()
{
    size_t i;
    for (i = 0; i < _records.count; i++) {
        delete *CORE_ARRAY_AT(&_records, Record *, i);
    }
    core_array_fini(&_records);
}

IDEBuildRecord::Record *IDEBuildRecord::find(const char *output) const
{
    size_t i;
    for (i = 0; i < _records.count; i++) {
        Record *r = *CORE_ARRAY_AT(&_records, Record *, i);
        if (strcmp(r->output.cStr(), output) == 0) {
            return r;
        }
    }
    return NULL;
}

/* A JSON array of strings into `out`; false if it is not one. */
static bool readStrings(const CoreJsonValue *v, UIStringList *out)
{
    size_t i;
    if (!v || v->type != CORE_JSON_ARRAY) {
        return false;
    }
    for (i = 0; i < v->as.array.count; i++) {
        if (v->as.array.items[i]->type != CORE_JSON_STRING) {
            return false;
        }
        out->add(v->as.array.items[i]->as.string.ptr);
    }
    return true;
}

void IDEBuildRecord::load(const char *file)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    const CoreJsonValue *root = NULL, *outputs;
    size_t               i;

    for (i = 0; i < _records.count; i++) {
        delete *CORE_ARRAY_AT(&_records, Record *, i);
    }
    core_array_clear(&_records);
    _file.set(file);
    memset(&spec, 0, sizeof spec);
    spec.path = file;
    spec.current_format = FORMAT;
    core_arena_init(&arena, 0);
    if (app_config_load(&spec, &arena, &root, NULL) == APP_CONFIG_LOADED) {
        outputs = core_json_object_get(root, "outputs");
        for (i = 0; outputs && outputs->type == CORE_JSON_OBJECT && i < outputs->as.object.count;
             i++) {
            const CoreJsonMember &m = outputs->as.object.members[i];
            Record *r = new Record;
            r->output.set(m.key.ptr);
            if (readStrings(core_json_object_get(m.value, "command"), &r->command) &&
                readStrings(core_json_object_get(m.value, "inputs"), &r->inputs)) {
                core_array_append(&_records, &r);
            } else {
                delete r;
            }
        }
    }
    core_arena_fini(&arena);
}

static void writeStrings(CoreJsonWriter *w, const char *key, const UIStringList &list)
{
    int i;
    core_json_write_key(w, core_str_from_cstr(key));
    core_json_write_begin_array(w);
    for (i = 0; i < list.count(); i++) {
        core_json_write_string(w, core_str_from_cstr(list.at(i).cStr()));
    }
    core_json_write_end_array(w);
}

static void writeRecords(CoreJsonWriter *w, void *user)
{
    const CoreArray *records = (const CoreArray *)user;
    size_t i;
    core_json_write_key(w, CORE_STR_LIT("outputs"));
    core_json_write_begin_object(w);
    for (i = 0; i < records->count; i++) {
        const IDEBuildRecord::Record *r = *CORE_ARRAY_AT(records, IDEBuildRecord::Record *, i);
        core_json_write_key(w, core_str_from_cstr(r->output.cStr()));
        core_json_write_begin_object(w);
        writeStrings(w, "command", r->command);
        writeStrings(w, "inputs", r->inputs);
        core_json_write_end_object(w);
    }
    core_json_write_end_object(w);
}

bool IDEBuildRecord::save(CoreError *err) const
{
    AppConfigSpec spec;
    memset(&spec, 0, sizeof spec);
    spec.path = _file.cStr();
    spec.current_format = FORMAT;
    return app_config_save(&spec, writeRecords, (void *)&_records, err) == CORE_STATUS_OK;
}

static bool sameList(const UIStringList &a, const UIStringList &b)
{
    int i;
    if (a.count() != b.count()) {
        return false;
    }
    for (i = 0; i < a.count(); i++) {
        if (!a.at(i).equals(b.at(i).cStr())) {
            return false;
        }
    }
    return true;
}

bool IDEBuildRecord::upToDate(const char *output, const UIStringList &command) const
{
    const Record *r = find(output);
    PlatFileInfo  out, in;
    int           i;

    if (!r || !sameList(r->command, command) ||
        plat_file_info(output, &out, NULL) != CORE_STATUS_OK) {
        return false;
    }
    for (i = 0; i < r->inputs.count(); i++) {
        if (plat_file_info(r->inputs.at(i).cStr(), &in, NULL) != CORE_STATUS_OK ||
            in.mtime_ns > out.mtime_ns) {
            return false;
        }
    }
    return true;
}

void IDEBuildRecord::record(const char *output, const UIStringList &command,
                           const UIStringList &inputs)
{
    Record *r = find(output);
    if (!r) {
        r = new Record;
        r->output.set(output);
        core_array_append(&_records, &r);
    }
    r->command.assign(command);
    r->inputs.assign(inputs);
}

void IDEBuildRecord::forget(const char *output)
{
    size_t i;
    for (i = 0; i < _records.count; i++) {
        Record *r = *CORE_ARRAY_AT(&_records, Record *, i);
        if (strcmp(r->output.cStr(), output) == 0) {
            delete r;
            core_array_remove(&_records, i);
            return;
        }
    }
}

/* ---- Dependencies ------------------------------------------------------------- */

/* `name` (relative to `dir`) as an absolute, normalized path, added to
 * `out` unless it is there. */
static void addPath(UIStringList *out, const char *dir, CoreStr name)
{
    CoreStrBuf path;
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, dir);
    core_path_append(&path, name);
    core_path_normalize(&path);
    if (out->find(core_strbuf_cstr(&path)) < 0) {
        out->add(core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
}

bool IDEBuildRecord::readMakeDependencies(const char *depfile, const char *workingDir,
                                         UIStringList *out)
{
    char      *text = NULL;
    size_t     size = 0, i;
    CoreStrBuf joined, word;
    bool       afterTarget = false;

    if (plat_file_read_all(depfile, &text, &size, NULL) != CORE_STATUS_OK) {
        return false;
    }
    /* continued lines joined, escaped blanks kept as \x01 */
    core_strbuf_init(&joined);
    for (i = 0; i < size; i++) {
        if (text[i] == '\\' && i + 1 < size && (text[i + 1] == '\n' || text[i + 1] == '\r')) {
            i += text[i + 1] == '\r' && i + 2 < size && text[i + 2] == '\n' ? 2 : 1;
            core_strbuf_append_char(&joined, ' ');
        } else if (text[i] == '\\' && i + 1 < size && text[i + 1] == ' ') {
            core_strbuf_append_char(&joined, '\x01');
            i++;
        } else {
            core_strbuf_append_char(&joined, text[i]);
        }
    }
    core_free(text);
    /* the words after the target's ':' (one that ends a word: C:\ is not) */
    core_strbuf_init(&word);
    for (i = 0; i <= joined.len; i++) {
        char c = i < joined.len ? joined.data[i] : '\n';
        bool ends = i + 1 >= joined.len || isspace((unsigned char)joined.data[i + 1]);
        if (!afterTarget && c == ':' && ends) {
            afterTarget = true;
            core_strbuf_clear(&word);
        } else if (isspace((unsigned char)c)) {
            if (afterTarget && word.len > 0) {
                size_t k;
                for (k = 0; k < word.len; k++) {
                    word.data[k] = word.data[k] == '\x01' ? ' ' : word.data[k];
                }
                addPath(out, workingDir, core_strbuf_view(&word));
            }
            core_strbuf_clear(&word);
        } else {
            core_strbuf_append_char(&word, c);
        }
    }
    core_strbuf_fini(&word);
    core_strbuf_fini(&joined);
    return afterTarget;
}

/* A directive that reads a file: its word and whether that file's own
 * lines are read too (a source; a binary's are not). */
struct IncludeWord {
    const char *word;
    bool        nested;
};

static const IncludeWord MASM_WORDS[] = { { "include", true } };
/* SjASMPlus: INCLUDE, and the binaries INCBIN (INSERT, BINARY), INCHOB, INCTRD. */
static const IncludeWord SJASMPLUS_WORDS[] = {
    { "include", true }, { "incbin", false }, { "insert", false }, { "binary", false },
    { "inchob", false }, { "inctrd", false },
};

/* What starts an assembler's line before its directive: nothing (MASM), any word in the
 * first column (SjASMPlus), or a word marked as a label: "name:" or ".name" (z80asm, whose
 * directives may start in the first column). */
enum IncludeLabels { LABELS_NONE, LABELS_FIRST_COLUMN, LABELS_MARKED };

/* An assembler's lines: its directives that read files, and its labels. */
struct IncludeSyntax {
    const IncludeWord *words;
    size_t             count;
    IncludeLabels      labels;
};

/* z80asm: INCLUDE, and the binaries BINARY (INCBIN). */
static const IncludeWord Z80ASM_WORDS[] = {
    { "include", true }, { "binary", false }, { "incbin", false },
};

static const IncludeSyntax MASM = { MASM_WORDS, CORE_ARRAY_COUNT(MASM_WORDS), LABELS_NONE };
static const IncludeSyntax SJASMPLUS = { SJASMPLUS_WORDS, CORE_ARRAY_COUNT(SJASMPLUS_WORDS),
                                         LABELS_FIRST_COLUMN };
static const IncludeSyntax Z80ASM = { Z80ASM_WORDS, CORE_ARRAY_COUNT(Z80ASM_WORDS),
                                      LABELS_MARKED };

static bool blank(char c)
{
    return c == ' ' || c == '\t';
}

/* The file a line's directive names, or an empty view; *nested: whether its lines are read
 * too. A name in quotes or <> is what they hold; else it ends at a comma (INCBIN's offset), a
 * comment or the line's end. */
static CoreStr includeOf(const char *line, size_t len, const IncludeSyntax &syntax,
                         bool *nested)
{
    const IncludeWord *words = syntax.words;
    size_t i = 0, start, end, w, n = 0, count = syntax.count;
    if (syntax.labels != LABELS_NONE && len > 0 && !blank(line[0])) {
        size_t word = 0;
        while (word < len && !blank(line[word])) {
            word++;
        }
        if (syntax.labels == LABELS_FIRST_COLUMN || line[0] == '.' ||
            line[word - 1] == ':') {
            i = word;                                    /* the line's label */
        }
    }
    while (i < len && blank(line[i])) {
        i++;
    }
    for (w = 0; w < count; w++) {
        n = strlen(words[w].word);
        if (len - i > n && core_str_eq_nocase(core_str_make(line + i, n),
                                              core_str_from_cstr(words[w].word)) &&
            (line[i + n] == ' ' || line[i + n] == '\t')) {
            break;
        }
    }
    if (w == count) {
        return core_str_make(line, 0);
    }
    *nested = words[w].nested;
    start = i + n;
    while (start < len && (line[start] == ' ' || line[start] == '\t')) {
        start++;
    }
    if (start < len && (line[start] == '"' || line[start] == '<')) {
        char close = line[start] == '"' ? '"' : '>';
        end = start + 1;
        while (end < len && line[end] != close) {
            end++;
        }
        return end < len ? core_str_make(line + start + 1, end - start - 1)
                         : core_str_make(line, 0);
    }
    end = start;
    while (end < len && line[end] != ';' && line[end] != ',' && line[end] != '\r') {
        end++;
    }
    while (end > start && (line[end - 1] == ' ' || line[end - 1] == '\t')) {
        end--;
    }
    return core_str_make(line + start, end - start);
}

static bool findInclude(CoreStr name, const char *dir, const UIStringList &includeDirs,
                        CoreStrBuf *out)
{
    PlatFileInfo info;
    int          i;
    for (i = -1; i < includeDirs.count(); i++) {
        core_strbuf_clear(out);
        core_strbuf_append_cstr(out, i < 0 ? dir : includeDirs.at(i).cStr());
        core_path_append(out, name);
        core_path_normalize(out);
        if (plat_file_info(core_strbuf_cstr(out), &info, NULL) == CORE_STATUS_OK &&
            !info.is_dir) {
            return true;
        }
    }
    return false;
}

/* The files `source` reads through `words`, recursively through the sources among them. */
static void scanIncludes(const char *source, const UIStringList &includeDirs,
                         const IncludeSyntax &syntax, UIStringList *out)
{
    char      *text = NULL;
    size_t     size = 0, at = 0;
    CoreStr    dir = core_path_parent(core_str_from_cstr(source));
    UIString   dirText(dir.ptr, dir.len);
    CoreStrBuf found;

    if (plat_file_read_all(source, &text, &size, NULL) != CORE_STATUS_OK) {
        return;
    }
    core_strbuf_init(&found);
    while (at < size) {
        const char *nl = (const char *)memchr(text + at, '\n', size - at);
        size_t      len = nl ? (size_t)(nl - (text + at)) : size - at;
        bool        nested = false;
        CoreStr     name = includeOf(text + at, len, syntax, &nested);
        if (name.len > 0 && findInclude(name, dirText.cStr(), includeDirs, &found) &&
            out->find(core_strbuf_cstr(&found)) < 0) {
            UIString path(core_strbuf_cstr(&found));
            out->add(path.cStr());
            if (nested) {
                scanIncludes(path.cStr(), includeDirs, syntax, out);   /* once each */
            }
        }
        at += len + 1;
    }
    core_strbuf_fini(&found);
    core_free(text);
}

void IDEBuildRecord::scanIncludes(IDEDependencies kind, const char *source,
                                  const UIStringList &includeDirs, UIStringList *out)
{
    static const struct {
        IDEDependencies      kind;
        const IncludeSyntax *syntax;
    } SYNTAXES[] = {
        { IDE_DEPENDENCIES_MASM_INCLUDES, &MASM },
        { IDE_DEPENDENCIES_SJASMPLUS_INCLUDES, &SJASMPLUS },
        { IDE_DEPENDENCIES_Z80ASM_INCLUDES, &Z80ASM },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(SYNTAXES); i++) {
        if (SYNTAXES[i].kind == kind) {
            ::scanIncludes(source, includeDirs, *SYNTAXES[i].syntax, out);
        }
    }
}
