#include "ide/editor/IDEEditorPage.h"

#include "core/path.h"
#include "ide/editor/IDETextFile.h"
#include "plat/fs.h"
#include "ui/UIScreen.h"
#include "ui/text/UINameMatch.h"

#include <stdio.h>
#include <string.h>

IDEDeclarationNavigator::~IDEDeclarationNavigator()
{
}

IDEWordDocumentation::~IDEWordDocumentation()
{
}

IDEValueSource::~IDEValueSource()
{
}

IDEAnalysisListener::~IDEAnalysisListener()
{
}

IDEEditorPage::IDEEditorPage(int number, IDEHeaders *headers)
    : _editor(new UICodeEditor()), _findBar(new UIFindBar(_editor)),
      _language(&IDELanguages::plainText()), _languageChosen(false), _number(number),
      _formatChanged(false), _headers(headers), _analysis(NULL), _analyzeTimer(this),
      _notesTimer(this), _navigator(NULL), _words(NULL), _values(NULL), _analysisListener(NULL),
      _settings(NULL), _strip(UICodeEditor::STRIP_NONE), _finalNewline(false), _showNotes(true),
      _onDisk(false), _diskSize(0), _diskTime(0)
{
    _format.encoding = CORE_TEXT_UTF8;
    _format.bom = false;
    _format.eol = CORE_EOL_LF;
    _format.mixed_eol = false;
    addChild(_findBar);
    addChild(_editor);
    applySettings();
}

IDEEditorPage::~IDEEditorPage()
{
    _editor->setNames(NULL);
    _editor->setAssist(NULL);
    delete _analysis;
}

UIString IDEEditorPage::title() const
{
    char untitled[32];
    if (hasPath()) {
        CoreStr name = core_path_filename(core_str_from_cstr(_path.cStr()));
        return UIString(name.ptr, name.len);
    }
    snprintf(untitled, sizeof untitled, "Untitled-%d", _number);
    return UIString(untitled);
}

void IDEEditorPage::setLineEnding(CoreLineEnding eol)
{
    if (eol != _format.eol || _format.mixed_eol) {
        _format.eol = eol;
        _format.mixed_eol = false;
        _formatChanged = true;
        notify(UI_NOTIFY_CHANGED);
    }
}

void IDEEditorPage::setEncoding(CoreTextEncoding encoding)
{
    if (encoding != _format.encoding) {
        _format.encoding = encoding;
        _format.bom = false;
        _formatChanged = true;
        notify(UI_NOTIFY_CHANGED);
    }
}

void IDEEditorPage::setLanguage(const IDELanguageService &language, bool chosen)
{
    _language = &language;
    _languageChosen = _languageChosen || chosen;
    _editor->setLexer(language.lexer());
    _editor->setFolder(language.folder());
    _editor->setNames(NULL);
    _editor->setLineNotes(NULL);
    _editor->setProblems(NULL);
    _editor->setInserts(NULL);
    delete _analysis;
    _analysis = language.createAnalysis();
    _editor->setAssist(_analysis ? this : NULL);
    applySettings();
    analyzeNow();
    annotateNow();
}

bool IDEEditorPage::updateLanguage()
{
    const IDELanguageService &language = _headers ? _headers->languageOf(_path.cStr())
                                                  : IDELanguages::forFile(_path.cStr());
    if (_languageChosen || &language == _language) {
        return false;
    }
    setLanguage(language, false);
    return true;
}

/* ---- Settings (04 §2) ------------------------------------------------------ */

void IDEEditorPage::setSettingsSource(const IDEEditorSettingsSource *source)
{
    _settings = source;
    applySettings();
}

void IDEEditorPage::applySettings()
{
    static const struct {
        const char               *value;
        UICodeEditor::StripSpaces strip;
    } STRIPS[] = {
        { "none", UICodeEditor::STRIP_NONE },
        { "modified", UICodeEditor::STRIP_CHANGED },
        { "all", UICodeEditor::STRIP_ALL },
    };
    IDEResolvedConfig c;
    const char       *strip;
    size_t            i;

    if (_settings) {
        _settings->editorSettings(_language->id(), &c);
    } else {
        IDEEditorLayers::resolve(NULL, NULL, _language->id(), IDE_EDITOR_ORIGIN_COUNT, &c);
    }
    _editor->setTabWidth(c.number("editor.tabSize"));
    _editor->setIndentWidth(c.number("editor.indent"));
    _editor->setIndentWithTabs(c.flag("editor.useTabs"));
    _editor->setAutoIndent(c.flag("editor.autoIndent"));
    _editor->setShowLineNumbers(c.flag("editor.lineNumbers"));
    _editor->setShowWhitespaces(c.flag("editor.whitespaces"));
    _editor->setShowIndentGuides(c.flag("editor.indentGuides"));
    _editor->setRightMargin(c.flag("editor.rightMarginGuide") ? c.number("editor.rightMargin")
                                                               : 0);
    _editor->setHighlightMatchedBrace(c.flag("editor.matchedBrace"));
    _editor->setShowFoldingOutline(c.flag("editor.foldingOutline"));
    strip = c.string("editor.stripTrailingSpaces");
    for (i = 0; i < CORE_ARRAY_COUNT(STRIPS); i++) {
        if (strcmp(STRIPS[i].value, strip) == 0) {
            _strip = STRIPS[i].strip;
        }
    }
    _finalNewline = c.flag("editor.ensureNewline");
    _showNotes = c.flag("editor.tstates");
    showNotes();
}

/* The language's notes of the lines in the gutter (Z51's T-states), unless hidden. */
void IDEEditorPage::showNotes()
{
    _editor->setLineNotes(_showNotes && _analysis ? _analysis->lineNotes() : NULL);
}

bool IDEEditorPage::hasLineNotes() const
{
    return _analysis != NULL && _analysis->lineNotes() != NULL;
}

/* ---- Analysis ------------------------------------------------------------ */

void IDEEditorPage::lines(CoreArray *out) const
{
    const UITextBuffer &buffer = _editor->buffer();
    core_array_reserve(out, (size_t)buffer.lineCount());
    for (int i = 0; i < buffer.lineCount(); i++) {
        CoreStr line = buffer.line(i);
        core_array_append(out, &line);
    }
}

void IDEEditorPage::analyzeNow()
{
    CoreArray text;
    _analyzeTimer.stop();
    if (!_analysis) {
        return;
    }
    core_array_init(&text, sizeof(CoreStr));
    lines(&text);
    _analysis->analyze(CORE_ARRAY_DATA(&text, CoreStr), (int)text.count, _path.cStr(), _headers);
    core_array_fini(&text);
    _editor->setNames(_analysis);
    _editor->setProblems(_analysis->problems());
    _editor->setInserts(_analysis->inserts());
    if (_analysisListener != NULL) {
        _analysisListener->analyzed(this);
    }
}

void IDEEditorPage::annotateNow()
{
    CoreArray text;
    _notesTimer.stop();
    if (!_analysis) {
        return;
    }
    core_array_init(&text, sizeof(CoreStr));
    lines(&text);
    _analysis->annotate(CORE_ARRAY_DATA(&text, CoreStr), (int)text.count, _path.cStr(),
                        _headers);
    core_array_fini(&text);
    showNotes();
}

/* ---- Assistance (D-047) ------------------------------------------------- */

const IDEDocumentAnalysis *IDEEditorPage::ask(UITextPos at, CoreArray *tokens,
                                              IDEAssistPoint *point)
{
    if (!_analysis) {
        return NULL;
    }
    if (_analyzeTimer.active()) {
        analyzeNow();
    }
    _editor->lineTokens(at.line, tokens);
    point->line = at.line;
    point->column = at.column;
    point->text = _editor->buffer().line(at.line);
    point->tokens = CORE_ARRAY_DATA(tokens, UIToken);
    point->tokenCount = (int)tokens->count;
    return _analysis;
}

void IDEEditorPage::complete(UITextPos at, UICompletions *out)
{
    CoreArray                  tokens;
    IDEAssistPoint             point;
    const IDEDocumentAnalysis *a;

    core_array_init(&tokens, sizeof(UIToken));
    out->clear();
    a = ask(at, &tokens, &point);
    if (a) {
        a->complete(point, out);
    }
    core_array_fini(&tokens);
}

/* The analysis's signature of the call at `at`; else, of a call it knows nothing of (Z51's
 * built-in functions), the word documentation's (D-090). */
bool IDEEditorPage::signature(UITextPos at, UITooltipContent *out, int *open)
{
    CoreArray                  tokens;
    IDEAssistPoint             point;
    const IDEDocumentAnalysis *a;
    bool                       found = false;
    CoreStr                    name;
    int                        commas;

    core_array_init(&tokens, sizeof(UIToken));
    a = ask(at, &tokens, &point);
    if (a) {
        found = a->signatureAt(point, out, open);
        if (!found && _words != NULL && a->callAt(point, &name, &commas, open)) {
            found = _words->signatureOf(this, name, commas, out);
        }
    }
    core_array_fini(&tokens);
    return found;
}

/* The analysis's description of the name at `point` (its bytes [begin, end) of its text); the
 * word documentation's (the help's books: D-090) of a word it knows nothing of, or its text
 * where the analysis has none (a library's function declared without a comment). */
bool IDEEditorPage::describePoint(const IDEDocumentAnalysis *a, const IDEAssistPoint &point,
                                  int begin, int end, UITooltipContent *out)
{
    bool found = a != NULL && a->describeAt(point, out);
    if ((!found || out->text.empty()) && _words != NULL && begin < end) {
        if (!found) {
            out->clear();
        }
        found = _words->describeWord(this,
                                     core_str_make(point.text.ptr + begin, (size_t)(end - begin)),
                                     begin > 0 ? point.text.ptr[begin - 1] : 0, out) ||
                found;
    }
    return found;
}

bool IDEEditorPage::describe(UITextPos at, UITooltipContent *out)
{
    CoreArray                  tokens;
    IDEAssistPoint             point;
    const IDEDocumentAnalysis *a;
    bool                       found;
    int                        begin = 0, end = 0;

    core_array_init(&tokens, sizeof(UIToken));
    a = ask(at, &tokens, &point);
    if (!_editor->nameAt(at, &begin, &end)) {
        begin = end = 0;
    }
    point.text = _editor->buffer().line(at.line);
    found = describePoint(a, point, begin, end, out);
    core_array_fini(&tokens);
    return found;
}

/* As describe(), for a name of the text an #include puts in after `line` (D-121). */
bool IDEEditorPage::describeInserted(int line, CoreStr text, const UIToken *tokens, int count,
                                     int column, UITooltipContent *out)
{
    CoreArray                  own;
    IDEAssistPoint             point;
    const IDEDocumentAnalysis *a;
    int                        end = column;

    core_array_init(&own, sizeof(UIToken));
    a = ask(uiTextPos(line, column), &own, &point);
    core_array_fini(&own);
    point.text = text;
    point.tokens = tokens;
    point.tokenCount = count;
    while (end < (int)text.len && UINameMatch::isNameByte(text.ptr[end])) {
        end++;
    }
    return describePoint(a, point, column, end, out);
}

void IDEEditorPage::declarationsAt(UITextPos at, CoreArray *out)
{
    CoreArray                  tokens;
    IDEAssistPoint             point;
    const IDEDocumentAnalysis *a;

    core_array_init(&tokens, sizeof(UIToken));
    a = ask(at, &tokens, &point);
    if (a) {
        a->declarationsAt(point, out);
    }
    core_array_fini(&tokens);
}

bool IDEEditorPage::includeAt(UITextPos at, UIString *path)
{
    CoreArray                  tokens;
    IDEAssistPoint             point;
    const IDEDocumentAnalysis *a;
    bool                       found = false;

    core_array_init(&tokens, sizeof(UIToken));
    a = ask(at, &tokens, &point);
    if (a) {
        found = a->includeAt(point, _path.cStr(), _headers, path);
    }
    core_array_fini(&tokens);
    return found;
}

void IDEEditorPage::definitionsElsewhere(CoreStr name, CoreArray *out)
{
    if (_analysis != NULL && hasPath()) {
        _analysis->definitionsElsewhere(name, path().cStr(), _headers, out);
    }
}

void IDEEditorPage::indexesElsewhere(CoreArray *out)
{
    if (_analysis != NULL && hasPath()) {
        _analysis->projectIndexes(path().cStr(), _headers, false, out);
    }
}

void IDEEditorPage::goToDeclaration(UITextPos at)
{
    if (_navigator) {
        _navigator->goToDeclaration(this, at);
    }
}

bool IDEEditorPage::hasDeclaration(UITextPos at)
{
    return _navigator && _navigator->hasDeclaration(this, at);
}

UIWidget *IDEEditorPage::valueView(const char *expression)
{
    return _values != NULL ? _values->valueView(expression) : NULL;
}

void IDEEditorPage::reanalyze(const IDELanguageService *before)
{
    if (_language == before) {
        analyzeNow();
        annotateNow();
    }
}

void IDEEditorPage::onTimer(UITimer &timer)
{
    if (&timer == &_notesTimer) {
        annotateNow();
    } else {
        analyzeNow();
    }
}

/* The user changed the text: analyse it once they stop. */
bool IDEEditorPage::onNotify(const UINotification &n)
{
    UIScreen *s = screen();
    if (n.source == _editor && n.kind == UI_NOTIFY_CHANGED && _analysis && s) {
        _analyzeTimer.start(s->loop(), ANALYSIS_DELAY_MS, false);
        _notesTimer.start(s->loop(), NOTES_DELAY_MS, false);
    }
    return UIWidget::onNotify(n);
}

bool IDEEditorPage::isModified() const
{
    return _formatChanged || _editor->isModified();
}

CoreStatus IDEEditorPage::load(const char *path, CoreTextEncoding encoding, CoreError *err)
{
    CoreStrBuf     text;
    CoreTextFormat format;
    CoreStatus     status;

    core_strbuf_init(&text);
    status = IDETextFile::read(path, encoding, &text, &format, err);
    if (status == CORE_STATUS_OK) {
        const IDELanguageService *before = _language;
        _editor->setText(core_strbuf_cstr(&text));
        _path.set(path);
        updateLanguage();
        reanalyze(before);
        _format = format;
        _formatChanged = false;
        _editor->markUnchanged();
        keepDisk();
    }
    core_strbuf_fini(&text);
    return status;
}

/* ---- The file on the disk (D-081) ------------------------------------------------ */

void IDEEditorPage::keepDisk()
{
    PlatFileInfo info;
    _onDisk = hasPath() && plat_file_info(_path.cStr(), &info, NULL) == CORE_STATUS_OK;
    _diskSize = _onDisk ? info.size : 0;
    _diskTime = _onDisk ? info.mtime_ns : 0;
}

IDEEditorPage::DiskState IDEEditorPage::diskState() const
{
    PlatFileInfo info;
    if (!_onDisk) {
        return DISK_SAME;   /* new, or already gone when last seen */
    }
    if (plat_file_info(_path.cStr(), &info, NULL) != CORE_STATUS_OK || info.is_dir) {
        return DISK_GONE;
    }
    return info.size != _diskSize || info.mtime_ns != _diskTime ? DISK_CHANGED : DISK_SAME;
}

/* The position of byte `offset` of `text` (lines broken by '\n'). */
static UITextPos positionOf(const UIString &text, size_t offset)
{
    const char *s = text.cStr();
    int         line = 0;
    size_t      start = 0;
    for (size_t i = 0; i < offset; i++) {
        if (s[i] == '\n') {
            line++;
            start = i + 1;
        }
    }
    return uiTextPos(line, (int)(offset - start));
}

void IDEEditorPage::replaceDiffering(CoreStr text)
{
    const UIString &old = _editor->text();
    const char     *o = old.cStr();
    size_t          oldLen = old.length(), a = 0, b = 0;
    while (a < oldLen && a < text.len && o[a] == text.ptr[a]) {
        a++;
    }
    if (a == oldLen && a == text.len) {
        return;   /* the same text */
    }
    while (b < oldLen - a && b < text.len - a && o[oldLen - 1 - b] == text.ptr[text.len - 1 - b]) {
        b++;
    }
    _editor->replaceRange(positionOf(old, a), positionOf(old, oldLen - b), text.ptr + a,
                          text.len - a - b);
}

CoreStatus IDEEditorPage::reload(CoreError *err)
{
    CoreStrBuf     text;
    CoreTextFormat format;
    CoreStatus     status;

    core_strbuf_init(&text);
    status = IDETextFile::read(_path.cStr(), _format.encoding, &text, &format, err);
    if (status == CORE_STATUS_OK) {
        replaceDiffering(core_strbuf_view(&text));
        _format = format;
        _formatChanged = false;
        _editor->markSaved();
        _editor->markUnchanged();
        keepDisk();
    }
    core_strbuf_fini(&text);
    return status;
}

void IDEEditorPage::moved(const char *path)
{
    const IDELanguageService *before = _language;
    _path.set(path);
    updateLanguage();
    reanalyze(before);
    keepDisk();
}

CoreStatus IDEEditorPage::saveAs(const char *path, CoreError *err)
{
    CoreStatus status;

    _editor->cleanUpForSave(_strip, _finalNewline);
    const UIString &text = _editor->text();
    status = IDETextFile::write(path, core_str_make(text.cStr(), text.length()), _format, err);
    if (status == CORE_STATUS_OK) {
        const IDELanguageService *before = _language;
        bool                      renamed = !_path.equals(path);
        _path.set(path);
        updateLanguage();
        if (renamed) {
            reanalyze(before);   /* its includes are found from where it is */
        }
        _format.mixed_eol = false;
        _formatChanged = false;
        _editor->markSaved();
        _editor->markUnchanged();
        keepDisk();
    }
    return status;
}

/* The find bar on top while open, the editor below. */
void IDEEditorPage::layout()
{
    int bar = _findBar->visible() ? _findBar->preferredSize().h : 0;
    _findBar->setRect(UIRect(0, 0, rect().w, bar));
    _editor->setRect(UIRect(0, bar, rect().w, CORE_MAX(rect().h - bar, 0)));
}
