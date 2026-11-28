#include "ide/editor/IDEFindInFiles.h"

#include "core/path.h"
#include "ide/editor/IDETextFile.h"
#include "ide/workspace/IDEWorkspace.h"
#include "plat/fs.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UICheckBox.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIRadioGroup.h"
#include "ui/widgets/UITextButton.h"
#include "ui/widgets/UITextInput.h"

#include <stdio.h>
#include <string.h>

#define CMD_BROWSE "search.inFiles.browse"

enum { FIELD_CHARS = 44, TEXT_MAX = 1024, LINE_SHOWN = 160 };

/* ---- The dialog ----------------------------------------------------------------- */

/*   Find:          [                              ]
 *   Replace with:  [                              ]   (Replace in files)
 *   [ ] Match case  [ ] Words  [ ] Regex
 *   (o) The project's sources and resources
 *   ( ) Directory: [/home/me/game                 ] [Browse...]
 *   File names:    [*.c;*.h                       ]
 *                                        [Find] [Cancel] */
class IDEFindInFilesDialog : public UIDialog {
public:
    IDEFindInFilesDialog(bool replace, bool project, const IDEFindQuery &q, const char *with)
        : UIDialog(replace ? "Replace in files" : "Find in files"),
          _find(new UITextInput(TEXT_MAX)), _with(replace ? new UITextInput(TEXT_MAX) : NULL),
          _case(new UICheckBox("Match &case")), _words(new UICheckBox("&Words")),
          _regex(new UICheckBox("Re&gex")), _where(new UIRadioGroup()),
          _dir(new UITextInput(TEXT_MAX)), _mask(new UITextInput(TEXT_MAX))
    {
        UIGrid *grid = new UIGrid();
        UIBox  *options = new UIBox(UI_HORIZONTAL);
        UIBox  *dir = new UIBox(UI_HORIZONTAL);
        _find->setTextSize(FIELD_CHARS, 1);
        _find->setText(q.text.cStr());
        grid->addRow(new UILabel("&Find:", _find), _find);
        if (_with) {
            _with->setTextSize(FIELD_CHARS, 1);
            _with->setText(with);
            grid->addRow(new UILabel("&Replace with:", _with), _with);
        }
        _case->setState(q.options.matchCase ? UI_CHECK_ON : UI_CHECK_OFF);
        _words->setState(q.options.wholeWords ? UI_CHECK_ON : UI_CHECK_OFF);
        _regex->setState(q.options.regex ? UI_CHECK_ON : UI_CHECK_OFF);
        options->add(_case);
        options->add(_words);
        options->add(_regex);
        grid->add(options, grid->rowCount(), 1);
        _where->addOption("The &project's sources and resources");
        _where->addOption("&Directory and below it:");
        _where->setSelected(project && q.dir.empty() ? 0 : 1);
        _where->option(0)->setEnabled(project);
        grid->add(_where, grid->rowCount(), 1);
        _dir->setTextSize(FIELD_CHARS, 1);
        _dir->setText(q.dir.cStr());
        dir->add(_dir, 1);
        dir->add(new UITextButton("&Browse...", CMD_BROWSE));
        grid->add(dir, grid->rowCount(), 1);
        _mask->setTextSize(FIELD_CHARS, 1);
        _mask->setText(q.mask.empty() ? "*" : q.mask.cStr());
        grid->addRow(new UILabel("File &names:", _mask), _mask);
        grid->setColumnStretch(1, 1);
        add(grid);
        addButton(new UIButton(replace ? "Replace &all" : "Find", UI_COMMAND_OK))
            ->setDefault(true);
        addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
        setInitialFocus(_find);
    }

    void query(IDEFindQuery *q, UIString *with) const
    {
        q->text = _find->text();
        q->options.matchCase = _case->checked();
        q->options.wholeWords = _words->checked();
        q->options.regex = _regex->checked();
        q->dir.set(_where->selected() == 0 ? "" : _dir->text().cStr());
        q->mask = _mask->text();
        if (_with) {
            *with = _with->text();
        }
    }

    virtual bool onNotify(const UINotification &n)
    {
        if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_BROWSE)) {
            UIFileDialog chooser(UIFileDialog::MODE_FOLDER, "Directory to search");
            if (!_dir->text().empty()) {
                chooser.setDirectory(_dir->text().cStr());
            }
            if (chooser.exec(this) == UI_COMMAND_OK) {
                _dir->setText(chooser.path().cStr());
                _where->setSelected(1);
            }
            return true;
        }
        return UIDialog::onNotify(n);
    }

private:
    UITextInput  *_find, *_with;
    UICheckBox   *_case, *_words, *_regex;
    UIRadioGroup *_where;
    UITextInput  *_dir, *_mask;
};

/* ---- Files --------------------------------------------------------------------- */

static const struct {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
} COMMANDS[] = {
    { "search.findInFiles", "Find in fi&les...", 'f', PLAT_MOD_CTRL | PLAT_MOD_SHIFT },
    { "search.replaceInFiles", "Replace in f&iles...", 'r', PLAT_MOD_CTRL | PLAT_MOD_SHIFT },
};

IDEFindInFiles::IDEFindInFiles(IDEDocuments *documents, IDEWorkspace *workspace,
                               UIDockArea *dock, UICommandTable &commands)
    : _documents(documents), _workspace(workspace), _dock(dock),
      _panel(new IDEOutputPanel(this, "find", "Fi&nd"))
{
    size_t i;
    core_array_init(&_hits, sizeof(IDEFindHit *));
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    _panel->setShownByDefault(false);
    _dock->addPanel(_panel);
}

IDEFindInFiles::~IDEFindInFiles()
{
    clearHits();
    core_array_fini(&_hits);
}

const IDEFindHit &IDEFindInFiles::hit(int i) const
{
    return **CORE_ARRAY_AT(&_hits, IDEFindHit *, (size_t)i);
}

void IDEFindInFiles::clearHits()
{
    size_t i;
    for (i = 0; i < _hits.count; i++) {
        delete *CORE_ARRAY_AT(&_hits, IDEFindHit *, i);
    }
    core_array_clear(&_hits);
}

void IDEFindInFiles::listFiles(const IDEFindQuery &query, UIStringList *out) const
{
    const IDEProject *project = _workspace->project();
    const char       *mask = query.mask.equals("*") ? "" : query.mask.cStr();
    UIStringList      none;
    out->clear();
    if (!query.dir.empty()) {
        ideListTree(query.dir.cStr(), mask, none, MAX_HITS, out);
    } else if (project) {
        project->files(mask, MAX_HITS, out);
    }
}

IDEEditorPage *IDEFindInFiles::openPage(const char *path) const
{
    int i;
    for (i = 0; i < _documents->count(); i++) {
        if (_documents->page(i)->hasPath() && _documents->page(i)->path().equals(path)) {
            return _documents->page(i);
        }
    }
    return NULL;
}

/* The text of a file not open: UTF-8, else CP437; false if it is too large or unreadable. */
static bool readText(const char *path, UITextBuffer *buffer, CoreTextFormat *format)
{
    CoreStrBuf   text;
    PlatFileInfo info;
    bool         ok;
    if (plat_file_info(path, &info, NULL) != CORE_STATUS_OK ||
        info.size > IDEFindInFiles::MAX_FILE_BYTES) {
        return false;
    }
    core_strbuf_init(&text);
    ok = IDETextFile::read(path, CORE_TEXT_UTF8, &text, format, NULL) == CORE_STATUS_OK;
    if (!ok) {
        core_strbuf_clear(&text);
        ok = IDETextFile::read(path, CORE_TEXT_CP437, &text, format, NULL) == CORE_STATUS_OK;
    }
    if (ok) {
        buffer->setText(text.data ? text.data : "", text.len);
    }
    core_strbuf_fini(&text);
    return ok;
}

void IDEFindInFiles::searchFile(UITextSearch &search, const char *path)
{
    IDEEditorPage  *page = openPage(path);
    UITextBuffer    own;
    CoreTextFormat  format;
    const UITextBuffer *buffer = page ? &page->editor()->buffer() : &own;
    CoreArray       columns;
    int             line, k;

    if (!page && !readText(path, &own, &format)) {
        return;
    }
    core_array_init(&columns, sizeof(int));
    for (line = 0; line < buffer->lineCount() && _hits.count < MAX_HITS; line++) {
        core_array_clear(&columns);
        search.matchesInLine(buffer->line(line), &columns);
        for (k = 0; k + 1 < (int)columns.count; k += 2) {
            IDEFindHit *h = new IDEFindHit;
            h->path.set(path);
            h->line = line;
            h->column = *CORE_ARRAY_AT(&columns, int, (size_t)k);
            h->end = *CORE_ARRAY_AT(&columns, int, (size_t)k + 1);
            core_array_append(&_hits, &h);
        }
    }
    core_array_fini(&columns);
}

/* The panel: a line per file, one per hit under it (its line's text). */
bool IDEFindInFiles::find(const IDEFindQuery &query, UIString *why)
{
    UITextSearch search;
    UIStringList list;
    CoreError    err;
    CoreStrBuf   line;
    int          i, files = 0;
    IDEOutputView *view = _panel->view();

    clearHits();
    view->clear();
    core_error_clear(&err);
    if (!search.setPattern(query.text.cStr(), query.text.length(), query.options, &err)) {
        why->set(query.text.empty() ? "Nothing to find" : err.message);
        return false;
    }
    if (query.dir.empty() && !_workspace->project()) {
        why->set("No project open: choose a directory");
        return false;
    }
    listFiles(query, &list);
    for (i = 0; i < list.count(); i++) {
        searchFile(search, list.at(i).cStr());
    }
    core_strbuf_init(&line);
    for (i = 0; i < (int)_hits.count; i++) {
        const IDEFindHit &h = hit(i);
        IDEEditorPage    *page;
        UITextBuffer      own;
        CoreTextFormat    format;
        const UITextBuffer *buffer;
        if (i == 0 || !hit(i - 1).path.equals(h.path.cStr())) {
            int n = 1;
            while (i + n < (int)_hits.count && hit(i + n).path.equals(h.path.cStr())) {
                n++;
            }
            core_strbuf_clear(&line);
            core_strbuf_append_fmt(&line, "%s: %d", h.path.cStr(), n);
            view->addLine(core_strbuf_view(&line), IDE_SEVERITY_INFO, -1);
            files++;
        }
        page = openPage(h.path.cStr());
        buffer = page ? &page->editor()->buffer() : &own;
        if (!page) {
            readText(h.path.cStr(), &own, &format);
        }
        core_strbuf_clear(&line);
        if (h.line < buffer->lineCount()) {
            CoreStr text = buffer->line(h.line);
            core_strbuf_append_fmt(&line, "  %d: %.*s", h.line + 1,
                                   (int)CORE_MIN(text.len, (size_t)LINE_SHOWN), text.ptr);
        }
        view->addLine(core_strbuf_view(&line), IDE_SEVERITY_NONE, i);
    }
    core_strbuf_clear(&line);
    core_strbuf_append_fmt(&line, "%d found in %d file%s", (int)_hits.count, files,
                           files == 1 ? "" : "s");
    view->addLine(core_strbuf_view(&line), IDE_SEVERITY_NONE, -1);
    core_strbuf_fini(&line);
    _last = query;
    _dock->revealPanel(_panel);
    return true;
}

/* Replaces in one file: its open document's text (undoable), else the file. */
int IDEFindInFiles::replaceIn(UITextSearch &search, const char *path, const char *with,
                              UIString *why)
{
    IDEEditorPage *page = openPage(path);
    UITextBuffer   buffer;
    CoreTextFormat format;
    CoreStrBuf     text;
    CoreArray      columns;
    CoreError      err;
    int            line, k, n = 0;

    if (page) {
        return page->editor()->replaceAll(search, with, strlen(with));
    }
    if (!readText(path, &buffer, &format)) {
        return 0;
    }
    core_strbuf_init(&text);
    core_array_init(&columns, sizeof(int));
    for (line = 0; line < buffer.lineCount(); line++) {
        CoreStr s = buffer.line(line);
        int     at = 0;
        core_array_clear(&columns);
        search.matchesInLine(s, &columns);
        for (k = 0; k + 1 < (int)columns.count; k += 2) {
            int a = *CORE_ARRAY_AT(&columns, int, (size_t)k);
            int b = *CORE_ARRAY_AT(&columns, int, (size_t)k + 1);
            core_strbuf_append(&text, s.ptr + at, (size_t)(a - at));
            search.replacement(s, a, b, with, strlen(with), &text);
            at = b;
            n++;
        }
        core_strbuf_append(&text, s.ptr + at, s.len - (size_t)at);
        if (line + 1 < buffer.lineCount()) {
            core_strbuf_append_char(&text, '\n');
        }
    }
    core_error_clear(&err);
    if (n > 0 && IDETextFile::write(path, core_strbuf_view(&text), format, &err) !=
                     CORE_STATUS_OK) {
        why->set(err.message);
        n = 0;
    }
    core_array_fini(&columns);
    core_strbuf_fini(&text);
    return n;
}

int IDEFindInFiles::replaceAll(const IDEFindQuery &query, const char *with, UIString *why)
{
    UITextSearch search;
    UIStringList done;
    int          i, n = 0;

    if (!find(query, why)) {
        return 0;
    }
    search.setPattern(query.text.cStr(), query.text.length(), query.options, NULL);
    for (i = 0; i < (int)_hits.count; i++) {
        const char *path = hit(i).path.cStr();
        if (done.find(path) < 0) {
            done.add(path);
            n += replaceIn(search, path, with, why);
        }
    }
    _lastWith.set(with);
    return n;
}

void IDEFindInFiles::showHit(int i)
{
    IDEEditorPage *page;
    if (i < 0 || i >= (int)_hits.count) {
        return;
    }
    _documents->aboutToJump();
    page = _documents->open(hit(i).path.cStr());
    if (page) {
        page->editor()->select(uiTextPos(hit(i).line, hit(i).column),
                               uiTextPos(hit(i).line, hit(i).end));
        page->editor()->setFocus();
    }
}

/* ---- Commands ----------------------------------------------------------------- */

bool IDEFindInFiles::askQuery(bool replace, IDEFindQuery *query, UIString *with)
{
    IDEFindInFilesDialog dialog(replace, _workspace->project() != NULL, *query,
                                with->cStr());
    if (dialog.exec(_dock) != UI_COMMAND_OK) {
        return false;
    }
    dialog.query(query, with);
    return true;
}

bool IDEFindInFiles::confirm(const char *text)
{
    return UIMessageBox::show(_dock, "Replace in files", text, UI_MESSAGE_YES_NO) ==
           UI_COMMAND_YES;
}

void IDEFindInFiles::tell(const char *text)
{
    UIMessageBox::show(_dock, "Find in files", text, UI_MESSAGE_OK);
}

bool IDEFindInFiles::commandEnabled(UICommandId id)
{
    CORE_UNUSED(id);
    return true;
}

void IDEFindInFiles::commandExecute(UICommandId id)
{
    bool         replace = id == UICommandId("search.replaceInFiles");
    IDEFindQuery query = _last;
    UIString     with = _lastWith, why;
    IDEEditorPage *page = _documents->current();

    if (query.dir.empty() && !_workspace->project() && page && page->hasPath()) {
        CoreStr dir = core_path_parent(core_str_from_cstr(page->path().cStr()));
        query.dir.set(dir.ptr, dir.len);   /* no project: the current file's directory */
    }
    if (page && page->editor()->editor().hasSelectedText()) {
        CoreStrBuf selected;
        core_strbuf_init(&selected);
        page->editor()->editor().appendSelectedText(&selected);
        if (selected.len > 0 && !memchr(selected.data, '\n', selected.len)) {
            query.text.set(core_strbuf_cstr(&selected));   /* IntelliJ's: the selection */
        }
        core_strbuf_fini(&selected);
    }
    if (!askQuery(replace, &query, &with)) {
        return;
    }
    if (!replace) {
        if (!find(query, &why)) {
            tell(why.cStr());
        }
        return;
    }
    if (!find(query, &why)) {
        tell(why.cStr());
        return;
    }
    {
        char text[160];
        int  files = 0, i;
        for (i = 0; i < (int)_hits.count; i++) {
            files += i == 0 || !hit(i - 1).path.equals(hit(i).path.cStr());
        }
        if (_hits.count == 0) {
            return;
        }
        snprintf(text, sizeof text, "Replace %d occurrence%s in %d file%s?", (int)_hits.count,
                 _hits.count == 1 ? "" : "s", files, files == 1 ? "" : "s");
        if (!confirm(text)) {
            return;
        }
    }
    replaceAll(query, with.cStr(), &why);
    if (!why.empty()) {
        tell(why.cStr());
    }
}
