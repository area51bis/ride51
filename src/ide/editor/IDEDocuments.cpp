#include "ide/editor/IDEDocuments.h"

#include "core/path.h"
#include "core/str.h"
#include "ide/lang/IDELanguages.h"
#include "ide/editor/IDEEncodingDialog.h"
#include "ide/editor/IDETextFile.h"
#include "plat/process.h"
#include "ui/UIScreen.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIGoToLineDialog.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

enum { NO_EOL = -1 };

/* Every command: id, label, shortcut, action, when it can run, for the
 * line endings the one it sets (checked when the current document has it)
 * and, for the gutter's options, the Editor setting it turns on and off
 * (checked while on). */
struct IDEDocuments::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDEDocuments::*run)();
    bool (IDEDocuments::*enabled)() const;
    int         eol;
    const char *setting;
};

const IDEDocuments::Command IDEDocuments::COMMANDS[] = {
    { "file.new", "New &file", 'n', PLAT_MOD_CTRL, &IDEDocuments::runNew, &IDEDocuments::always,
      NO_EOL, NULL },
    { "file.open", "Open f&ile...", 'o', PLAT_MOD_CTRL, &IDEDocuments::runOpen,
      &IDEDocuments::always, NO_EOL, NULL },
    { "file.save", "&Save", 's', PLAT_MOD_CTRL, &IDEDocuments::runSave,
      &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "file.saveAs", "Save &as...", 's', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      &IDEDocuments::runSaveAs, &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "file.saveAll", "Save a&ll", 0, 0, &IDEDocuments::runSaveAll, &IDEDocuments::hasCurrent,
      NO_EOL, NULL },
    { "file.reloadAll", "&Reload all from disk", 'y', PLAT_MOD_CTRL | PLAT_MOD_ALT,
      &IDEDocuments::runReloadAll, &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "file.encoding", "&Encoding...", 0, 0, &IDEDocuments::runEncoding,
      &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "file.eol.lf", "&LF (Unix)", 0, 0, &IDEDocuments::runEolLf, &IDEDocuments::hasCurrent,
      CORE_EOL_LF, NULL },
    { "file.eol.crlf", "&CRLF (DOS, Windows)", 0, 0, &IDEDocuments::runEolCrlf,
      &IDEDocuments::hasCurrent, CORE_EOL_CRLF, NULL },
    { "file.eol.cr", "C&R (classic Mac)", 0, 0, &IDEDocuments::runEolCr,
      &IDEDocuments::hasCurrent, CORE_EOL_CR, NULL },
    { "file.openFolder", "Open containing fol&der", 0, 0, &IDEDocuments::runOpenFolder,
      &IDEDocuments::hasFile, NO_EOL, NULL },
    { "search.find", "&Find...", 'f', PLAT_MOD_CTRL, &IDEDocuments::runFind,
      &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "search.replace", "&Replace...", 'r', PLAT_MOD_CTRL, &IDEDocuments::runReplace,
      &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "search.findNext", "Find &next", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F3), 0,
      &IDEDocuments::runFindNext, &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "search.findPrevious", "Find &previous", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F3),
      PLAT_MOD_SHIFT, &IDEDocuments::runFindPrevious, &IDEDocuments::hasCurrent, NO_EOL, NULL },
    { "search.goToLine", "&Go to line...", 'g', PLAT_MOD_CTRL, &IDEDocuments::runGoToLine,
      &IDEDocuments::hasCurrent, NO_EOL, NULL },
    /* the gutter's context menu (IntelliJ's Show Line Numbers): Settings ▸ Editor's */
    { "editor.showLineNumbers", "Show &line numbers", 0, 0, &IDEDocuments::runToggleSetting,
      &IDEDocuments::hasIdeSettings, NO_EOL, "editor.lineNumbers" },
    { "editor.showTStates", "Show &T-states", 0, 0, &IDEDocuments::runToggleSetting,
      &IDEDocuments::hasLineNotes, NO_EOL, "editor.tstates" },
};

/* What the gutter's context menu has of the documents' (after the debugger's breakpoint). */
static const char *const GUTTER_COMMANDS[] = { "editor.showLineNumbers", "editor.showTStates" };

IDEDocumentsListener::~IDEDocumentsListener() {}
void IDEDocumentsListener::documentOpened(IDEEditorPage *page) { CORE_UNUSED(page); }
void IDEDocumentsListener::documentClosing(IDEEditorPage *page) { CORE_UNUSED(page); }
void IDEDocumentsListener::aboutToJump() {}
void IDEDocumentsListener::documentShown(IDEEditorPage *page) { CORE_UNUSED(page); }
void IDEDocumentsListener::documentAnalyzed(IDEEditorPage *page) { CORE_UNUSED(page); }

IDEDocuments::IDEDocuments(UIDocumentTabs *tabs, UICommandTable &commands, UIWidget *dialogsOver)
    : _tabs(tabs), _dialogsOver(dialogsOver), _settings(NULL), _ideSettings(NULL),
      _toggling(NULL), _untitled(0), _checking(false), _closingAll(false)
{
    int i;
    core_array_init(&_listeners, sizeof(IDEDocumentsListener *));
    _tabs->setOwner(this);
    for (i = 0; i < (int)CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    core_array_init(&_languageCommands, sizeof(const char *));
    for (i = 0; i < IDELanguages::count(); i++) {
        char        id[64];
        const char *added;
        snprintf(id, sizeof id, "file.language.%s", IDELanguages::at(i).id());
        added = commands.add(id, IDELanguages::at(i).name(), UIShortcut(), this).text();
        core_array_append(&_languageCommands, &added);
    }
}

IDEDocuments::~IDEDocuments()
{
    _tabs->setOwner(NULL);
    core_array_fini(&_languageCommands);
    core_array_fini(&_listeners);
}

UIMenu *IDEDocuments::createLanguageMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    size_t  i;
    for (i = 0; i < _languageCommands.count; i++) {
        menu->addCommand(*CORE_ARRAY_AT(&_languageCommands, const char *, i));
    }
    return menu;
}

int IDEDocuments::languageOf(UICommandId id) const
{
    size_t i;
    for (i = 0; i < _languageCommands.count; i++) {
        if (id == *CORE_ARRAY_AT(&_languageCommands, const char *, i)) {
            return (int)i;
        }
    }
    return -1;
}

/* ---- Documents ----------------------------------------------------------- */

IDEEditorPage *IDEDocuments::page(int index) const
{
    return static_cast<IDEEditorPage *>(_tabs->page(index));   /* only pages go in */
}

IDEEditorPage *IDEDocuments::current() const
{
    return _tabs->current() >= 0 ? page(_tabs->current()) : NULL;
}

int IDEDocuments::indexOf(IDEEditorPage *page) const
{
    return _tabs->indexOf(page);
}

/* The tab's title, mark and tooltip from the document. */
void IDEDocuments::refreshTab(IDEEditorPage *page)
{
    int index = indexOf(page);
    if (index >= 0) {
        _tabs->setTitle(index, page->title().cStr());
        _tabs->setModified(index, page->isModified());
        _tabs->setDocumentTooltip(index, page->path().cStr());
    }
}

IDEEditorPage *IDEDocuments::newDocument()
{
    return addPage(new IDEEditorPage(++_untitled, &_headers));
}

void IDEDocuments::setSettingsSource(const IDEEditorSettingsSource *source)
{
    int i;
    _settings = source;
    for (i = 0; i < count(); i++) {
        page(i)->setSettingsSource(source);
    }
}

void IDEDocuments::applySettings()
{
    int i;
    for (i = 0; i < count(); i++) {
        page(i)->applySettings();
    }
}

IDEEditorPage *IDEDocuments::addPage(IDEEditorPage *page, bool focus)
{
    page->setSettingsSource(_settings);
    page->setAnalysisListener(this);
    _tabs->addDocument(page, page->title().cStr(), focus);
    notify(OPENED, page);
    page->editor()->addContextCommands(GUTTER_COMMANDS, (int)CORE_ARRAY_COUNT(GUTTER_COMMANDS),
                                       UICodeEditor::CONTEXT_GUTTER, true);
    return page;
}

void IDEDocuments::addListener(IDEDocumentsListener *listener)
{
    *(IDEDocumentsListener **)core_array_push(&_listeners) = listener;
}

void IDEDocuments::removeListener(IDEDocumentsListener *listener)
{
    size_t i;
    for (i = 0; i < _listeners.count; i++) {
        if (*CORE_ARRAY_AT(&_listeners, IDEDocumentsListener *, i) == listener) {
            core_array_remove(&_listeners, i);
            return;
        }
    }
}

void IDEDocuments::notify(Event event, IDEEditorPage *page)
{
    size_t i;
    for (i = 0; i < _listeners.count; i++) {
        IDEDocumentsListener *l = *CORE_ARRAY_AT(&_listeners, IDEDocumentsListener *, i);
        switch (event) {
        case OPENED: l->documentOpened(page); break;
        case CLOSING: l->documentClosing(page); break;
        case JUMPING: l->aboutToJump(); break;
        case SHOWN: l->documentShown(page); break;
        case ANALYZED: l->documentAnalyzed(page); break;
        }
    }
}

void IDEDocuments::tell(const char *what, const char *path, const CoreError &err)
{
    char text[CORE_ERROR_MESSAGE_MAX + 512];
    snprintf(text, sizeof text, "%s %s: %s", what, path, err.message);
    UIMessageBox::show(_dialogsOver, "RIDE51", text, UI_MESSAGE_OK);
}

IDEEditorPage *IDEDocuments::open(const char *path, bool focus)
{
    IDEEditorPage *page;
    CoreStrBuf     full;
    CoreError      err;
    CoreStatus     status;
    int            i;

    core_strbuf_init(&full);
    core_strbuf_append_cstr(&full, path);
    core_path_normalize(&full);
    for (i = 0; i < count(); i++) {
        if (this->page(i)->path().equals(core_strbuf_cstr(&full))) {
            _tabs->setCurrent(i, focus);
            core_strbuf_fini(&full);
            return this->page(i);
        }
    }
    page = new IDEEditorPage(0, &_headers);
    status = page->load(core_strbuf_cstr(&full), CORE_TEXT_UTF8, &err);
    if (status == CORE_STATUS_PARSE_ERROR) {
        IDEEncodingDialog ask(IDEEncodingDialog::OPEN,
                              "The file is not UTF-8. Which encoding does it use?",
                              CORE_TEXT_CP437);
        status = ask.exec(_dialogsOver) == UI_COMMAND_OK
                     ? page->load(core_strbuf_cstr(&full), ask.encoding(), &err)
                     : CORE_STATUS_CANCELLED;
    }
    if (status != CORE_STATUS_OK) {
        if (status != CORE_STATUS_CANCELLED) {
            tell("Cannot open", core_strbuf_cstr(&full), err);
        }
        delete page;
        core_strbuf_fini(&full);
        return NULL;
    }
    addPage(page, focus);
    refreshTab(page);
    if (page->format().mixed_eol) {
        char text[512];
        snprintf(text, sizeof text,
                 "%s mixes line endings. It will be saved with %s, the most common.",
                 page->title().cStr(), core_text_eol_name(page->format().eol));
        UIMessageBox::show(_dialogsOver, "Line endings", text, UI_MESSAGE_OK);
    }
    core_strbuf_fini(&full);
    return page;
}

/* Writes `page` to `path`, after telling of characters its encoding lacks. */
bool IDEDocuments::write(IDEEditorPage *page, const char *path)
{
    const UIString &text = page->editor()->text();
    size_t          lost = IDETextFile::unmappable(core_str_make(text.cStr(), text.length()),
                                                   page->format().encoding);
    CoreError       err;

    if (page->path().equals(path) && page->diskState() == IDEEditorPage::DISK_CHANGED) {
        char ask[512];
        snprintf(ask, sizeof ask, "%s has changed on the disk. Save it anyway, replacing it?",
                 page->title().cStr());
        if (UIMessageBox::show(_dialogsOver, "Save", ask, UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
            return false;
        }
    }
    if (lost > 0) {
        char ask[256];
        snprintf(ask, sizeof ask,
                 "%lu characters cannot be written in %s and would become '?'. Save anyway?",
                 (unsigned long)lost, core_text_encoding_name(page->format().encoding));
        if (UIMessageBox::show(_dialogsOver, "Save", ask, UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
            return false;
        }
    }
    bool renamed = !page->path().equals(path);
    if (page->saveAs(path, &err) != CORE_STATUS_OK) {
        tell("Cannot save", path, err);
        return false;
    }
    refreshTab(page);
    if (renamed && page == current()) {
        notify(SHOWN, page);
    }
    return true;
}

bool IDEDocuments::save(IDEEditorPage *page)
{
    if (!page) {
        return false;
    }
    return page->hasPath() ? write(page, page->path().cStr()) : saveAs(page);
}

bool IDEDocuments::saveAs(IDEEditorPage *page)
{
    UIString path;
    if (!page || !choosePath(true, page->title().cStr(), &path)) {
        return false;
    }
    return write(page, path.cStr());
}

bool IDEDocuments::saveAll()
{
    bool all = true;
    int  i;
    for (i = 0; i < count(); i++) {
        if (page(i)->isModified()) {
            all = save(page(i)) && all;
        }
    }
    return all;
}

/* The tabs left show one after another as each closes: only the last is told (the recent
 * files would take every one). */
bool IDEDocuments::closeAll()
{
    bool all = true;
    _closingAll = true;
    while (count() > 0 && all) {
        all = _tabs->close(count() - 1);
    }
    _closingAll = false;
    notify(SHOWN, current());
    return all;
}

size_t IDEDocuments::under(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    if (n == 0 || strncmp(path, dir, n) != 0 ||
        (path[n] != '\0' && !core_path_is_separator(path[n]))) {
        return 0;
    }
    return n;
}

void IDEDocuments::filesMoved(const char *from, const char *to)
{
    int i;
    for (i = 0; i < count(); i++) {
        IDEEditorPage *p = page(i);
        size_t         n = p->hasPath() ? under(p->path().cStr(), from) : 0;
        if (n > 0) {
            CoreStrBuf moved;
            core_strbuf_init(&moved);
            core_strbuf_append_fmt(&moved, "%s%s", to, p->path().cStr() + n);
            p->moved(core_strbuf_cstr(&moved));
            core_strbuf_fini(&moved);
            refreshTab(p);
        }
    }
}

void IDEDocuments::filesRemoved(const char *path)
{
    int i;
    for (i = count() - 1; i >= 0; i--) {
        IDEEditorPage *p = page(i);
        if (p->hasPath() && under(p->path().cStr(), path) > 0) {
            notify(CLOSING, p);
            _tabs->remove(i);
        }
    }
}

bool IDEDocuments::hasChangesUnder(const char *path) const
{
    int i;
    for (i = 0; i < count(); i++) {
        IDEEditorPage *p = page(i);
        if (p->hasPath() && p->isModified() && under(p->path().cStr(), path) > 0) {
            return true;
        }
    }
    return false;
}

/* ---- Files changed outside (D-081) --------------------------------------------- */

bool IDEDocuments::checkFile(IDEEditorPage *page, bool mayClose)
{
    char      text[512];
    CoreError err;
    switch (page->diskState()) {
    case IDEEditorPage::DISK_SAME:
        break;
    case IDEEditorPage::DISK_GONE:
        if (!page->isModified() && mayClose) {   /* IntelliJ's: its editor closes */
            notify(CLOSING, page);
            _tabs->remove(indexOf(page));
            return false;
        }
        page->keepDisk();   /* kept with its changes: saving writes it again */
        break;
    case IDEEditorPage::DISK_CHANGED:
        if (page->isModified()) {
            _tabs->setCurrent(indexOf(page));
            snprintf(text, sizeof text,
                     "%s has changed on the disk and has changes here. Load the file's "
                     "(the changes here are lost)?",
                     page->title().cStr());
            if (UIMessageBox::show(_dialogsOver, "File changed", text, UI_MESSAGE_YES_NO) !=
                UI_COMMAND_YES) {
                page->keepDisk();
                break;
            }
        }
        if (page->reload(&err) != CORE_STATUS_OK) {
            page->keepDisk();
            tell("Cannot reload", page->path().cStr(), err);
        }
        refreshTab(page);
        break;
    }
    return true;
}

void IDEDocuments::checkFiles()
{
    if (_checking) {
        return;
    }
    _checking = true;
    for (int i = count() - 1; i >= 0; i--) {   /* from the end: a page may close */
        if (i < count()) {
            checkFile(page(i), true);
        }
    }
    _checking = false;
}

bool IDEDocuments::choosePath(bool forSaving, const char *suggested, UIString *out)
{
    UIFileDialog dialog(forSaving ? UIFileDialog::MODE_SAVE : UIFileDialog::MODE_OPEN,
                        forSaving ? "Save as" : "Open");
    IDEEditorPage *shown = current();

    CoreStrBuf     sources;
    core_strbuf_init(&sources);
    IDELanguages::allPatterns(&sources);   /* the files the editor knows */
    dialog.addFilter("Supported files", core_strbuf_cstr(&sources), false);
    core_strbuf_fini(&sources);
    dialog.addFilter("All files", "*");
    if (forSaving && shown && shown->hasPath()) {   /* Save as: beside the file */
        CoreStr dir = core_path_parent(core_str_from_cstr(shown->path().cStr()));
        UIString d(dir.ptr, dir.len);
        dialog.setDirectory(d.cStr());
    }
    if (forSaving && suggested) {
        dialog.setFileName(suggested);
    }
    if (dialog.exec(_dialogsOver) != UI_COMMAND_OK) {
        return false;
    }
    *out = dialog.path();
    return true;
}

/* ---- Tabs ---------------------------------------------------------------- */

bool IDEDocuments::documentCanClose(UIDocumentTabs *tabs, UIWidget *widget)
{
    IDEEditorPage *page = static_cast<IDEEditorPage *>(widget);
    char           ask[512];
    UICommandId    answer;
    bool           closes = true;

    CORE_UNUSED(tabs);
    if (page->isModified()) {
        _tabs->setCurrent(indexOf(page));
        snprintf(ask, sizeof ask, "Save the changes to %s?", page->title().cStr());
        answer = UIMessageBox::show(_dialogsOver, "Close", ask, UI_MESSAGE_YES_NO_CANCEL);
        closes = answer == UI_COMMAND_YES ? save(page) : answer == UI_COMMAND_NO;
    }
    if (closes) {
        notify(CLOSING, page);
    }
    return closes;
}

void IDEDocuments::aboutToJump()
{
    notify(JUMPING, NULL);
}

void IDEDocuments::documentChanged(UIDocumentTabs *tabs, UIWidget *page)
{
    CORE_UNUSED(tabs);
    refreshTab(static_cast<IDEEditorPage *>(page));
}

/* IntelliJ's synchronization on a tab's activation; a removed file's document stays while
 * the tabs are changing (checkFiles closes it). */
void IDEDocuments::documentShown(UIDocumentTabs *tabs, UIWidget *page)
{
    IDEEditorPage *p = static_cast<IDEEditorPage *>(page);
    CORE_UNUSED(tabs);
    if (_closingAll) {
        return;   /* closeAll tells the last one */
    }
    if (p != NULL && !_checking) {
        _checking = true;
        checkFile(p, false);
        _checking = false;
    }
    notify(SHOWN, p);
}

/* ---- Commands ------------------------------------------------------------ */

void IDEDocuments::runOpen()
{
    UIString path;
    if (choosePath(false, NULL, &path)) {
        open(path.cStr());
    }
}

void IDEDocuments::runEolLf()
{
    current()->setLineEnding(CORE_EOL_LF);
}

void IDEDocuments::runEolCrlf()
{
    current()->setLineEnding(CORE_EOL_CRLF);
}

void IDEDocuments::runEolCr()
{
    current()->setLineEnding(CORE_EOL_CR);
}

/* Reload reads the file again in the chosen encoding (its changes are
 * lost: asked first); Convert keeps the text for saving in it. */
void IDEDocuments::changeEncoding()
{
    IDEEditorPage    *page = current();
    IDEEncodingDialog ask(IDEEncodingDialog::CHANGE,
                          "Reload reads the file again in this encoding; Convert saves the "
                          "text in it.",
                          page->format().encoding);
    UICommandId answer = ask.exec(_dialogsOver);
    CoreError   err;

    if (answer == IDE_COMMAND_ENCODING_CONVERT) {
        page->setEncoding(ask.encoding());
    } else if (answer == IDE_COMMAND_ENCODING_RELOAD && page->hasPath()) {
        if (page->isModified() &&
            UIMessageBox::show(_dialogsOver, "Reload", "Reloading loses the changes. Go on?",
                               UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
            return;
        }
        if (page->load(page->path().cStr(), ask.encoding(), &err) != CORE_STATUS_OK) {
            tell("Cannot reload", page->path().cStr(), err);
        }
        refreshTab(page);
    }
}

void IDEDocuments::runFind()
{
    current()->findBar()->open(false);
}

void IDEDocuments::runReplace()
{
    current()->findBar()->open(true);
}

/* F3 with nothing to find yet opens the bar. */
void IDEDocuments::runFindNext()
{
    UIFindBar *bar = current()->findBar();
    if (!bar->search().active()) {
        bar->open(false);
    } else {
        bar->findNext();
    }
}

void IDEDocuments::runFindPrevious()
{
    UIFindBar *bar = current()->findBar();
    if (!bar->search().active()) {
        bar->open(false);
    } else {
        bar->findPrevious();
    }
}

void IDEDocuments::runGoToLine()
{
    UICodeEditor    *editor = current()->editor();
    UITextPos        at = editor->cursor();
    UIGoToLineDialog ask(at.line + 1, editor->editor().column(at) + 1, editor->lineCount());

    if (ask.exec(_dialogsOver) == UI_COMMAND_OK) {
        aboutToJump();
        editor->goTo(ask.line() - 1, ask.column() - 1);
        editor->setFocus();
    }
}

/* VS Code's Open Containing Folder: the current file's folder in the desktop's file manager. */
void IDEDocuments::runOpenFolder()
{
    CoreStr   dir = core_path_parent(core_str_from_cstr(current()->path().cStr()));
    UIString  folder(dir.ptr, dir.len);
    CoreError err;
    core_error_clear(&err);
    if (plat_shell_open(folder.cStr(), &err) != CORE_STATUS_OK) {
        tell("Cannot open the folder of", current()->path().cStr(), err);
    }
}

const IDEDocuments::Command *IDEDocuments::find(UICommandId id)
{
    int i;
    for (i = 0; i < (int)CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDEDocuments::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c ? (this->*c->enabled)() : languageOf(id) >= 0 && hasCurrent();
}

bool IDEDocuments::commandChecked(UICommandId id)
{
    const Command *c = find(id);
    int            language = languageOf(id);
    if (!current()) {
        return false;
    }
    if (language >= 0) {
        return &current()->language() == &IDELanguages::at(language);
    }
    if (c && c->setting != NULL) {
        return settingOn(c->setting);
    }
    return c && c->eol != NO_EOL && current()->format().eol == c->eol;
}

void IDEDocuments::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    int            language = languageOf(id);
    if (c && (this->*c->enabled)()) {
        _toggling = c->setting;
        (this->*c->run)();
    } else if (language >= 0 && current()) {
        current()->setLanguage(IDELanguages::at(language), true);
    }
}

/* ---- The gutter's options ----------------------------------------------------- */

bool IDEDocuments::hasLineNotes() const
{
    return hasIdeSettings() && current() != NULL && current()->hasLineNotes();
}

/* The IDE's value of Editor setting `key` (the Editor category is the IDE's only). */
bool IDEDocuments::settingOn(const char *key) const
{
    IDEResolvedConfig c;
    IDEEditorLayers::resolve(_ideSettings, NULL, NULL, IDE_EDITOR_ORIGIN_COUNT, &c);
    return c.flag(key);
}

void IDEDocuments::runToggleSetting()
{
    _ideSettings->settings().setFlag(_toggling, !settingOn(_toggling));
    applySettings();
}
