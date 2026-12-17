#include "ide/help/IDEHelp.h"

#include "app/dirs.h"
#include "core/path.h"
#include "ide/build/IDEBuildPlan.h"
#include "ide/build/IDEToolchains.h"
#include "ide/config/IDESettings.h"
#include "ide/help/IDEHelp6502.h"
#include "ide/help/IDEHelp65816.h"
#include "ide/help/IDEHelp68000.h"
#include "ide/help/IDEHelpSm83.h"
#include "ide/help/IDEHelpX86.h"
#include "ide/help/IDEHelpZ80.h"
#include "ide/lang/IDEAssist.h"
#include "ide/lang/IDELanguages.h"
#include "ui/UIScreen.h"
#include "ui/text/UINameMatch.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPickDialog.h"

#include <stdlib.h>
#include <string.h>

/* Every command: id, label, shortcut, action, when it can run. */
struct IDEHelp::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDEHelp::*run)();
    bool (IDEHelp::*enabled)() const;
};

#define SC(name) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_##name)

const IDEHelp::Command IDEHelp::COMMANDS[] = {
    { "help.contents", "&Contents", 0, 0, &IDEHelp::runContents, &IDEHelp::always },
    { "help.index", "&Index...", SC(F1), PLAT_MOD_SHIFT, &IDEHelp::runIndex, &IDEHelp::always },
    { "help.topicSearch", "&Topic search", SC(F1), 0, &IDEHelp::runTopicSearch,
      &IDEHelp::always },
    { "help.previousTopic", "&Previous topic", 0, 0, &IDEHelp::runPreviousTopic,
      &IDEHelp::canGoBack },
};

#undef SC

IDEHelp::IDEHelp(IDEDocuments *documents, const IDETools &tools, UICommandTable &commands,
                 UIDockArea *dock)
    : _documents(documents), _tools(tools), _dock(dock), _panel(new IDEHelpPanel(this)),
      _loaded(false)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    _dock->addPanel(_panel);
    _documents->addListener(this);
    for (int k = 0; k < _documents->count(); k++) {
        _documents->page(k)->setWordDocumentation(this);
    }
}

IDEHelp::~IDEHelp()
{
    _documents->removeListener(this);
    for (int k = 0; k < _documents->count(); k++) {
        _documents->page(k)->setWordDocumentation(NULL);
    }
}

const IDEHelp::Command *IDEHelp::find(UICommandId id)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDEHelp::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c && (this->*c->enabled)();
}

void IDEHelp::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    if (c && (this->*c->enabled)()) {
        (this->*c->run)();
    }
}

/* ---- The books ------------------------------------------------------------------- */

/* The words of the arguments of `row`, unless they depend on the build ("${...}"); eachWord:
 * each word that does not (a command's). */
static void fixedWords(const char *arguments, UIStringList *out, bool eachWord = false)
{
    if (!eachWord && strstr(arguments, "${") != NULL) {
        return;
    }
    for (const char *p = arguments; *p;) {
        size_t n = strcspn(p, " ");
        UIString word(p, n);
        if (n > 0 && strstr(word.cStr(), "${") == NULL) {
            out->add(word.cStr());
        }
        p += n + (p[n] == ' ');
    }
}

/* Whether a pattern of `a` is one of `b` (';' between, without case: "*.z51"). */
static bool patternsMeet(const char *a, const char *b)
{
    for (const char *p = a; p && *p;) {
        size_t n = strcspn(p, ";");
        for (const char *q = b; q && *q;) {
            size_t m = strcspn(q, ";");
            if (n == m && core_str_eq_nocase(core_str_make(p, n), core_str_make(q, m))) {
                return true;
            }
            q += m + (q[m] == ';');
        }
        p += n + (p[n] == ';');
    }
    return false;
}

/* The machines of the profiles that build Z51's files: each platform's name, where its library
 * is (the profile's includes), the arguments its default configuration gives z51c (the rows
 * that apply, as far as they do not depend on the build). */
int IDEHelp::z51Machines(IDEHelpZ51Machine *out, int max) const
{
    const IDELanguageService *z51 = IDELanguages::byId("z51");
    int n = 0;
    for (int i = 0; z51 != NULL && i < IDEToolchains::count() && n < max; i++) {
        const IDEToolchain &tc = IDEToolchains::at(i);
        const IDEToolInfo  *tool = IDETools::find(tc.steps[0].tool);
        IDEToolLocation     location;
        IDEResolvedConfig   config;
        const IDESettingsLayer *layers[IDE_ORIGIN_COUNT] = { NULL };
        if (tc.steps[0].sources == NULL || !patternsMeet(tc.steps[0].sources, z51->patterns()) ||
            tool == NULL || !_tools.locate(*tool, &location, NULL)) {
            continue;
        }
        IDEHelpZ51Machine &m = out[n++];
        m.name.set(IDEToolchains::platformName(tc.platform));
        IDEBuildPlan::includeDirs(tc, location, &m.dirs);
        config.resolve(tc.platform, layers);
        m.arguments.add("z51c");
        fixedWords(tc.steps[0].command, &m.arguments, true);   /* its own words */
        for (const IDEToolchainOption *row = tc.steps[0].options; row && row->setting; row++) {
            if (IDEToolchains::applies(*row, config)) {
                fixedWords(row->arguments, &m.arguments);
            }
        }
    }
    return n;
}

/* What makes the forms of a book's instructions (IDEHelpBook::forms), by processor. */
static const struct {
    const char *processor;
    void (*addForms)(IDEHelpBook *book);
} FORMS[] = {
    { "z80", IDEHelpZ80::addForms },
    { "x86", IDEHelpX86::addForms },
    { "6502", IDEHelp6502::addForms },
    { "65816", IDEHelp65816::addForms },
    { "68000", IDEHelp68000::addForms },
    { "sm83", IDEHelpSm83::addForms },
};

void IDEHelp::load()
{
    CoreStrBuf        dir;
    CoreError         err;
    int               most = IDEToolchains::count();   /* (every profile could be Z51's) */
    IDEHelpZ51Machine *machines = new IDEHelpZ51Machine[most > 0 ? most : 1];
    IDEHelpBook      *z51 = new IDEHelpBook;
    _loaded = true;
    core_strbuf_init(&dir);
    if (app_dir(APP_DIR_DATA, NULL, &dir, &err) == CORE_STATUS_OK) {
        core_path_append(&dir, CORE_STR_LIT("help"));
        if (!_library.load(core_strbuf_cstr(&dir), &err)) {
            UIMessageBox::show(_dock, "Help", err.message, UI_MESSAGE_OK);
        }
    }
    core_strbuf_fini(&dir);
    for (int b = 0; b < _library.bookCount(); b++) {
        for (size_t k = 0; k < CORE_ARRAY_COUNT(FORMS); k++) {
            if (strcmp(_library.book(b).forms(), FORMS[k].processor) == 0) {
                FORMS[k].addForms(&_library.bookAt(b));
            }
        }
    }
    IDEHelpZ51::make(machines, z51Machines(machines, most), z51);
    delete[] machines;
    for (int b = 0; b < _library.bookCount(); b++) {   /* beside the language's own book */
        if (_library.book(b).firstLanguage("z51")) {
            z51->setShelf(_library.book(b).shelf(), _library.book(b).place() + 1);
        }
    }
    _library.addBook(z51);
}

const IDEHelpLibrary &IDEHelp::library()
{
    if (!_loaded) {
        load();
    }
    return _library;
}

/* ---- Places ---------------------------------------------------------------------- */

void IDEHelp::show(const IDEHelpPlace &place)
{
    library();
    _panel->show(place);
    _dock->showPanel(_panel);
}

void IDEHelp::runContents()
{
    show(IDEHelpPlace::contents());
}

void IDEHelp::runPreviousTopic()
{
    _panel->back();
    _dock->showPanel(_panel);
}

/* A topic of the Index: its name, to sort by. */
struct IndexEntry {
    const char *name;
    size_t      length;
    IDEHelpRef  ref;
};

/* By name, then in the books' order. */
static int byName(const void *a, const void *b)
{
    const IndexEntry *x = (const IndexEntry *)a, *y = (const IndexEntry *)b;
    int c = strncmp(x->name, y->name, CORE_MIN(x->length, y->length));
    if (c == 0 && x->length != y->length) {
        c = x->length < y->length ? -1 : 1;
    }
    return c != 0 ? c : x->ref.book != y->ref.book ? x->ref.book - y->ref.book
                                                     : x->ref.topic - y->ref.topic;
}

void IDEHelp::openIndex(const char *word)
{
    const IDEHelpLibrary &lib = library();
    UICompletions         items;
    CoreArray             entries;   /* IndexEntry, as the items */
    core_array_init(&entries, sizeof(IndexEntry));
    for (int b = 0; b < lib.bookCount(); b++) {
        for (int t = 0; t < lib.book(b).topicCount(); t++) {
            IndexEntry  e = { lib.book(b).topic(t).name, 0, { b, t } };
            const char *p = lib.book(b).topic(t).also;
            CoreStr     other;
            e.length = strlen(e.name);
            core_array_append(&entries, &e);
            while (IDEHelpBook::nextListed(&p, &other)) {   /* its other names too */
                e.name = other.ptr;
                e.length = other.len;
                core_array_append(&entries, &e);
            }
        }
    }
    qsort(CORE_ARRAY_DATA(&entries, IndexEntry), entries.count, sizeof(IndexEntry), byName);
    for (size_t i = 0; i < entries.count; i++) {
        const IndexEntry   &e = *CORE_ARRAY_AT(&entries, IndexEntry, i);
        const IDEHelpRef   &ref = e.ref;
        const IDEHelpTopic &t = lib.topic(ref);
        items.add(core_str_make(e.name, e.length), CORE_STR_LIT(""),
                  core_str_from_cstr(t.detail[0] ? t.detail : lib.book(ref.book).title()),
                  CORE_STR_LIT(""), -1, UI_TOKEN_TEXT, 0);
    }
    UIPickDialog dialog("Index", items);
    dialog.setFilter(word);
    if (dialog.exec(_dock) == UI_COMMAND_OK) {
        show(IDEHelpPlace::ofTopic(CORE_ARRAY_AT(&entries, IndexEntry,
                                                 (size_t)dialog.picked())->ref));
    }
    core_array_fini(&entries);
}

/* ---- Topic search (F1) ------------------------------------------------------------ */

bool IDEHelp::topicFor(CoreStr word, const char *language, const char *tool,
                       const char *platform, IDEHelpRef *out, int *score)
{
    const IDEHelpLibrary &lib = library();
    CoreArray             found;   /* IDEHelpRef */
    int                   best = -1, bestScore = -1, ties = 0;
    core_array_init(&found, sizeof(IDEHelpRef));
    lib.named(word, language, &found);
    for (size_t i = 0; i < found.count; i++) {   /* the platform's, the tool's, the language's */
        const IDEHelpBook &book = lib.book(CORE_ARRAY_AT(&found, IDEHelpRef, i)->book);
        if (!book.fits(tool, platform)) {
            continue;   /* another tool's or machine's */
        }
        int points = (book.forPlatform(platform) ? 4 : 0) + (book.forTool(tool) ? 2 : 0) +
                     (language != NULL && book.firstLanguage(language) ? 1 : 0);
        if (points > bestScore) {
            best = (int)i, bestScore = points, ties = 0;
        } else if (points == bestScore) {
            ties++;
        }
    }
    if (best >= 0 && ties == 0) {
        *out = *CORE_ARRAY_AT(&found, IDEHelpRef, (size_t)best);
        if (score != NULL) {
            *score = bestScore;
        }
    }
    core_array_fini(&found);
    return best >= 0 && ties == 0;
}

/* What a word may be written after, its topic's name with it or without: a directive's '#'
 * ("#if") or '.' (ca65's ".byte", asm6f's ".db" for db), a number's '$' ("$2002", a
 * register's address). */
static const char WORD_PREFIXES[] = "#$.";

bool IDEHelp::wordTopic(IDEEditorPage *page, CoreStr word, char before, IDEHelpRef *out)
{
    UIString   tool, platform;   /* what builds it, for what */
    IDEHelpRef prefixed;
    int        bare = -1, with = -1;
    _documents->headers().compileTool(page->path().cStr(), &tool);
    _documents->headers().compilePlatform(page->path().cStr(), &platform);
    bool found = topicFor(word, page->language().id(), tool.cStr(), platform.cStr(), out, &bare);
    if (before != 0 && strchr(WORD_PREFIXES, before) != NULL) {
        CoreStrBuf name;
        core_strbuf_init(&name);
        core_strbuf_append_fmt(&name, "%c%.*s", before, (int)word.len, word.ptr);
        /* with it, unless the word alone is the topic of a closer book (".byte" in asm6f's
         * source: its byte, not ca65's .byte) */
        if (topicFor(core_str_make(core_strbuf_cstr(&name), name.len), page->language().id(),
                     tool.cStr(), platform.cStr(), &prefixed, &with) &&
            with >= bare) {
            *out = prefixed;
            found = true;
        }
        core_strbuf_fini(&name);
    }
    return found;
}

/* The characters operators are made of. */
static bool isOperatorChar(char c)
{
    return c != 0 && strchr("+-*/%=<>!&|^~?:.@$", c) != NULL;
}

/* The operator at `column` of `line` (or just before it): its run of operator characters
 * [*begin, *end); false: none. */
static bool operatorAt(CoreStr line, int column, int *begin, int *end)
{
    int at = column < (int)line.len && isOperatorChar(line.ptr[column]) ? column
             : column > 0 && column <= (int)line.len && isOperatorChar(line.ptr[column - 1])
                 ? column - 1
                 : -1;
    if (at < 0) {
        return false;
    }
    for (*begin = at; *begin > 0 && isOperatorChar(line.ptr[*begin - 1]); --*begin) {
    }
    for (*end = at + 1; *end < (int)line.len && isOperatorChar(line.ptr[*end]); ++*end) {
    }
    return true;
}

/* The topic of the operator at `column` of `line`: the longest one of its run of characters
 * that holds that column and has a topic ("<<=" in "x<<=-1"). */
bool IDEHelp::operatorTopic(IDEEditorPage *page, CoreStr line, int column, int begin, int end,
                            IDEHelpRef *out)
{
    int at = CORE_CLAMP(column, begin, end - 1);
    for (int length = end - begin; length > 0; length--) {
        for (int start = CORE_MAX(begin, at - length + 1); start <= at && start + length <= end;
             start++) {
            if (wordTopic(page, core_str_make(line.ptr + start, (size_t)length), 0, out)) {
                return true;
            }
        }
    }
    return false;
}

/* Where F1 looks: what the tooltip it hid was about, else the cursor. */
UITextPos IDEHelp::searchedAt(IDEEditorPage *page) const
{
    UIScreen *screen = _dock->screen();
    return screen != NULL && screen->tooltips().hiddenByKey() == page->editor()
               ? page->editor()->lastTipAt()
               : page->editor()->cursor();
}

void IDEHelp::runTopicSearch()
{
    IDEEditorPage *page = _documents->current();
    UITextPos      at;
    CoreStr        line, word;
    int            a, b;
    CoreArray      declarations;   /* IDESymbolRef */
    IDEHelpRef     ref;
    bool           found = false;

    if (page == NULL) {
        runContents();
        return;
    }
    at = searchedAt(page);
    line = page->editor()->buffer().line(at.line);
    if (!page->editor()->nameAt(at, &a, &b) &&
        !(at.column > 0 && page->editor()->nameAt(uiTextPos(at.line, at.column - 1), &a, &b))) {
        if (!operatorAt(line, at.column, &a, &b)) {
            runContents();
        } else if (operatorTopic(page, line, at.column, a, b, &ref)) {
            show(IDEHelpPlace::ofTopic(ref));
        } else {
            UIString filter(line.ptr + a, (size_t)(b - a));
            openIndex(filter.cStr());
        }
        return;
    }
    word = core_str_make(line.ptr + a, (size_t)(b - a));
    core_array_init(&declarations, sizeof(IDESymbolRef));
    page->declarationsAt(uiTextPos(at.line, a), &declarations);
    for (size_t i = 0; i < declarations.count && !found; i++) {
        const IDESymbolRef &r = *CORE_ARRAY_AT(&declarations, IDESymbolRef, i);
        found = library().declared(r.index->path().cStr(), word, &ref);
    }
    core_array_fini(&declarations);
    if (!found) {   /* with the word before it: "int 21h", "rst 10h" */
        int p = a;
        while (p > 0 && (line.ptr[p - 1] == ' ' || line.ptr[p - 1] == '\t')) {
            p--;
        }
        int q = p;
        while (q > 0 && UINameMatch::isNameByte(line.ptr[q - 1])) {
            q--;
        }
        if (q < p && p < a) {
            found = wordTopic(page, core_str_make(line.ptr + q, (size_t)(b - q)), 0, &ref);
        }
    }
    if (!found) {
        found = wordTopic(page, word, a > 0 ? line.ptr[a - 1] : 0, &ref);
    }
    if (found) {
        show(IDEHelpPlace::ofTopic(ref));
    } else {
        UIString filter(word.ptr, word.len);
        openIndex(filter.cStr());
    }
}

/* ---- The tooltip ------------------------------------------------------------------ */

/* `text` without its links' marks ([[name]] as name, [[name|text]] as text), appended. */
static void plainText(const char *text, size_t length, CoreStrBuf *out)
{
    const char *p = text, *end = text + length;
    while (p < end) {
        const char *open = strstr(p, "[[");
        const char *close = open && open < end ? strstr(open + 2, "]]") : NULL;
        if (close == NULL || close >= end) {
            core_strbuf_append(out, p, (size_t)(end - p));
            return;
        }
        core_strbuf_append(out, p, (size_t)(open - p));
        const char *bar = (const char *)memchr(open + 2, '|', (size_t)(close - open - 2));
        const char *shown = bar ? bar + 1 : open + 2;
        core_strbuf_append(out, shown, (size_t)(close - shown));
        p = close + 2;
    }
}

/* A topic as a tooltip: its syntax's first line (or its name) unless the analysis gave the
 * declaration, its text's first paragraph or item, not a figure's line (or what it gives),
 * where it is told. */
bool IDEHelp::describeWord(IDEEditorPage *page, CoreStr word, char before,
                           UITooltipContent *out)
{
    IDEHelpRef ref;
    CoreStrBuf b;
    if (!wordTopic(page, word, before, &ref)) {
        return false;
    }
    const IDEHelpTopic &t = library().topic(ref);
    const char         *about = t.text[0] ? t.text : t.returns;
    while (*about == '\t' && strchr(about, '\n') != NULL) {   /* a figure's line: not text */
        about = strchr(about, '\n') + 1;
    }
    if (about[0] == '-' && about[1] == ' ') {   /* a list's item: its text */
        about += 2;
    }
    if (out->code.empty()) {
        out->code.set(t.syntax[0] ? t.syntax : t.name, t.syntax[0] ? strcspn(t.syntax, "\n")
                                                                  : strlen(t.name));
    }
    core_strbuf_init(&b);
    plainText(about, strcspn(about, "\n"), &b);
    out->text.set(core_strbuf_cstr(&b));
    core_strbuf_clear(&b);
    if (!out->footer.empty()) {
        core_strbuf_append_fmt(&b, "%s · ", out->footer.cStr());
    }
    core_strbuf_append_fmt(&b, "%s (F1)", library().book(ref.book).title());
    out->footer.set(core_strbuf_cstr(&b));
    core_strbuf_fini(&b);
    return true;
}

bool IDEHelp::signatureOf(IDEEditorPage *page, CoreStr name, int commas, UITooltipContent *out)
{
    IDEHelpRef ref;
    if (!wordTopic(page, name, 0, &ref)) {
        return false;
    }
    for (const char *line = library().topic(ref).syntax; *line;) {   /* the line of the call */
        size_t      n = strcspn(line, "\n");
        UIString    code(line, n);
        const char *call = strstr(code.cStr(), "(");
        const char *close = call ? strrchr(call, ')') : NULL;
        int         b, e;
        if (call != NULL && close != NULL && call - code.cStr() >= (ptrdiff_t)name.len &&
            memcmp(call - name.len, name.ptr, name.len) == 0) {
            UIString params(call, (size_t)(close - call + 1));
            out->clear();
            out->code = code;
            if (IDEAssist::parameterRange(code.cStr(), params.cStr(), commas, &b, &e)) {
                out->emBegin = b;
                out->emEnd = e;
            }
            return true;
        }
        line += n + (line[n] == '\n');
    }
    return false;
}

void IDEHelp::documentOpened(IDEEditorPage *page)
{
    page->setWordDocumentation(this);
}
