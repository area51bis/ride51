#include "ide/editor/IDENavigator.h"

#include "core/path.h"
#include "plat/fs.h"
#include "ide/lang/IDELanguages.h"
#include "ui/text/UINameMatch.h"
#include "ui/widgets/UIPickDialog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A place to go back to: a document (by its file, or the page itself
 * while it has none) and a position in it. */
struct IDENavigator::Place {
    IDEEditorPage *page;       /* NULL once closed */
    UIString       path;
    UITextPos      at;
    int            inserted;   /* the line of at.line's insertion shown (from 1, D-121); 0 */

    Place() : page(NULL), at(uiTextPos(0, 0)), inserted(0) {}
};

/* Every command: id, label, shortcut, action, when it can run. */
struct IDENavigator::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDENavigator::*run)();
    bool (IDENavigator::*enabled)() const;
};

#define SC(name) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_##name)

const IDENavigator::Command IDENavigator::COMMANDS[] = {
    { "search.declaration", "Go to &declaration", 'b', PLAT_MOD_CTRL,
      &IDENavigator::runDeclaration, &IDENavigator::hasAnalysis },
    { "search.file", "Go to &file...", 'n', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      &IDENavigator::runFile, &IDENavigator::always },
    { "search.recentFiles", "&Recent files...", 'e', PLAT_MOD_CTRL,
      &IDENavigator::runRecentFiles, &IDENavigator::always },
    { "search.symbol", "Go to s&ymbol...", 'n', PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT,
      &IDENavigator::runSymbol, &IDENavigator::canSearchSymbols },
    { "search.fileStructure", "File s&tructure...", SC(F12), PLAT_MOD_CTRL,
      &IDENavigator::runFileStructure, &IDENavigator::hasAnalysis },
    { "search.back", "&Back", SC(LEFT), PLAT_MOD_CTRL | PLAT_MOD_ALT, &IDENavigator::runBack,
      &IDENavigator::backEnabled },
    { "search.forward", "For&ward", SC(RIGHT), PLAT_MOD_CTRL | PLAT_MOD_ALT,
      &IDENavigator::runForward, &IDENavigator::forwardEnabled },
};

#undef SC

IDENavigator::IDENavigator(IDEDocuments *documents, UICommandTable &commands,
                           UIWidget *dialogsOver)
    : _documents(documents), _workspace(NULL), _recent(documents), _dialogsOver(dialogsOver),
      _at(-1)
{
    size_t i;
    int    k;
    core_array_init(&_history, sizeof(Place *));
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    _documents->addListener(this);
    for (k = 0; k < _documents->count(); k++) {
        _documents->page(k)->setNavigator(this);
    }
}

void IDENavigator::setWorkspace(IDEWorkspace *workspace)
{
    _workspace = workspace;
    _recent.setWorkspace(workspace);
}

IDENavigator::~IDENavigator()
{
    size_t i;
    int    k;
    _documents->removeListener(this);
    for (k = 0; k < _documents->count(); k++) {
        _documents->page(k)->setNavigator(NULL);
    }
    for (i = 0; i < _history.count; i++) {
        delete *CORE_ARRAY_AT(&_history, Place *, i);
    }
    core_array_fini(&_history);
}

const IDENavigator::Command *IDENavigator::find(UICommandId id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDENavigator::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c && (this->*c->enabled)();
}

void IDENavigator::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    if (c && (this->*c->enabled)()) {
        (this->*c->run)();
    }
}

bool IDENavigator::hasAnalysis() const
{
    return hasCurrent() && _documents->current()->analysis() != NULL;
}

/* ---- History ------------------------------------------------------------- */

IDENavigator::Place *IDENavigator::here() const
{
    IDEEditorPage *page = _documents->current();
    Place         *p;
    if (!page) {
        return NULL;
    }
    p = new Place();
    p->page = page;
    p->path = page->path();
    p->at = page->editor()->cursor();
    return p;
}

/* Drops the places ahead of the one shown, then adds `place` as the
 * newest (unless it is where the newest already is). */
void IDENavigator::push(Place *place)
{
    while (_at >= 0 && (int)_history.count > _at + 1) {
        delete *CORE_ARRAY_AT(&_history, Place *, _history.count - 1);
        _history.count--;
    }
    _at = -1;
    if (_history.count > 0) {
        const Place *last = *CORE_ARRAY_AT(&_history, Place *, _history.count - 1);
        bool same = last->path.empty() ? last->page == place->page
                                       : last->path.equals(place->path.cStr());
        if (same && last->at.line == place->at.line) {
            delete place;
            return;
        }
    }
    core_array_append(&_history, &place);
    if (_history.count > MAX_HISTORY) {
        delete *CORE_ARRAY_AT(&_history, Place *, 0);
        core_array_remove(&_history, 0);
    }
}

void IDENavigator::remember()
{
    Place *p = here();
    if (p) {
        push(p);
    }
}

void IDENavigator::goTo(IDEEditorPage *page, UITextPos at)
{
    Place place;
    place.page = page;
    place.path = page->path();
    place.at = at;
    remember();
    show(place);
}

bool IDENavigator::canGoBack() const
{
    return _at < 0 ? _history.count > 0 : _at > 0;
}

bool IDENavigator::canGoForward() const
{
    return _at >= 0 && _at + 1 < (int)_history.count;
}

/* Opens the place's document and puts the cursor there; false when the
 * document is gone. */
bool IDENavigator::show(const Place &place)
{
    IDEEditorPage *page = NULL;
    UICodeEditor  *editor;
    UITextPos      at;

    if (!place.path.empty()) {
        page = _documents->open(place.path.cStr());
    } else if (place.page && _documents->indexOf(place.page) >= 0) {
        page = place.page;
        _documents->tabs()->setCurrent(_documents->indexOf(page));
    }
    if (!page) {
        return false;
    }
    editor = page->editor();
    at.line = CORE_CLAMP(place.at.line, 0, editor->lineCount() - 1);
    at.column = CORE_CLAMP(place.at.column, 0, (int)editor->buffer().line(at.line).len);
    if (place.inserted == 0 || !editor->showInserted(at.line, place.inserted - 1)) {
        editor->select(at, at);
        editor->centerCursor();   /* IntelliJ's: a jump's line in the middle of the view */
    }
    editor->setFocus();
    return true;
}

void IDENavigator::goBack()
{
    if (_at < 0) {   /* where the cursor is becomes the newest place */
        Place *p = here();
        if (p) {
            push(p);
        }
        _at = (int)_history.count - 1;
    }
    while (_at > 0) {
        _at--;
        if (show(**CORE_ARRAY_AT(&_history, Place *, (size_t)_at))) {
            return;
        }
        delete *CORE_ARRAY_AT(&_history, Place *, (size_t)_at);
        core_array_remove(&_history, (size_t)_at);
    }
}

void IDENavigator::goForward()
{
    while (canGoForward()) {
        _at++;
        if (show(**CORE_ARRAY_AT(&_history, Place *, (size_t)_at))) {
            return;
        }
        delete *CORE_ARRAY_AT(&_history, Place *, (size_t)_at);
        core_array_remove(&_history, (size_t)_at);
        _at--;
    }
}

/* Its command in the editor's context menu (IntelliJ's Go To ▸ Declaration). */
static const char *const EDITOR_COMMANDS[] = { "search.declaration" };

void IDENavigator::documentOpened(IDEEditorPage *page)
{
    page->setNavigator(this);
    page->editor()->addContextCommands(EDITOR_COMMANDS, (int)CORE_ARRAY_COUNT(EDITOR_COMMANDS));
}

/* Its places stay by file; those of a document without one go. */
void IDENavigator::documentClosing(IDEEditorPage *page)
{
    int i;
    for (i = (int)_history.count - 1; i >= 0; i--) {
        Place *p = *CORE_ARRAY_AT(&_history, Place *, (size_t)i);
        if (p->page != page) {
            continue;
        }
        p->page = NULL;
        if (p->path.empty()) {
            delete p;
            core_array_remove(&_history, (size_t)i);
            if (_at > i || _at >= (int)_history.count) {
                _at--;
            }
        }
    }
}

/* ---- Declarations -------------------------------------------------------- */

void IDENavigator::tell(IDEEditorPage *page, const char *text)
{
    page->editor()->showTip(UITooltipContent(UIString(text)));
}

/* The declarations of `name` in the other open documents. */
static void inOtherDocuments(IDEDocuments *documents, IDEEditorPage *page, CoreStr name,
                             CoreArray *out)
{
    int k, first, n, i;
    for (k = 0; k < documents->count(); k++) {
        IDEEditorPage *other = documents->page(k);
        if (other == page || !other->analysis()) {
            continue;
        }
        const IDEFileIndex &ix = other->analysis()->index();
        n = ix.named(name, &first);
        for (i = 0; i < n; i++) {
            const IDEDefinition &d = ix.at(ix.byName(first + i));
            if (!d.isLocal()) {
                IDESymbolRef r;
                r.index = &ix;
                r.def = ix.byName(first + i);
                core_array_append(out, &r);
            }
        }
    }
}

static bool isOpen(IDEDocuments *documents, const UIString &path)
{
    for (int k = 0; k < documents->count(); k++) {
        if (documents->page(k)->path().equals(path.cStr())) {
            return true;
        }
    }
    return false;
}

/* The open page whose analysis owns `index`, or NULL. */
static IDEEditorPage *pageOf(IDEDocuments *documents, const IDEFileIndex *index)
{
    int k;
    for (k = 0; k < documents->count(); k++) {
        IDEEditorPage *p = documents->page(k);
        if (p->analysis() && &p->analysis()->index() == index) {
            return p;
        }
    }
    return NULL;
}

/* The declarations of the name at `at` (IDESymbolRef): the page's
 * analysis, else the other open documents, else the sources the build
 * compiles that are not open (an assembler's labels in another source);
 * `*start` gets where the name starts on its line. */
static void declarationsOf(IDEDocuments *documents, IDEEditorPage *page, UITextPos at,
                           CoreArray *refs, int *start)
{
    CoreStr line = page->editor()->buffer().line(at.line);
    int     a = at.column, b = at.column;
    page->declarationsAt(at, refs);
    while (a > 0 && UINameMatch::isNameByte(line.ptr[a - 1])) {
        a--;
    }
    while (b < (int)line.len && UINameMatch::isNameByte(line.ptr[b])) {
        b++;
    }
    if (refs->count == 0 && b > a) {
        inOtherDocuments(documents, page, core_str_make(line.ptr + a, (size_t)(b - a)), refs);
    }
    if (refs->count == 0 && b > a) {
        CoreArray elsewhere;
        core_array_init(&elsewhere, sizeof(IDESymbolRef));
        page->definitionsElsewhere(core_str_make(line.ptr + a, (size_t)(b - a)), &elsewhere);
        for (size_t k = 0; k < elsewhere.count; k++) {
            const IDESymbolRef *r = CORE_ARRAY_AT(&elsewhere, IDESymbolRef, k);
            if (!isOpen(documents, r->index->path())) {
                core_array_append(refs, r);
            }
        }
        core_array_fini(&elsewhere);
    }
    *start = a;
}

bool IDENavigator::hasDeclaration(IDEEditorPage *page, UITextPos at)
{
    CoreArray refs;
    int       start;
    bool      any;
    UIString  included;
    if (page->includeAt(at, &included)) {
        return true;
    }
    core_array_init(&refs, sizeof(IDESymbolRef));
    declarationsOf(_documents, page, at, &refs, &start);
    any = refs.count > 0;
    core_array_fini(&refs);
    return any;
}

static bool hasBody(const CoreArray *refs)
{
    for (size_t k = 0; k < refs->count; k++) {
        if ((*CORE_ARRAY_AT(refs, IDESymbolRef, k))->body) {
            return true;
        }
    }
    return false;
}

/* The definitions with a body before the others, each kind in its order. */
static void bodiesFirst(CoreArray *refs)
{
    size_t done = 0;
    for (size_t k = 0; k < refs->count; k++) {
        IDESymbolRef r = *CORE_ARRAY_AT(refs, IDESymbolRef, k);
        if (r->body) {
            core_array_remove(refs, k);
            core_array_insert(refs, done++, &r);
        }
    }
}

/* A function seen only declared (a prototype in a header): its bodies in the other open
 * documents, else in the sources the build compiles (those not open: an open one's text is the
 * editor's), put first, so Go to declaration goes to the body (IntelliJ's) and from it on to
 * the declarations. */
static void addDefinitions(IDEDocuments *documents, IDEEditorPage *page, CoreStr name,
                           CoreArray *refs)
{
    CoreArray found, elsewhere;
    size_t    k;
    if (refs->count == 0 || (*CORE_ARRAY_AT(refs, IDESymbolRef, 0))->kind != UI_TOKEN_FUNCTION ||
        hasBody(refs)) {
        return;
    }
    core_array_init(&found, sizeof(IDESymbolRef));
    core_array_init(&elsewhere, sizeof(IDESymbolRef));
    inOtherDocuments(documents, page, name, &found);
    if (!hasBody(&found)) {
        page->definitionsElsewhere(name, &elsewhere);
    }
    for (k = 0; k < found.count + elsewhere.count; k++) {
        const IDESymbolRef *r = k < found.count
                                    ? CORE_ARRAY_AT(&found, IDESymbolRef, k)
                                    : CORE_ARRAY_AT(&elsewhere, IDESymbolRef, k - found.count);
        if ((*r)->body && (k < found.count || !isOpen(documents, r->index->path()))) {
            core_array_insert(refs, 0, r);
        }
    }
    core_array_fini(&found);
    core_array_fini(&elsewhere);
}

/* A function's body whose file sees no prototype of it: the prototypes in the headers read
 * (the one its callers include), so the body leads on to its declaration. */
static void addPrototypes(IDEDocuments *documents, CoreStr name, CoreArray *refs)
{
    for (size_t k = 0; k < refs->count; k++) {
        const IDESymbolRef &r = *CORE_ARRAY_AT(refs, IDESymbolRef, k);
        if (r->kind != UI_TOKEN_FUNCTION || !r->body) {
            return;   /* not a function, or its prototype is seen */
        }
    }
    if (refs->count > 0) {
        documents->headers().declarations(name, refs);
    }
}

void IDENavigator::goToDeclaration(IDEEditorPage *page, UITextPos at)
{
    CoreArray    refs;
    int          a, k, next = 0;
    IDESymbolRef target;
    Place       *place;
    UIString     included;

    if (page->includeAt(at, &included)) {   /* an include: the file it brings in, at its top */
        Place top;
        top.path = included;
        top.at = uiTextPos(0, 0);
        remember();
        show(top);
        return;
    }
    core_array_init(&refs, sizeof(IDESymbolRef));
    declarationsOf(_documents, page, at, &refs, &a);
    {
        CoreStr line = page->editor()->buffer().line(at.line);
        int     b = a;
        while (b < (int)line.len && UINameMatch::isNameByte(line.ptr[b])) {
            b++;
        }
        CoreStr name = core_str_make(line.ptr + a, (size_t)(b - a));
        addDefinitions(_documents, page, name, &refs);
        addPrototypes(_documents, name, &refs);
        bodiesFirst(&refs);
    }
    if (refs.count == 0) {
        core_array_fini(&refs);
        tell(page, "No declaration found");
        return;
    }
    for (k = 0; k < (int)refs.count; k++) {   /* on one of them: the next */
        const IDESymbolRef *r = CORE_ARRAY_AT(&refs, IDESymbolRef, (size_t)k);
        if (pageOf(_documents, r->index) == page && (*r)->line == at.line && (*r)->column == a) {
            next = (k + 1) % (int)refs.count;
            break;
        }
    }
    target = *CORE_ARRAY_AT(&refs, IDESymbolRef, (size_t)next);
    place = new Place();   /* read now: opening a file may analyse again */
    place->page = pageOf(_documents, target.index);
    place->path = target.index->path();
    place->at = uiTextPos(target->line, target->column);
    place->inserted = target->inserted;   /* in an #include's file: there, opened */
    core_array_fini(&refs);
    remember();
    show(*place);
    delete place;
}

void IDENavigator::runDeclaration()
{
    IDEEditorPage *page = _documents->current();
    goToDeclaration(page, page->editor()->cursor());
}

/* Whether a declaration is one to go to (not a parameter, a local or an unnamed part). */
static bool listed(const IDEDefinition &d)
{
    return !d.isLocal() && !d.unnamed();
}

/* Adds declaration `def` of `ix` as an item ("Type.member", its parameters, `detail` or its
 * type) and its place. */
static void addSymbol(const IDEFileIndex &ix, int def, const char *detail, UICompletions *items,
                      CoreArray *places)
{
    const IDEDefinition &d = ix.at(def);
    CoreStrBuf           label;
    core_strbuf_init(&label);
    if (d.parent >= 0 && !ix.at(d.parent).unnamed()) {
        core_strbuf_append_cstr(&label, ix.at(d.parent).name);
        core_strbuf_append_char(&label, '.');
    } else if (d.scope[0]) {
        core_strbuf_append_cstr(&label, d.scope);
        core_strbuf_append_cstr(&label, "::");
    }
    core_strbuf_append(&label, d.name, d.nameLength);
    items->add(core_strbuf_view(&label), core_str_from_cstr(d.params),
               core_str_from_cstr(detail ? detail : d.detail), core_str_make(NULL, 0), -1,
               d.kind, 0);
    IDESymbolRef r;
    r.index = &ix;
    r.def = def;
    core_array_append(places, &r);
    core_strbuf_fini(&label);
}

/* Shows the items, and goes to the place (IDESymbolRef) of the one picked. */
void IDENavigator::pick(const char *title, const UICompletions &items, const CoreArray &places)
{
    UIPickDialog dialog(title, items);
    if (dialog.exec(_dialogsOver) != UI_COMMAND_OK) {
        return;
    }
    const IDESymbolRef &r = *CORE_ARRAY_AT(&places, IDESymbolRef, (size_t)dialog.picked());
    Place place;
    place.page = pageOf(_documents, r.index);
    place.path = r.index->path();
    place.at = uiTextPos(r->line, r->column);
    remember();
    show(place);
}

/* IntelliJ's File Structure: the current document's declarations, in the order of the file;
 * members as "Type.member". */
void IDENavigator::runFileStructure()
{
    IDEEditorPage *page = _documents->current();
    UICompletions  items;
    CoreArray      order, places;
    if (page->analysisPending()) {
        page->analyzeNow();
    }
    const IDEFileIndex &ix = page->analysis()->index();
    core_array_init(&order, sizeof(int));
    core_array_init(&places, sizeof(IDESymbolRef));
    ix.inFileOrder(&order);
    for (size_t i = 0; i < order.count; i++) {
        int def = *CORE_ARRAY_AT(&order, int, i);
        if (listed(ix.at(def))) {
            addSymbol(ix, def, NULL, &items, &places);
        }
    }
    if (items.count() == 0) {
        tell(page, "No symbols in this file");
    } else {
        pick("File structure", items, places);
    }
    core_array_fini(&order);
    core_array_fini(&places);
}

/* The indexes of the project's sources (each source its build compiles, what they include,
 * the headers read; read as the project's main file's language reads them) that are not open
 * documents. */
void IDENavigator::projectIndexes(CoreArray *out)
{
    IDEEditorPage    *page = _documents->current();
    const IDEProject *project = _workspace != NULL ? _workspace->project() : NULL;
    CoreArray         all;
    core_array_init(&all, sizeof(const IDEFileIndex *));
    if (page != NULL && page->analysis() != NULL) {
        page->indexesElsewhere(&all);
    } else if (project != NULL) {   /* no document open: read as its first source's language */
        UIStringList sources;
        UIString     any;
        bool         read = false;
        project->absolute(project->main().empty() ? IDEProject::FILE_NAME
                                                  : project->main().cStr(), &any);
        _documents->headers().sources(any.cStr(), &sources);
        for (int i = 0; i < sources.count() && !read; i++) {
            IDEDocumentAnalysis *reader =
                _documents->headers().languageOf(sources.at(i).cStr()).createAnalysis();
            if (reader != NULL) {
                reader->projectIndexes(sources.at(i).cStr(), &_documents->headers(), true,
                                       &all);
                delete reader;
                read = true;
            }
        }
    }
    for (size_t k = 0; k < all.count; k++) {   /* an open one: the editor's text */
        const IDEFileIndex *ix = *CORE_ARRAY_AT(&all, const IDEFileIndex *, k);
        if (!isOpen(_documents, ix->path())) {
            core_array_append(out, &ix);
        }
    }
    core_array_fini(&all);
}

/* IntelliJ's Go to Symbol: the declarations of the open documents and of the project (its
 * sources, what they include), each with its file and line; no document needs to be open. */
void IDENavigator::runSymbol()
{
    UICompletions items;
    CoreArray     indexes, places;   /* const IDEFileIndex *, IDESymbolRef */
    char          where[300];
    core_array_init(&indexes, sizeof(const IDEFileIndex *));
    core_array_init(&places, sizeof(IDESymbolRef));
    for (int k = 0; k < _documents->count(); k++) {
        IDEEditorPage *p = _documents->page(k);
        if (p->analysisPending()) {
            p->analyzeNow();
        }
        if (p->analysis() != NULL) {
            const IDEFileIndex *ix = &p->analysis()->index();
            core_array_append(&indexes, &ix);
        }
    }
    projectIndexes(&indexes);
    for (size_t k = 0; k < indexes.count; k++) {
        const IDEFileIndex *ix = *CORE_ARRAY_AT(&indexes, const IDEFileIndex *, k);
        CoreStr             name = core_path_filename(core_str_from_cstr(ix->path().cStr()));
        for (int i = 0; i < ix->count(); i++) {
            if (listed(ix->at(i))) {
                snprintf(where, sizeof(where), "%.*s:%d", (int)name.len, name.ptr,
                         ix->at(i).line + 1);
                addSymbol(*ix, i, where, &items, &places);
            }
        }
    }
    if (items.count() > 0) {
        pick("Go to symbol", items, places);
    } else if (_documents->current() != NULL) {
        tell(_documents->current(), "No symbols found");
    }
    core_array_fini(&indexes);
    core_array_fini(&places);
}

/* IntelliJ's Go to File: the project's files (without one, the open documents'), by name,
 * their directory beside them. */
void IDENavigator::runFile()
{
    UIStringList      files;
    const IDEProject *project = _workspace != NULL ? _workspace->project() : NULL;
    if (project != NULL) {
        project->files("", MAX_FILES, &files);
        UIString settings;
        project->absolute(IDEProject::FILE_NAME, &settings);
        files.add(settings.cStr());
    }
    for (int k = 0; k < _documents->count(); k++) {
        IDEEditorPage *p = _documents->page(k);
        if (p->hasPath() && files.find(p->path().cStr()) < 0) {
            files.add(p->path().cStr());
        }
    }
    pickFile("Go to file", files);
}

/* IntelliJ's Recent Files: those shown last, the most recent first, but the current one (Enter
 * goes back to the one before); those gone from the disk are left out. */
void IDENavigator::runRecentFiles()
{
    UIStringList   files;
    IDEEditorPage *page = _documents->current();
    for (int i = 0; i < _recent.count(); i++) {
        const UIString &path = _recent.at(i);
        PlatFileInfo    info;
        if ((page == NULL || !page->path().equals(path.cStr())) &&
            plat_file_info(path.cStr(), &info, NULL) == CORE_STATUS_OK && !info.is_dir) {
            files.add(path.cStr());
        }
    }
    pickFile("Recent files", files);
}

/* Each file by its name, its directory beside it (relative to the project's when inside it). */
void IDENavigator::pickFile(const char *title, const UIStringList &files)
{
    UICompletions     items;
    const IDEProject *project = _workspace != NULL ? _workspace->project() : NULL;
    CoreStr           base = project != NULL ? core_str_make(project->dir().cStr(),
                                                             project->dir().length())
                                             : core_str_make(NULL, 0);
    for (int i = 0; i < files.count(); i++) {
        CoreStr path = core_str_from_cstr(files.at(i).cStr());
        CoreStr dir = core_path_parent(path);
        CoreStr inside = core_path_inside(dir, base);
        if (inside.ptr != dir.ptr) {
            dir = inside;
        } else if (base.len > 0 && core_str_eq(dir, base)) {
            dir = core_str_make(NULL, 0);   /* the project's own directory */
        }
        items.add(core_path_filename(path), core_str_make(NULL, 0), dir, core_str_make(NULL, 0),
                  -1, UI_TOKEN_TEXT, 0);
    }
    if (items.count() == 0) {
        return;
    }
    UIPickDialog dialog(title, items);
    if (dialog.exec(_dialogsOver) == UI_COMMAND_OK) {
        remember();
        _documents->open(files.at(dialog.picked()).cStr());
    }
}
