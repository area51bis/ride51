#include "ide/lang/IDEZ51Analysis.h"

#include "core/alloc.h"
#include "core/checksum.h"
#include "core/path.h"
#include "core/str.h"
#include "ide/lang/IDEDocImage.h"
#include "ide/lang/IDEHeaders.h"
#include "plat/fs.h"
#include "ui/text/UINameMatch.h"
#include "z51/z51.h"
#include "z51/z51_runner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The compiler reads the document's text for its file, the files the build writes (`made`,
 * IDEBuildContext::madeFiles: the resources' module) as it will write them, the rest from
 * disk. */
struct Z51Reading {
    const char         *path;
    const char         *text;
    size_t              length;
    const UIStringList *madePaths, *madeTexts;   /* NULL: none */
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
        madePaths = madeTexts = NULL;
    }
    ~Z51Document() { core_strbuf_fini(&buffer); }

private:
    Z51Document(const Z51Document &);
    Z51Document &operator=(const Z51Document &);
};

static char *copyOf(const char *text, size_t n, size_t *length)
{
    char *data = (char *)core_alloc(n + 1);
    memcpy(data, text, n);
    data[n] = 0;
    *length = n;
    return data;
}

static char *readSource(void *user, const char *path, size_t *length)
{
    const Z51Reading *r = (const Z51Reading *)user;
    char             *data = NULL;
    if (strcmp(path, r->path) == 0) {
        return copyOf(r->text, r->length, length);
    }
    for (int i = 0; r->madePaths != NULL && i < r->madePaths->count(); i++) {
        if (r->madePaths->at(i).equals(path)) {
            const UIString &text = r->madeTexts->at(i);
            return copyOf(text.cStr(), text.length(), length);
        }
    }
    return plat_file_read_all(path, &data, length, NULL) == CORE_STATUS_OK ? data : NULL;
}

/* How the build compiles the document: the folders where its imports are and the compiler's
 * options its builds give (the defines, the mode, org, the machine: z51_options_parse reads the
 * build's arguments, the rest are the build's own); the outputs of its files through external
 * commands, run as the build runs them (D-102), into the same cache: each runs again only when
 * its input or program changed, and one that fails is the problem. In a project not trusted
 * (D-114) they only come from the cache: one not there is the problem. */
struct Z51Build {
    UIString          project;   /* where the build runs (headers' buildDir); empty: none */
    UIStringList      dirs;
    UIStringList      arguments;
    UIStringList      madePaths, madeTexts;   /* the files the build writes */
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
        UIString &dir = project;
        UIString  tools;
        headers->buildDir(path, &dir);
        if (!dir.empty()) {
            CoreStrBuf cache;
            core_strbuf_init(&cache);
            core_strbuf_append_cstr(&cache, dir.cStr());
            core_path_append(&cache, CORE_STR_LIT(".ride51/commands"));
            /* the build's tools/: its commands' programs are in the cache's keys */
            headers->commandTools(path, &tools);
            runner = z51_runner_create(dir.cStr(), tools.empty() ? NULL : tools.cStr(),
                                       core_strbuf_cstr(&cache), headers->commandsRefused(path));
            core_strbuf_fini(&cache);
        }
        headers->includeDirs(path, &dirs);
        headers->compileArguments(path, &arguments);
        headers->madeFiles(path, &madePaths, &madeTexts);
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
        reading->madePaths = &madePaths;
        reading->madeTexts = &madeTexts;
        Z51 *r = z51_create(readSource, reading);
        if (runner != NULL) {
            z51_set_runner(r, z51_runner_run, runner);
        }
        z51_options_apply(r, &options);
        z51_allow_module(r);   /* a module opened alone (screen.z51): no main, its T-states */
        for (int i = 0; i < dirs.count(); i++) {   /* (the project's: -I, in the options) */
            z51_add_library(r, dirs.at(i).cStr());
        }
        return r;
    }

private:
    Z51Build(const Z51Build &);
    Z51Build &operator=(const Z51Build &);
};

/* Where *line, *col (1-based) of file f shows to the editor of the document (file doc): when
 * the document's #include put f in (itself or through others), at that #include, *inner the
 * line in the text it opens there (from 1); else a command's output at its #include, on disk
 * (z51_file_on_disk); else as it is (*inner 0 for both). Returns the file. */
static int shownIn(const Z51 *r, int f, int doc, int *line, int *col, int *inner)
{
    const Z51Insert *by;
    int              g = f, l = *line, c = *col, in = 0;
    *inner = 0;
    while (g != doc && (by = z51_inserted_by(r, g)) != NULL && !by->embed) {
        in = l, l = by->line, c = by->col, g = by->file;
    }
    if (g == doc && f != doc) {
        *line = l, *col = c, *inner = in;
        return doc;
    }
    return z51_file_on_disk(r, f, line, col);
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

/* The machine's clock in the margin's tooltip, by Z51Family */
static const char *const CLOCKS[] = {
    "The Z80's clock cycles: 3.5 million a second.\n"
    "Without the waits of contended memory.",
    "The Z80's clock cycles: 4 million a second.\n"
    "Without the Gate Array's waits, which round each\n"
    "instruction up to a whole microsecond (4 T-states).",
    "The Z80's clock cycles: 3.58 million a second.\n"
    "Without the wait MSX adds to each opcode fetch\n"
    "(1 T-state, 2 for prefixed instructions).",
    "The Z80's clock cycles: 3.58 million a second\n"
    "(3.55 million on a European Master System).",
    "The Z80's clock cycles: 3.58 million a second.",
    "The Z80's clock cycles: 3.58 million a second\n"
    "(3.55 million on a PAL SC-3000).",
    "The Z80's clock cycles: 3.58 million a second.",
    "The 6502's clock cycles: 1.79 million a second\n"
    "(1.66 million on a PAL NES). Without the cycle\n"
    "a page crossed or a branch taken adds.",
    "The 6510's clock cycles: 0.99 million a second\n"
    "(1.02 million on an NTSC C64). Without the cycle\n"
    "a page crossed or a branch taken adds, and those\n"
    "the VIC-II takes (badlines, sprites).",
    "The 65816's cycles: 6, 8 or 12 master cycles\n"
    "each (21.48 million a second): 8 in the work\n"
    "RAM and the ROM, 6 internal and in most\n"
    "registers. Without DMA and the refresh.",
    "The Z80's clock cycles: 3.25 million a second.\n"
    "In SLOW mode the display takes about three\n"
    "quarters of them.",
    "The 6502C's clock cycles: 1.79 million a second\n"
    "(1.77 million on a PAL Atari). Without the cycle\n"
    "a page crossed or a branch taken adds, and those\n"
    "ANTIC takes (the screen's bytes, the refresh).",
    "The SM83's machine cycles: 1.05 million a second\n"
    "(4 of its 4.19 MHz clock each; twice as many on\n"
    "a Game Boy Color in double speed).",
};
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(CLOCKS) == Z51_FAMILY_COUNT, clocks_by_family);

/* What the margin's number of a line means (its tooltip), a line each: the number, what it
 * is, the jumps' two, the machine's clock and what it leaves out. */
bool IDEZ51Analysis::Costs::noteTip(int line, UIString *out) const
{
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

/* ---- Inline expansions (D-121) ---------------------------------------------------------- */

struct InsertEntry {
    int     line;
    CoreStr lineText, text;   /* core_alloc'd copies */
    bool    source;
};

struct InsertProblem {
    int               line, index, begin, end;
    UIProblemSeverity severity;
    bool              compiled;
    char              text[sizeof(((Z51Message *)0)->text)];
};

static CoreStr copyOf(CoreStr s)
{
    char *p = (char *)core_alloc(s.len + 1);
    memcpy(p, s.ptr, s.len);
    p[s.len] = '\0';
    return core_str_make(p, s.len);
}

IDEZ51Analysis::Inserts::Inserts()
{
    core_array_init(&_entries, sizeof(InsertEntry));
    core_array_init(&_problems, sizeof(InsertProblem));
}

IDEZ51Analysis::Inserts::~Inserts()
{
    clear();
    core_array_fini(&_entries);
    core_array_fini(&_problems);
}

void IDEZ51Analysis::Inserts::clear()
{
    for (size_t i = 0; i < _entries.count; i++) {
        InsertEntry *e = CORE_ARRAY_AT(&_entries, InsertEntry, i);
        core_free((void *)e->lineText.ptr);
        core_free((void *)e->text.ptr);
    }
    core_array_clear(&_entries);
    clearProblems(false);
}

void IDEZ51Analysis::Inserts::clearProblems(bool compiled)
{
    size_t i = 0;
    while (i < _problems.count) {
        if (CORE_ARRAY_AT(&_problems, InsertProblem, i)->compiled == compiled) {
            core_array_remove(&_problems, i);
        } else {
            i++;
        }
    }
}

int IDEZ51Analysis::Inserts::find(int line) const
{
    size_t lo = 0, hi = _entries.count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (CORE_ARRAY_AT(&_entries, InsertEntry, mid)->line < line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < _entries.count && CORE_ARRAY_AT(&_entries, InsertEntry, lo)->line == line
               ? (int)lo
               : -1;
}

int IDEZ51Analysis::Inserts::insertProblemCount(int line, int index) const
{
    int n = 0;
    for (size_t i = 0; i < _problems.count; i++) {
        const InsertProblem *p = CORE_ARRAY_AT(&_problems, InsertProblem, i);
        n += p->line == line && p->index == index;
    }
    return n;
}

UICodeEditor::Problem IDEZ51Analysis::Inserts::insertProblem(int line, int index, int i) const
{
    UICodeEditor::Problem out;
    memset(&out, 0, sizeof(out));
    for (size_t k = 0; k < _problems.count; k++) {
        const InsertProblem *p = CORE_ARRAY_AT(&_problems, InsertProblem, k);
        if (p->line == line && p->index == index && i-- == 0) {
            out.begin = p->begin, out.end = p->end, out.severity = p->severity;
            out.text = p->text;
            break;
        }
    }
    return out;
}

void IDEZ51Analysis::Inserts::add(int line, CoreStr lineText, CoreStr text, bool source)
{
    InsertEntry e;
    size_t      i = _entries.count;
    e.line = line;
    e.lineText = copyOf(lineText);
    e.text = copyOf(text);
    e.source = source;
    while (i > 0 && CORE_ARRAY_AT(&_entries, InsertEntry, i - 1)->line > line) {
        i--;   /* embeds are found after the #includes of their lines */
    }
    core_array_insert(&_entries, i, &e);
}

bool IDEZ51Analysis::Inserts::lineInsert(int line, CoreStr lineText, CoreStr *text,
                                         bool *source) const
{
    int i = find(line);
    if (i < 0) {
        return false;
    }
    const InsertEntry *e = CORE_ARRAY_AT(&_entries, InsertEntry, (size_t)i);
    if (!core_str_eq(e->lineText, lineText)) {
        return false;
    }
    *text = e->text;
    *source = e->source;
    return true;
}

/* Whether an embed's bytes are text: no control bytes but tabs and line breaks. */
static bool isText(CoreStr s)
{
    for (size_t i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7F) {
            return false;
        }
    }
    return true;
}

/* Symbol s's documentation, its images' paths made whole (D-123): looked for as a command's
 * input is (beside its file, in the include folders, then in the project's folder `project`);
 * a command's output's in its input (a folder, or a file's own folder; `\image` alone the
 * input). */
static const char *docOf(const Z51 *r, const Z51Symbol *s, const UIString &project,
                         IDEFileIndex &x)
{
    CoreStr      doc = core_str_from_cstr(s->doc);
    const char  *input = z51_file_input(r, s->file);
    CoreStrBuf   own, out;
    CoreArray    dirs;
    PlatFileInfo info;
    const char  *kept;
    if (!strstr(s->doc, "\\image")) {
        return s->doc[0] ? x.keep(doc) : "";
    }
    core_strbuf_init(&own);
    core_strbuf_init(&out);
    core_array_init(&dirs, sizeof(const char *));
    if (input && plat_file_info(input, &info, NULL) == CORE_STATUS_OK && info.is_dir) {
        core_strbuf_append_cstr(&own, input);
    } else {
        core_strbuf_append_str(&own,
                               core_path_parent(core_str_from_cstr(
                                   input ? input : z51_file_name(r, s->file))));
    }
    const char *first = core_strbuf_cstr(&own);
    core_array_append(&dirs, &first);
    for (int i = 0; !input && i < z51_path_count(r); i++) {
        const char *dir = z51_path_at(r, i);
        core_array_append(&dirs, &dir);
    }
    const char *root = project.cStr();
    if (!input && !project.empty()) {
        core_array_append(&dirs, &root);
    }
    ideDocResolveImages(doc, input, CORE_ARRAY_DATA(&dirs, const char *), (int)dirs.count,
                        &out);
    kept = x.keep(core_strbuf_view(&out));
    core_array_fini(&dirs);
    core_strbuf_fini(&own);
    core_strbuf_fini(&out);
    return kept;
}

/* The #include and embed of file `doc` (the document, `count` lines `lines`). */
void IDEZ51Analysis::findInserts(const Z51 *r, int doc, const CoreStr *lines, int count)
{
    for (size_t i = 0; i < z51_insert_count(r); i++) {
        const Z51Insert *in = z51_insert_at(r, i);
        size_t           length;
        const char      *text = z51_file_text(r, in->inserted, &length);
        CoreStr          s = core_str_make(text, length);
        if (in->file == doc && in->line >= 1 && in->line <= count && (!in->embed || isText(s))) {
            _inserts.add(in->line - 1, lines[in->line - 1], s, !in->embed);
        }
    }
}

/* The file of `r` named `path` (the document), or -1. */
static int fileOf(const Z51 *r, const char *path)
{
    for (size_t f = 0; f < z51_file_count(r); f++) {
        if (strcmp(z51_file_name(r, (int)f), path) == 0) {
            return (int)f;
        }
    }
    return -1;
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

/* Line `line` (1-based) of `text`; empty past its end. */
static CoreStr lineOfText(CoreStr text, int line)
{
    size_t at = 0;
    for (; line > 1 && at < text.len; line--) {
        const char *nl = (const char *)memchr(text.ptr + at, '\n', text.len - at);
        at = nl ? (size_t)(nl - text.ptr) + 1 : text.len;
    }
    const char *nl = (const char *)memchr(text.ptr + at, '\n', text.len - at);
    size_t      end = nl ? (size_t)(nl - text.ptr) : text.len;
    if (end > at && text.ptr[end - 1] == '\r') {
        end--;
    }
    return core_str_make(text.ptr + at, end - at);
}

void IDEZ51Analysis::Inserts::addProblem(int line, int index, int col,
                                         UIProblemSeverity severity, const char *text,
                                         bool compiled)
{
    int           i = find(line);
    size_t        at = 0;
    InsertProblem p;
    if (i < 0) {
        return;
    }
    p.line = line, p.index = index, p.severity = severity, p.compiled = compiled;
    messageSpan(lineOfText(CORE_ARRAY_AT(&_entries, InsertEntry, (size_t)i)->text, index + 1),
                col, &p.begin, &p.end);
    snprintf(p.text, sizeof p.text, "%s", text);
    for (; at < _problems.count; at++) {   /* by line, index and begin; one of each */
        const InsertProblem *q = CORE_ARRAY_AT(&_problems, InsertProblem, at);
        if (q->line == line && q->index == index && q->begin == p.begin &&
            strcmp(q->text, p.text) == 0) {
            return;
        }
        if (q->line > line || (q->line == line && (q->index > index ||
                                                   (q->index == index && q->begin > p.begin)))) {
            break;
        }
    }
    core_array_insert(&_problems, at, &p);
}

/* ---- The analysis ---------------------------------------------------------------- */

/* The messages of `r` in the document `path`: those of reading and checking it, or (`compiled`)
 * those only compiling it adds (code generation's, what an imm parameter costs). */
void IDEZ51Analysis::addProblems(const Z51 *r, const CoreStr *lines, int count, const char *path,
                                 bool compiled)
{
    int doc = fileOf(r, path);
    for (size_t i = 0; i < z51_message_count(r); i++) {
        const Z51Message *m = z51_message_at(r, i);
        UIProblemSeverity severity = m->info      ? UI_PROBLEM_INFO
                                     : m->warning ? UI_PROBLEM_WARNING
                                                  : UI_PROBLEM_ERROR;
        int  line = m->line, col = m->col, inner, begin, end;
        char text[sizeof m->text];
        if (doc < 0 || m->file_id < 0 || line < 1 ||
            shownIn(r, m->file_id, doc, &line, &col, &inner) != doc || line > count) {
            continue;   /* another file's: an imported module's */
        }
        bool relayed = m->file_id != doc;   /* in a file put in: at its #include */
        if (relayed) {
            CoreStr name = z51_file_is_output(r, m->file_id)
                               ? core_str_from_cstr(m->file)
                               : core_path_filename(core_str_from_cstr(m->file));
            snprintf(text, sizeof text, "%.*s:%d: %s", (int)name.len, name.ptr, m->line,
                     m->text);
        } else {
            snprintf(text, sizeof text, "%s", m->text);
        }
        if (!(compiled && _problems.has(line - 1, text))) {
            messageSpan(lines[line - 1], relayed ? 0 : m->col, &begin, &end);
            _problems.add(line - 1, lines[line - 1], begin, end, severity, text, compiled);
        }
        if (relayed) {   /* and in the text it opens: its line, or the #include there */
            const Z51Insert *by = z51_inserted_by(r, m->file_id);
            bool             direct = by != NULL && by->file == doc;
            _inserts.addProblem(line - 1, inner - 1, direct ? m->col : 0, severity,
                                direct ? m->text : text, compiled);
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
    _inserts.clear();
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

    /* what the document's #include and embed put in; the problems: what reading and checking
     * it found (annotate adds what compiling finds) */
    int own = fileOf(r, path);
    if (own >= 0) {
        findInserts(r, own, lines, count);
    }
    addProblems(r, lines, count, path, false);
    _problems.dropChanged(lines, count);   /* compiling's, on lines edited since */
    _costs.dropChanged(lines, count);

    /* each file's index: the document's own (the file analysed), one per other file (a file
     * the document's #include put in, or a command's output: at that #include, kept apart) */
    size_t       nfiles = z51_file_count(r);
    IDEFileIndex **of = (IDEFileIndex **)core_alloc_zero(sizeof(IDEFileIndex *) *
                                                         (nfiles ? nfiles : 1));
    for (size_t f = 0; f < nfiles; f++) {
        if ((int)f == own) {
            of[f] = &_index;
            core_array_resize(&_inactive, (size_t)count);
            for (int i = 0; i < count; i++) {
                *CORE_ARRAY_AT(&_inactive, bool, (size_t)i) = z51_line_inactive(r, (int)f, i + 1);
            }
        } else {
            int line = 0, col = 0, inner;
            of[f] = new IDEFileIndex;
            of[f]->setPath(z51_file_name(r, shownIn(r, (int)f, own, &line, &col, &inner)));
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
        int line = s->line, col = s->col, inner;
        shownIn(r, s->file, own, &line, &col, &inner);
        d.line = line - 1;
        d.inserted = inner;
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
        d.doc = docOf(r, s, build.project, x);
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
    _inserts.clearProblems(true);
    if (z51_compile_file(r, path)) {
        addProblems(r, lines, count, path, true);
        const Z51LineCost *costs;
        size_t             nc = z51_line_costs(r, &costs);
        int                own = fileOf(r, path);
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
