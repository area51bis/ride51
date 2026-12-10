#include "ide/lang/IDEZ51Analysis.h"

#include "core/alloc.h"
#include "core/checksum.h"
#include "core/path.h"
#include "core/str.h"
#include "ide/lang/IDEHeaders.h"
#include "plat/fs.h"
#include "ui/text/UINameMatch.h"
#include "z51/z51.h"
#include "z51/z51_runner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The compiler reads the document's text for its file, the rest from disk. */
struct Z51Reading {
    const char *path;
    const char *text;
    size_t      length;
};

/* The document as the compiler reads it: its lines as one text, under its path. */
struct Z51Document : public Z51Reading {
    CoreStrBuf buffer;

    Z51Document(const CoreStr *lines, int count, const char *file)
    {
        core_strbuf_init(&buffer);
        for (int i = 0; i < count; i++) {
            core_strbuf_append_str(&buffer, lines[i]);
            core_strbuf_append_char(&buffer, '\n');
        }
        path = file != NULL && file[0] ? file : "untitled.z51";
        text = buffer.data != NULL ? buffer.data : "";
        length = buffer.len;
    }
    ~Z51Document() { core_strbuf_fini(&buffer); }

private:
    Z51Document(const Z51Document &);
    Z51Document &operator=(const Z51Document &);
};

static char *readSource(void *user, const char *path, size_t *length)
{
    const Z51Reading *r = (const Z51Reading *)user;
    char             *data = NULL;
    if (strcmp(path, r->path) == 0) {
        data = (char *)core_alloc(r->length + 1);
        memcpy(data, r->text, r->length);
        data[r->length] = 0;
        *length = r->length;
        return data;
    }
    return plat_file_read_all(path, &data, length, NULL) == CORE_STATUS_OK ? data : NULL;
}

/* How the build compiles the document: the folders where its imports are and the compiler's
 * options its builds give (the defines, the mode, org, the machine: z51_options_parse reads the
 * build's arguments, the rest are the build's own); the outputs of its files through external
 * commands, run as the build runs them (D-102), into the same cache: each runs again only when
 * its input or program changed, and one that fails is the problem. */
struct Z51Build {
    UIStringList      dirs;
    UIStringList      arguments;
    Z51Options        options;
    Z51CommandRunner *runner;

    Z51Build(const char *path, const IDEHeaders *headers) : runner(NULL)
    {
        CoreArray words;
        char      err[160];
        z51_options_init(&options);
        if (headers == NULL) {
            return;
        }
        UIString dir, tools;
        headers->buildDir(path, &dir);
        if (!dir.empty()) {
            CoreStrBuf cache;
            core_strbuf_init(&cache);
            core_strbuf_append_cstr(&cache, dir.cStr());
            core_path_append(&cache, CORE_STR_LIT(".ride51/commands"));
            /* the build's tools/: its commands' programs are in the cache's keys */
            headers->commandTools(path, &tools);
            runner = z51_runner_create(dir.cStr(), tools.empty() ? NULL : tools.cStr(),
                                       core_strbuf_cstr(&cache), false);
            core_strbuf_fini(&cache);
        }
        headers->includeDirs(path, &dirs);
        headers->compileArguments(path, &arguments);
        core_array_init(&words, sizeof(const char *));
        for (int i = 0; i < arguments.count(); i++) {
            const char *w = arguments.at(i).cStr();
            core_array_append(&words, &w);
        }
        for (int i = 1; i < arguments.count();) { /* after the program */
            int took = z51_options_parse(&options, arguments.count(),
                                         CORE_ARRAY_DATA(&words, const char *), i, err,
                                         sizeof(err));
            i += took > 0 ? took : 1;
        }
        core_array_fini(&words);
    }

    /* A compiler reading through `reading`, as the build would compile the document. */
    ~Z51Build() { z51_runner_destroy(runner); }

    Z51 *compiler(Z51Reading *reading) const
    {
        Z51 *r = z51_create(readSource, reading);
        if (runner != NULL) {
            z51_set_runner(r, z51_runner_run, runner);
        }
        z51_options_apply(r, &options);
        z51_allow_module(r);   /* a module opened alone (screen.z51): no main, its T-states */
        for (int i = 0; i < dirs.count(); i++) {
            z51_add_path(r, dirs.at(i).cStr());
        }
        return r;
    }

private:
    Z51Build(const Z51Build &);
    Z51Build &operator=(const Z51Build &);
};

/* Where a name of file f is declared to the editor: its own place, or, in a command's output
 * (no file on disk), the #include whose commands made it (that of an output's output too). */
static int declaredIn(const Z51 *r, int f, int *line, int *col)
{
    int file, l, c;
    while (z51_file_made_at(r, f, &file, &l, &c) && file >= 0 && file != f) {
        f = file, *line = l, *col = c;
    }
    return f;
}

/* What each kind of name is to the editor, and how its declaration reads. */
static const struct {
    UITokenKind kind;
    const char *introducer;   /* the declaration's first word, or NULL */
} KINDS[] = {
    /* Z51_SYMBOL_FN */      { UI_TOKEN_FUNCTION, "fn" },
    /* Z51_SYMBOL_VAR */     { UI_TOKEN_GLOBAL, "var" },
    /* Z51_SYMBOL_CONST */   { UI_TOKEN_CONSTANT, "const" },
    /* Z51_SYMBOL_STRUCT */  { UI_TOKEN_TYPE, "struct" },
    /* Z51_SYMBOL_ENUM */    { UI_TOKEN_TYPE, "enum" },
    /* Z51_SYMBOL_BITS */    { UI_TOKEN_TYPE, "bits" },
    /* Z51_SYMBOL_TYPE */    { UI_TOKEN_TYPE, "type" },
    /* Z51_SYMBOL_FIELD */   { UI_TOKEN_FIELD, NULL },
    /* Z51_SYMBOL_ENUMVAL */ { UI_TOKEN_CONSTANT, NULL },
    /* Z51_SYMBOL_PARAM */   { UI_TOKEN_PARAMETER, NULL },
    /* Z51_SYMBOL_LOCAL */   { UI_TOKEN_LOCAL, "var" },
};

/* The named type a type's text is of: "*Ship" and "Ship[4]" are of Ship; "" for a basic type
 * or a pointer to a function. */
static CoreStr namedType(const char *type)
{
    const char *p = type;
    size_t      n = 0;
    while (*p == '*' || *p == '(') {
        p++;
    }
    while (p[n] && (p[n] == '_' || (p[n] >= 'a' && p[n] <= 'z') || (p[n] >= 'A' && p[n] <= 'Z') ||
                    (p[n] >= '0' && p[n] <= '9'))) {
        n++;
    }
    static const char *const BASIC[] = { "bool", "byte", "fix", "fn", "sbyte", "sfix", "sword",
                                         "word" };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(BASIC); i++) {
        if (strlen(BASIC[i]) == n && strncmp(p, BASIC[i], n) == 0) {
            n = 0;
        }
    }
    return core_str_make(p, n);
}

/* ---- The T-states margin ---------------------------------------------------------- */

/* What a line's text was, to see it changed. */
static uint64_t lineSource(CoreStr text)
{
    return core_crc64(0, text.ptr, text.len);
}

struct Cost {
    int      lo, hi; /* lo < 0: no code */
    uint64_t source; /* the line's text when made (lineSource) */
};

IDEZ51Analysis::Costs::Costs() : _chars(0), _family(Z51_SPECTRUM)
{
    core_array_init(&_lines, sizeof(Cost));
}

IDEZ51Analysis::Costs::~Costs()
{
    core_array_fini(&_lines);
}

void IDEZ51Analysis::Costs::clear()
{
    core_array_clear(&_lines);
    _chars = 0;
}

void IDEZ51Analysis::Costs::set(int line, CoreStr text, int lo, int hi)
{
    char tstates[32];
    while ((int)_lines.count <= line) {
        Cost none = { -1, -1, 0 };
        core_array_append(&_lines, &none);
    }
    Cost *c = CORE_ARRAY_AT(&_lines, Cost, (size_t)line);
    c->lo = lo, c->hi = hi, c->source = lineSource(text);
    if (lineNote(line, tstates, sizeof(tstates)) && (int)strlen(tstates) > _chars) {
        _chars = (int)strlen(tstates);
    }
}

void IDEZ51Analysis::Costs::dropChanged(const CoreStr *lines, int count)
{
    for (size_t i = 0; i < _lines.count; i++) {
        Cost *c = CORE_ARRAY_AT(&_lines, Cost, i);
        if (c->lo >= 0 && ((int)i >= count || lineSource(lines[i]) != c->source)) {
            c->lo = c->hi = -1;
        }
    }
}

bool IDEZ51Analysis::Costs::lineNote(int line, char *out, size_t size) const
{
    if (line < 0 || (size_t)line >= _lines.count) {
        return false;
    }
    const Cost *c = CORE_ARRAY_AT(&_lines, Cost, (size_t)line);
    if (c->lo < 0) {
        return false;
    }
    if (c->lo == c->hi) {
        snprintf(out, size, "%d", c->lo);
    } else {
        snprintf(out, size, "%d/%d", c->lo, c->hi);
    }
    return true;
}

/* What the margin's number of a line means (its tooltip), a line each: the number, what it
 * is, the jumps' two, the machine's clock and what it leaves out. */
bool IDEZ51Analysis::Costs::noteTip(int line, UIString *out) const
{
    static const char *const CLOCKS[] = {
        /* by Z51Family */
        "The Z80's clock cycles: 3.5 million a second.\n"
        "Without the waits of contended memory.",
        "The Z80's clock cycles: 4 million a second.\n"
        "Without the Gate Array's waits, which round each\n"
        "instruction up to a whole microsecond (4 T-states).",
        "The Z80's clock cycles: 3.58 million a second.\n"
        "Without the wait the MSX adds to each opcode fetch\n"
        "(1 T-state, 2 for prefixed instructions).",
    };
    char        text[400];
    const char *clock = CLOCKS[_family];
    if (line < 0 || (size_t)line >= _lines.count) {
        return false;
    }
    const Cost *c = CORE_ARRAY_AT(&_lines, Cost, (size_t)line);
    if (c->lo < 0) {
        return false;
    }
    if (c->lo == c->hi) {
        snprintf(text, sizeof(text),
                 "%d T-states\n"
                 "The time this line's code takes each time it runs.\n%s",
                 c->lo, clock);
    } else {
        snprintf(text, sizeof(text),
                 "%d/%d T-states\n"
                 "The time this line's code takes each time it runs:\n"
                 "%d when its jumps are not taken, %d when they are.\n%s",
                 c->lo, c->hi, c->lo, c->hi, clock);
    }
    out->set(text);
    return true;
}

const IDEIncludeSyntax *IDEZ51Analysis::includeSyntax() const
{
    static const char *const WORDS[] = { "import", "include", NULL };
    static const IDEIncludeSyntax SYNTAX = { WORDS, ".z51" };
    return &SYNTAX;
}

/* ---- Problems ------------------------------------------------------------------- */

struct ProblemEntry {
    int               line, begin, end;
    UIProblemSeverity severity;
    bool              compiled;   /* only compiling found it (annotate) */
    uint64_t          source;     /* its line's text then (lineSource) */
    char text[sizeof(((Z51Message *)0)->text)];
};

static int byPlace(const void *a, const void *b)
{
    const ProblemEntry *x = (const ProblemEntry *)a, *y = (const ProblemEntry *)b;
    return x->line != y->line ? (x->line < y->line ? -1 : 1)
                              : (x->begin != y->begin ? (x->begin < y->begin ? -1 : 1) : 0);
}

IDEZ51Analysis::Problems::Problems()
{
    core_array_init(&_entries, sizeof(ProblemEntry));
}

IDEZ51Analysis::Problems::~Problems()
{
    core_array_fini(&_entries);
}

void IDEZ51Analysis::Problems::clear(bool compiled)
{
    size_t kept = 0;
    for (size_t i = 0; i < _entries.count; i++) {
        const ProblemEntry *e = CORE_ARRAY_AT(&_entries, ProblemEntry, i);
        if (e->compiled != compiled) {
            *CORE_ARRAY_AT(&_entries, ProblemEntry, kept++) = *e;
        }
    }
    _entries.count = kept;
}

void IDEZ51Analysis::Problems::add(int line, CoreStr source, int begin, int end,
                                   UIProblemSeverity severity, const char *text, bool compiled)
{
    ProblemEntry e;
    e.line = line, e.begin = begin, e.end = end, e.severity = severity, e.compiled = compiled;
    e.source = lineSource(source);
    snprintf(e.text, sizeof(e.text), "%s", text);
    core_array_append(&_entries, &e);
}

void IDEZ51Analysis::Problems::dropChanged(const CoreStr *lines, int count)
{
    size_t kept = 0;
    for (size_t i = 0; i < _entries.count; i++) {
        const ProblemEntry *e = CORE_ARRAY_AT(&_entries, ProblemEntry, i);
        if (!e->compiled || (e->line < count && lineSource(lines[e->line]) == e->source)) {
            *CORE_ARRAY_AT(&_entries, ProblemEntry, kept++) = *e;
        }
    }
    _entries.count = kept;
}

bool IDEZ51Analysis::Problems::has(int line, const char *text) const
{
    for (size_t i = 0; i < _entries.count; i++) {
        const ProblemEntry *e = CORE_ARRAY_AT(&_entries, ProblemEntry, i);
        if (e->line == line && strcmp(e->text, text) == 0) {
            return true;
        }
    }
    return false;
}

void IDEZ51Analysis::Problems::sort()
{
    qsort(CORE_ARRAY_DATA(&_entries, ProblemEntry), _entries.count, sizeof(ProblemEntry), byPlace);
}

/* The first entry at `line` or after it. */
int IDEZ51Analysis::Problems::first(int line) const
{
    int lo = 0, hi = (int)_entries.count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (CORE_ARRAY_AT(&_entries, ProblemEntry, (size_t)mid)->line < line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

int IDEZ51Analysis::Problems::problemCount(int line) const
{
    int i = first(line), n = 0;
    while ((size_t)(i + n) < _entries.count &&
           CORE_ARRAY_AT(&_entries, ProblemEntry, (size_t)(i + n))->line == line) {
        n++;
    }
    return n;
}

UICodeEditor::Problem IDEZ51Analysis::Problems::problem(int line, int i) const
{
    const ProblemEntry   *e = CORE_ARRAY_AT(&_entries, ProblemEntry, (size_t)(first(line) + i));
    UICodeEditor::Problem p;
    p.begin = e->begin, p.end = e->end, p.severity = e->severity, p.text = e->text;
    return p;
}

/* What a message at 1-based `col` of `line` is about: the name there, or the character; the
 * line's text without its blanks when it has no column. */
static void messageSpan(CoreStr line, int col, int *begin, int *end)
{
    int len = (int)line.len, a, b;
    if (col <= 0) {
        for (a = 0; a < len && (line.ptr[a] == ' ' || line.ptr[a] == '\t'); a++) {
        }
        for (b = len; b > a && (line.ptr[b - 1] == ' ' || line.ptr[b - 1] == '\t'); b--) {
        }
    } else {
        a = CORE_MIN(col - 1, len);
        b = a + 1;
        if (a < len && UINameMatch::isNameByte(line.ptr[a])) {
            for (b = a; b < len && UINameMatch::isNameByte(line.ptr[b]); b++) {
            }
        }
    }
    *begin = a;
    *end = CORE_MAX(b, a + 1);
}

/* ---- The analysis ---------------------------------------------------------------- */

/* The messages of `r` in the document `path`: those of reading and checking it, or (`compiled`)
 * those only compiling it adds (code generation's, what an imm parameter costs). */
void IDEZ51Analysis::addProblems(const Z51 *r, const CoreStr *lines, int count, const char *path,
                                 bool compiled)
{
    for (size_t i = 0; i < z51_message_count(r); i++) {
        const Z51Message *m = z51_message_at(r, i);
        int               begin, end;
        if (strcmp(m->file, path) == 0 && m->line >= 1 && m->line <= count &&
            !(compiled && _problems.has(m->line - 1, m->text))) {
            messageSpan(lines[m->line - 1], m->col, &begin, &end);
            _problems.add(m->line - 1, lines[m->line - 1], begin, end,
                          m->info      ? UI_PROBLEM_INFO
                          : m->warning ? UI_PROBLEM_WARNING
                                       : UI_PROBLEM_ERROR,
                          m->text, compiled);
        }
    }
    _problems.sort();
}

IDEZ51Analysis::IDEZ51Analysis(const IDESpecLexer &lexer) : _lexer(lexer)
{
    core_array_init(&_imported, sizeof(IDEFileIndex *));
    core_array_init(&_functions, sizeof(Function));
    core_array_init(&_inactive, sizeof(bool));
}

IDEZ51Analysis::~IDEZ51Analysis()
{
    clear();
    core_array_fini(&_imported);
    core_array_fini(&_functions);
    core_array_fini(&_inactive);
}

void IDEZ51Analysis::clear()
{
    for (size_t i = 0; i < _imported.count; i++) {
        delete *CORE_ARRAY_AT(&_imported, IDEFileIndex *, i);
    }
    core_array_clear(&_imported);
    core_array_clear(&_functions);
    core_array_clear(&_inactive);
    _index.clear();
    _problems.clear(false);
}

void IDEZ51Analysis::analyze(const CoreStr *lines, int count, const char *file,
                             IDEHeaders *headers)
{
    Z51Document  doc(lines, count, file);
    const char  *path = doc.path;
    Z51Build     build(path, headers);
    clear();
    _index.setPath(file);
    Z51 *r = build.compiler(&doc);
    z51_analyze_file(r, path);

    /* the problems: what reading and checking it found (annotate adds what compiling finds) */
    addProblems(r, lines, count, path, false);
    _problems.dropChanged(lines, count);   /* compiling's, on lines edited since */
    _costs.dropChanged(lines, count);

    /* each file's index: the document's own (the file analysed), one per module */
    size_t       nfiles = z51_file_count(r);
    IDEFileIndex **of = (IDEFileIndex **)core_alloc_zero(sizeof(IDEFileIndex *) *
                                                         (nfiles ? nfiles : 1));
    for (size_t f = 0; f < nfiles; f++) {
        if (strcmp(z51_file_name(r, (int)f), path) == 0) {
            of[f] = &_index;
            core_array_resize(&_inactive, (size_t)count);
            for (int i = 0; i < count; i++) {
                *CORE_ARRAY_AT(&_inactive, bool, (size_t)i) = z51_line_inactive(r, (int)f, i + 1);
            }
        } else {   /* (a command's output: the file of its #include, kept apart) */
            int line = 0, col = 0;
            of[f] = new IDEFileIndex;
            of[f]->setPath(z51_file_name(r, declaredIn(r, (int)f, &line, &col)));
            core_array_append(&_imported, &of[f]);
        }
    }
    size_t n = z51_symbol_count(r);
    int   *defOf = (int *)core_alloc(sizeof(int) * (n ? n : 1));
    for (size_t i = 0; i < n; i++) {
        const Z51Symbol *s = z51_symbol_at(r, i);
        defOf[i] = -1;
        if (s->file < 0 || (size_t)s->file >= nfiles || s->kind < 0 ||
            s->kind >= (int)CORE_ARRAY_COUNT(KINDS)) {
            continue;
        }
        IDEFileIndex &x = *of[s->file];
        IDEDefinition d;
        char          sig[400];
        memset(&d, 0, sizeof(d));
        d.name = x.keep(core_str_from_cstr(s->name));
        d.nameLength = (uint32_t)strlen(s->name);
        d.kind = KINDS[s->kind].kind;
        int line = s->line, col = s->col;
        declaredIn(r, s->file, &line, &col);
        d.line = line - 1;
        d.column = col > 0 ? col - 1 : 0;
        d.detail = x.keep(core_str_from_cstr(s->type));
        if (s->kind == Z51_SYMBOL_FN) { /* as the index has them: "(x: byte, y: byte)" */
            char params[sizeof s->params + 2];
            snprintf(params, sizeof params, "(%s)", s->params);
            d.params = x.keep(core_str_from_cstr(params));
        } else {
            d.params = "";
        }
        d.typeName = x.keep(namedType(s->type));
        d.doc = s->doc[0] ? x.keep(core_str_from_cstr(s->doc)) : "";
        d.scope = "";
        d.bases = "";
        d.parent = -1;
        d.function = -1;
        d.from = s->from > 0 ? s->from - 1 : d.line;
        d.to = s->to > 0 ? s->to - 1 : d.line;
        d.body = s->kind == Z51_SYMBOL_FN || KINDS[s->kind].kind == UI_TOKEN_TYPE;
        if (s->parent >= 0 && (size_t)s->parent < i && defOf[s->parent] >= 0) {
            if (s->kind == Z51_SYMBOL_PARAM || s->kind == Z51_SYMBOL_LOCAL) {
                d.function = defOf[s->parent];
            } else {
                d.parent = defOf[s->parent];
            }
        }
        if (s->kind == Z51_SYMBOL_FN) {
            snprintf(sig, sizeof(sig), "fn %s(%s)%s%s", s->name, s->params, s->type[0] ? ": " : "",
                     s->type);
        } else if (s->kind == Z51_SYMBOL_CONST && !strchr(s->type, ' ') &&
                   (s->type[0] == '-' || (s->type[0] >= '0' && s->type[0] <= '9'))) {
            snprintf(sig, sizeof(sig), "const %s = %s", s->name, s->type); /* untyped: its value */
        } else if (KINDS[s->kind].kind == UI_TOKEN_TYPE) {
            snprintf(sig, sizeof(sig), "%s %s", KINDS[s->kind].introducer, s->name);
        } else {
            snprintf(sig, sizeof(sig), "%s%s%s: %s", KINDS[s->kind].introducer
                                                         ? KINDS[s->kind].introducer
                                                         : "",
                     KINDS[s->kind].introducer ? " " : "", s->name, s->type);
        }
        d.signature = x.keep(core_str_from_cstr(sig));
        defOf[i] = x.add(d);
        if (s->kind == Z51_SYMBOL_FN && &x == &_index) {
            Function fn = { defOf[i], d.from, d.to };
            core_array_append(&_functions, &fn);
        }
    }
    _index.seal();
    for (size_t i = 0; i < _imported.count; i++) {
        (*CORE_ARRAY_AT(&_imported, IDEFileIndex *, i))->seal();
    }
    core_free(defOf);
    core_free(of);
    z51_destroy(r);
}

/* The T-states margin: the program compiled, the document's lines noted. */
void IDEZ51Analysis::annotate(const CoreStr *lines, int count, const char *file,
                              IDEHeaders *headers)
{
    Z51Document doc(lines, count, file);
    const char *path = doc.path;
    Z51Build    build(path, headers);
    Z51        *r = build.compiler(&doc);
    _costs.clear();
    _costs.setFamily(z51_machine_profile(r)->family);
    _problems.clear(true);
    if (z51_compile_file(r, path)) {
        addProblems(r, lines, count, path, true);
        const Z51LineCost *costs;
        size_t             nc = z51_line_costs(r, &costs);
        int                own = -1;
        for (size_t f = 0; f < z51_file_count(r); f++) {
            if (strcmp(z51_file_name(r, (int)f), path) == 0) {
                own = (int)f;
            }
        }
        for (size_t i = 0; i < nc; i++) {
            if (costs[i].file == own && costs[i].line >= 1 && costs[i].line <= count) {
                _costs.set(costs[i].line - 1, lines[costs[i].line - 1], costs[i].lo,
                           costs[i].hi);
            }
        }
    }
    z51_destroy(r);
}

int IDEZ51Analysis::functionAt(int line) const
{
    for (size_t i = 0; i < _functions.count; i++) {
        const Function *f = CORE_ARRAY_AT(&_functions, Function, i);
        if (line >= f->from && line <= f->to) {
            return (int)i;
        }
    }
    return -1;
}

int IDEZ51Analysis::functionDef(int function) const
{
    return CORE_ARRAY_AT(&_functions, Function, (size_t)function)->def;
}

void IDEZ51Analysis::localsAt(int line, CoreArray *out) const
{
    for (int i = _index.count() - 1; i >= 0; i--) { /* the nearest declaration first */
        const IDEDefinition &d = _index.at(i);
        if ((d.kind == UI_TOKEN_PARAMETER || d.kind == UI_TOKEN_LOCAL) && line >= d.from &&
            line <= d.to) {
            core_array_append(out, &i);
        }
    }
}

bool IDEZ51Analysis::inactiveLine(int line) const
{
    return line >= 0 && (size_t)line < _inactive.count &&
           *CORE_ARRAY_AT(&_inactive, bool, (size_t)line);
}

UITokenKind IDEZ51Analysis::nameKind(int line, CoreStr name, UITokenKind guess) const
{
    int first, n = _index.named(name, &first);
    UITokenKind kind = UI_TOKEN_TEXT;
    for (int k = 0; k < n; k++) {
        const IDEDefinition &d = _index.at(_index.byName(first + k));
        if (d.kind == UI_TOKEN_PARAMETER || d.kind == UI_TOKEN_LOCAL) {
            if (line >= d.from && line <= d.to) {
                return d.kind; /* in scope here: it hides the rest */
            }
        } else if (kind == UI_TOKEN_TEXT) {
            kind = d.kind;
        }
    }
    for (int i = 0; kind == UI_TOKEN_TEXT && i < includedCount(); i++) {
        const IDEFileIndex &x = included(i);
        int                 m = x.named(name, &first);
        for (int k = 0; k < m && kind == UI_TOKEN_TEXT; k++) {
            const IDEDefinition &d = x.at(x.byName(first + k));
            if (!d.isLocal()) {
                kind = d.kind;
            }
        }
    }
    return kind != UI_TOKEN_TEXT ? kind : guess;
}
