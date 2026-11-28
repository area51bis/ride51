#include "ide/lang/IDEAsmAnalysis.h"

#include "core/alloc.h"
#include "ide/lang/IDEHeaders.h"
#include "plat/fs.h"

#include <string.h>

/* A file read for its declarations (an include), kept while it does not change. */
struct IDEAsmAnalysis::File {
    UIString     path;
    int64_t      mtime;
    IDEFileIndex index;
    UIStringList includes;
};

/* ---- What declares a name (the header's table) ---------------------------------- */

static const char *const CONSTANT_AFTER[] = { "equ", "=", "defl", NULL };   /* name equ v */
static const char *const DEFINES[] = { "%define", "%xdefine", "%assign", "define", "defc",
                                       NULL };                                /* %define n v */
static const char *const MACROS[] = { "%macro", "macro", NULL };             /* macro name */
static const char *const MACRO_AFTER[] = { "macro", NULL };                  /* name macro */
static const char *const PROCS[] = { "proc", NULL };                         /* name proc */
static const char *const STRUCTS[] = { "struc", "struct", NULL };            /* struc name */
static const char *const ENDS[] = { "endp", "ends", "endm", NULL };          /* name endp */

static bool inList(const char *const *words, CoreStr word)
{
    for (; *words != NULL; words++) {
        if (core_str_eq_nocase(word, core_str_from_cstr(*words))) {
            return true;
        }
    }
    return false;
}

static CoreStr trimmed(CoreStr s)
{
    while (s.len > 0 && (s.ptr[0] == ' ' || s.ptr[0] == '\t')) {
        s = core_str_make(s.ptr + 1, s.len - 1);
    }
    while (s.len > 0 && (s.ptr[s.len - 1] == ' ' || s.ptr[s.len - 1] == '\t')) {
        s.len--;
    }
    return s;
}

/* A token that may be a name being declared (not an instruction, a register, a number...). */
static bool isNameToken(const UIToken &t)
{
    return t.kind == UI_TOKEN_LABEL || t.kind == UI_TOKEN_NAME || t.kind == UI_TOKEN_TEXT ||
           t.kind == UI_TOKEN_FUNCTION || t.kind == UI_TOKEN_CONSTANT || t.kind == UI_TOKEN_TYPE;
}

/* A comment's text without its ';'s and the blank after them. */
static CoreStr commentText(CoreStr c)
{
    while (c.len > 0 && c.ptr[0] == ';') {
        c = core_str_make(c.ptr + 1, c.len - 1);
    }
    return trimmed(c);
}

/* ---- The analysis ---------------------------------------------------------------- */

IDEAsmAnalysis::IDEAsmAnalysis(const IDESpecLexer &lexer) : _lexer(lexer)
{
    core_array_init(&_files, sizeof(File *));
    core_array_init(&_included, sizeof(const IDEFileIndex *));
}

IDEAsmAnalysis::~IDEAsmAnalysis()
{
    for (size_t i = 0; i < _files.count; i++) {
        delete *CORE_ARRAY_AT(&_files, File *, i);
    }
    core_array_fini(&_files);
    core_array_fini(&_included);
}

const IDEIncludeSyntax *IDEAsmAnalysis::includeSyntax() const
{
    static const char *const WORDS[] = { "include", NULL };   /* %include, INCLUDE */
    static const IDEIncludeSyntax SYNTAX = { WORDS, NULL };
    return &SYNTAX;
}

const IDEFileIndex &IDEAsmAnalysis::included(int i) const
{
    return **CORE_ARRAY_AT(&_included, const IDEFileIndex *, (size_t)i);
}

void IDEAsmAnalysis::read(const CoreStr *lines, int count, IDEFileIndex *index,
                          UIStringList *includes) const
{
    CoreArray  tokens, locals;   /* UIToken; int: the local labels of the label above */
    CoreStrBuf doc;
    int        state = 0, owner = -1;
    core_array_init(&tokens, sizeof(UIToken));
    core_array_init(&locals, sizeof(int));
    core_strbuf_init(&doc);
    for (int line = 0; line < count; line++) {
        CoreStr        text = lines[line];
        const UIToken *t;
        int            n, k0 = -1, k1 = -1, comment = -1;
        core_array_clear(&tokens);
        state = _lexer.lexLine(text, state, &tokens);
        t = CORE_ARRAY_DATA(&tokens, UIToken);
        n = (int)tokens.count;
        for (int k = 0; k < n; k++) {
            if (t[k].kind == UI_TOKEN_COMMENT) {
                comment = comment < 0 ? k : comment;
            } else if (k0 < 0) {
                k0 = k;
            } else if (k1 < 0) {
                k1 = k;
            }
        }
        if (k0 < 0) {   /* a comment line adds to the documentation; a blank one ends it */
            if (comment >= 0) {
                CoreStr c = commentText(
                    core_str_make(text.ptr + t[comment].start, (size_t)t[comment].length));
                core_strbuf_append_cstr(&doc, doc.len ? "\n" : "");
                core_strbuf_append_str(&doc, c);
            } else {
                core_strbuf_clear(&doc);
            }
            continue;
        }
        {
            IDEAssistPoint point = { line, 0, text, t, n };
            UIString       written;
            if (includeWritten(point, true, &written)) {
                includes->add(written.cStr());
            }
        }
        CoreStr w0 = core_str_make(text.ptr + t[k0].start, (size_t)t[k0].length);
        CoreStr w1 = k1 >= 0 ? core_str_make(text.ptr + t[k1].start, (size_t)t[k1].length)
                             : core_str_make("", 0);
        size_t  codeEnd = comment >= 0 ? (size_t)t[comment].start : text.len;
        int     nameToken = -1, restFrom = -1;
        UITokenKind kind = UI_TOKEN_LABEL;
        if (inList(DEFINES, w0) || inList(MACROS, w0) || inList(STRUCTS, w0)) {
            if (k1 >= 0 && isNameToken(t[k1])) {   /* the directive, then the name */
                nameToken = k1;
                kind = inList(DEFINES, w0) ? UI_TOKEN_CONSTANT
                       : inList(MACROS, w0) ? UI_TOKEN_MACRO
                                            : UI_TOKEN_TYPE;
                restFrom = t[k1].start + t[k1].length;
            }
        } else if (isNameToken(t[k0]) && !inList(ENDS, w1)) {   /* the name, then what it is */
            bool colon = w0.len > 0 && w0.ptr[w0.len - 1] == ':';
            nameToken = k0;
            restFrom = k1 >= 0 ? t[k1].start + t[k1].length : (int)codeEnd;
            if (inList(CONSTANT_AFTER, w1)) {
                kind = UI_TOKEN_CONSTANT;
            } else if (inList(MACRO_AFTER, w1)) {
                kind = UI_TOKEN_MACRO;
            } else if (inList(STRUCTS, w1)) {
                kind = UI_TOKEN_TYPE;
            } else if (!inList(PROCS, w1) && !(t[k0].start == 0 || colon)) {
                nameToken = -1;   /* an indented name that declares nothing */
            }
        }
        if (nameToken >= 0) {
            CoreStr name = core_str_make(text.ptr + t[nameToken].start,
                                         (size_t)t[nameToken].length);
            CoreStr rest = (size_t)restFrom < codeEnd
                               ? trimmed(core_str_make(text.ptr + restFrom,
                                                       codeEnd - (size_t)restFrom))
                               : core_str_make("", 0);
            if (name.len > 0 && name.ptr[name.len - 1] == ':') {
                name.len--;
            }
            if (kind == UI_TOKEN_CONSTANT && rest.len > 0 && rest.ptr[0] == '=') {
                rest = trimmed(core_str_make(rest.ptr + 1, rest.len - 1));   /* defc n = v */
            }
            if (doc.len == 0 && comment >= 0) {   /* the comment after it on its line */
                core_strbuf_append_str(&doc, commentText(core_str_make(
                                                 text.ptr + t[comment].start,
                                                 (size_t)t[comment].length)));
            }
            IDEDefinition d;
            memset(&d, 0, sizeof(d));
            d.name = index->keep(name);
            d.nameLength = (uint32_t)name.len;
            d.kind = kind;
            d.line = line;
            d.column = t[nameToken].start;
            d.signature = index->keep(trimmed(core_str_make(text.ptr, codeEnd)));
            d.detail = index->keep(kind == UI_TOKEN_LABEL ? core_str_make("", 0) : rest);
            d.params = d.typeName = d.bases = "";
            d.scope = "";
            d.doc = index->keep(core_strbuf_view(&doc));
            d.parent = d.function = -1;
            d.from = d.to = line;
            d.body = true;
            bool local = kind == UI_TOKEN_LABEL && name.ptr[0] == '.';
            if (local && owner >= 0) {
                d.scope = index->at(owner).name;
                d.from = index->at(owner).line;
            }
            int def = index->add(d);
            if (local) {
                core_array_append(&locals, &def);
            } else if (kind == UI_TOKEN_LABEL) {   /* the locals above end before it */
                for (size_t i = 0; i < locals.count; i++) {
                    index->at(*CORE_ARRAY_AT(&locals, int, i)).to = line - 1;
                }
                core_array_clear(&locals);
                owner = def;
            }
        }
        core_strbuf_clear(&doc);
    }
    for (size_t i = 0; i < locals.count; i++) {
        index->at(*CORE_ARRAY_AT(&locals, int, i)).to = count - 1;
    }
    core_strbuf_fini(&doc);
    core_array_fini(&locals);
    core_array_fini(&tokens);
}

void IDEAsmAnalysis::analyze(const CoreStr *lines, int count, const char *file,
                             IDEHeaders *headers)
{
    _index.clear();
    _index.setPath(file);
    _includes.clear();
    read(lines, count, &_index, &_includes);
    _index.seal();
    core_array_clear(&_included);
    if (file != NULL && file[0] != '\0') {
        gather(file, _includes, headers, 0);
    }
}

IDEAsmAnalysis::File *IDEAsmAnalysis::load(const char *path)
{
    PlatFileInfo info;
    File        *f = NULL;
    char        *data = NULL;
    size_t       size = 0, start = 0;
    CoreArray    lines;
    if (plat_file_info(path, &info, NULL) != CORE_STATUS_OK || info.is_dir) {
        return NULL;
    }
    for (size_t i = 0; i < _files.count && f == NULL; i++) {
        File *e = *CORE_ARRAY_AT(&_files, File *, i);
        f = e->path.equals(path) ? e : NULL;
    }
    if (f != NULL && f->mtime == info.mtime_ns) {
        return f;
    }
    if (plat_file_read_all(path, &data, &size, NULL) != CORE_STATUS_OK) {
        return NULL;
    }
    if (f == NULL) {
        f = new File();
        f->path.set(path);
        core_array_append(&_files, &f);
    }
    f->mtime = info.mtime_ns;
    core_array_init(&lines, sizeof(CoreStr));
    for (size_t i = 0; i <= size; i++) {
        if (i == size || data[i] == '\n') {
            size_t  end = i > start && data[i - 1] == '\r' ? i - 1 : i;
            CoreStr line = core_str_make(data + start, end - start);
            if (i < size || end > start) {
                core_array_append(&lines, &line);
            }
            start = i + 1;
        }
    }
    f->index.clear();
    f->index.setPath(path);
    f->includes.clear();
    read(CORE_ARRAY_DATA(&lines, CoreStr), (int)lines.count, &f->index, &f->includes);
    f->index.seal();
    core_array_fini(&lines);
    core_free(data);
    return f;
}

void IDEAsmAnalysis::gather(const char *from, const UIStringList &includes, IDEHeaders *headers,
                            int depth)
{
    IDEHeaders none;
    for (int i = 0; i < includes.count(); i++) {
        UIString path;
        bool     seen = false;
        File    *f;
        if (!(headers != NULL ? headers : &none)->find(from, includes.at(i).cStr(), &path)) {
            continue;
        }
        for (size_t k = 0; k < _included.count && !seen; k++) {
            seen = (*CORE_ARRAY_AT(&_included, const IDEFileIndex *, k))->path().equals(
                path.cStr());
        }
        if (seen || path.equals(from) || (f = load(path.cStr())) == NULL) {
            continue;
        }
        const IDEFileIndex *ix = &f->index;
        core_array_append(&_included, &ix);
        if (depth + 1 < MAX_DEPTH) {
            gather(path.cStr(), f->includes, headers, depth + 1);
        }
    }
}

UITokenKind IDEAsmAnalysis::nameKind(int line, CoreStr name, UITokenKind guess) const
{
    int first;
    CORE_UNUSED(line);
    if (_index.named(name, &first) > 0) {
        return _index.at(_index.byName(first)).kind;
    }
    for (int i = 0; i < includedCount(); i++) {
        if (included(i).named(name, &first) > 0) {
            return included(i).at(included(i).byName(first)).kind;
        }
    }
    return guess;
}

/* No functions: a label's local labels are its "locals" (localsAt). */
int IDEAsmAnalysis::functionAt(int line) const
{
    CORE_UNUSED(line);
    return -1;
}

int IDEAsmAnalysis::functionDef(int function) const
{
    CORE_UNUSED(function);
    return -1;
}

void IDEAsmAnalysis::localsAt(int line, CoreArray *out) const
{
    for (int i = 0; i < _index.count(); i++) {
        const IDEDefinition &d = _index.at(i);
        if (d.kind == UI_TOKEN_LABEL && d.scope[0] && d.from <= line && line <= d.to) {
            core_array_append(out, &i);
        }
    }
}

void IDEAsmAnalysis::definitionsElsewhere(CoreStr name, const char *file, IDEHeaders *headers,
                                          CoreArray *out) const
{
    (void)name, (void)file, (void)headers, (void)out;
}

void IDEAsmAnalysis::projectIndexes(const char *file, IDEHeaders *headers, bool withFile,
                                    CoreArray *out) const
{
    (void)file, (void)headers, (void)withFile, (void)out;
}
