/*
 * ide/editor/IDEEditorPage.h - One document of the IDE (04): a code editor
 * (UICodeEditor) and the file it edits, with that file's encoding and line
 * endings (IDETextFile). It is the page of a document tab.
 *
 * A document without a path is new ("Untitled-N") until saved. Changing
 * the line endings or the encoding counts as a change to save. The find
 * bar (UIFindBar) shows above the editor while open.
 *
 * When its language analyses what names mean (C, C++: D-046; Z51), the
 * page keeps that analysis and the editor colors names by it, notes its
 * lines and marks the problems it finds (Z51's compiler's messages): it
 * runs when the text is loaded, the language or the file name changes,
 * and ANALYSIS_DELAY_MS after the user stops changing the text (until
 * then the lines of locals and problems are those of the last analysis).
 * The notes of the lines, slower to make (Z51 compiles the program), are
 * made then too, and NOTES_DELAY_MS after the user stops changing the
 * text; asking for completion or documentation never waits for them. Included files
 * come from `headers` (shared by the documents).
 *
 * With an analysis, the page is the editor's language service
 * (UICodeAssist, D-047): completion and documentation come from it (the
 * text is analysed first if it changed since), and Ctrl+click goes to a
 * declaration through the IDE's navigation (IDEDeclarationNavigator).
 *
 * Its editor's settings (04 §2: the tab size, the indent, the guides...)
 * come from a source (IDEEditorSettingsSource: the IDE's and the open
 * project's, for its language): applied when it is given one, when its
 * language changes, and when told (applySettings). Saving does the code
 * style's save actions first (strip trailing spaces, a line feed at the
 * end: UICodeEditor::cleanUpForSave), as one step to undo; the lines
 * changed are counted from when the file was read or last saved.
 *
 * The file on the disk (D-081): its size and time are kept when it is read
 * or saved, so diskState() tells whether something else changed or removed
 * it since; reload() reads it again in the document's encoding, replacing
 * only the text that differs, as one step to undo (the cursors, the
 * breakpoints and the history stay).
 *
 * Ownership: owns its editor and find bar (children). Thread-safety: UI
 * thread only.
 */
#ifndef IDE_EDITOR_EDITOR_PAGE_H
#define IDE_EDITOR_EDITOR_PAGE_H

#include "core/textcodec.h"
#include "ide/config/IDEEditorLayers.h"
#include "ide/lang/IDELanguages.h"
#include "ui/widgets/UICodeEditor.h"
#include "ide/lang/IDEHeaders.h"
#include "ui/UITimer.h"
#include "ui/widgets/UIFindBar.h"

class IDEEditorPage;

/* The values of the program being debugged (IDEDebugger): an expression's in the frame
 * chosen, as a widget to inspect it (the caller owns it); NULL while it has none (not
 * stopped, not an expression there). */
class IDEValueSource {
public:
    virtual ~IDEValueSource();
    virtual UIWidget *valueView(const char *expression) = 0;
};

/* Told when a page's text was analysed again (IDEDocuments, which tells its listeners). */
class IDEAnalysisListener {
public:
    virtual ~IDEAnalysisListener();
    virtual void analyzed(IDEEditorPage *page) = 0;
};

/* Where Ctrl+click on a name goes (IDENavigator). */
class IDEDeclarationNavigator {
public:
    virtual ~IDEDeclarationNavigator();
    virtual void goToDeclaration(IDEEditorPage *page, UITextPos at) = 0;
    virtual bool hasDeclaration(IDEEditorPage *page, UITextPos at) = 0;
};

/* What documents a word the analysis knows nothing of (the help's books: Z51's keywords, the
 * Z80's instructions, an assembler's directives), for the tooltip (D-090). */
class IDEWordDocumentation {
public:
    virtual ~IDEWordDocumentation();
    /* `word` of `page`'s text (`before`: the character before it, 0 none): its declaration
     * or syntax (code, unless `out` has one: the analysis's), what it is (text), where it is
     * told (footer, after `out`'s); false: nothing (`out` unchanged). */
    virtual bool describeWord(IDEEditorPage *page, CoreStr word, char before,
                              UITooltipContent *out) = 0;
    /* The signature of a call of `name` in `page`'s text, the parameter after `commas` commas
     * emphasized (Parameter info); false: none. */
    virtual bool signatureOf(IDEEditorPage *page, CoreStr name, int commas,
                             UITooltipContent *out) = 0;
};

class IDEEditorPage : public UIWidget, private UITimerClient, private UICodeAssist {
public:
    enum { ANALYSIS_DELAY_MS = 300, NOTES_DELAY_MS = 1000 };

    /* A new document, "Untitled-`number`"; `headers` (not owned, may be
     * NULL) reads what it includes. */
    IDEEditorPage(int number, IDEHeaders *headers);
    virtual ~IDEEditorPage();

    UICodeEditor *editor() const { return _editor; }
    UIFindBar    *findBar() const { return _findBar; }

    bool            hasPath() const { return !_path.empty(); }
    const UIString &path() const { return _path; }
    /* The file name, or "Untitled-N". */
    UIString        title() const;

    const CoreTextFormat &format() const { return _format; }
    void                  setLineEnding(CoreLineEnding eol);
    void                  setEncoding(CoreTextEncoding encoding);

    /* The language its text is colored as. Loading and saving under a new
     * name choose it by the file's name and platform (IDEHeaders::languageOf), unless the
     * user chose one (`chosen`). */
    const IDELanguageService &language() const { return *_language; }
    void                      setLanguage(const IDELanguageService &language, bool chosen);
    /* Chooses it again, unless the user chose one (the project, or its active target, changed
     * its platform); whether it changed. */
    bool                      updateLanguage();

    /* What names mean, or NULL when its language has no analysis. */
    const IDEDocumentAnalysis *analysis() const { return _analysis; }
    /* The declarations the name at `at` refers to (IDESymbolRef), the
     * text analysed first if it changed; valid until the next analysis. */
    void                       declarationsAt(UITextPos at, CoreArray *out);
    /* The file the include at `at` brings in (IDEDocumentAnalysis::includeAt); false: none. */
    bool                       includeAt(UITextPos at, UIString *path);
    /* The definitions with a body named `name` in the other sources its build compiles
     * (IDEDocumentAnalysis::definitionsElsewhere); valid while the headers' cache lives. */
    void                       definitionsElsewhere(CoreStr name, CoreArray *out);
    /* The indexes of the other sources its build compiles, of what they include and of the
     * headers read (IDEDocumentAnalysis::projectIndexes): const IDEFileIndex *. */
    void                       indexesElsewhere(CoreArray *out);
    /* Where Ctrl+click goes (not owned; NULL: nowhere). */
    void setNavigator(IDEDeclarationNavigator *navigator) { _navigator = navigator; }
    /* What documents the words its analysis does not (NULL: none). */
    void setWordDocumentation(IDEWordDocumentation *words) { _words = words; }
    /* Where the tooltip's values come from while debugging (not owned; NULL: none). */
    void setValueSource(IDEValueSource *values) { _values = values; }
    /* Who hears that the text was analysed again (not owned; NULL: nobody). */
    void setAnalysisListener(IDEAnalysisListener *listener) { _analysisListener = listener; }
    /* Where its editor's settings come from (not owned; NULL: the built-in
     * defaults); they apply at once. */
    void setSettingsSource(const IDEEditorSettingsSource *source);
    /* Applies the settings of its language again (they changed). */
    void applySettings();
    /* Whether its language notes the lines in the gutter (Z51's T-states), shown or not. */
    bool hasLineNotes() const;
    /* Analyses the text now (otherwise it waits for the user to stop). */
    void                       analyzeNow();
    bool                       analysisPending() const { return _analyzeTimer.active(); }
    /* Makes the notes of the lines now (otherwise they wait for the user to stop longer). */
    void                       annotateNow();
    bool                       notesPending() const { return _notesTimer.active(); }

    /* Text changed since the last save, or its format. */
    bool isModified() const;

    /* Its file since it was read or saved (or since keepDisk). */
    enum DiskState { DISK_SAME, DISK_CHANGED, DISK_GONE };
    DiskState  diskState() const;
    /* Reads its file again in its encoding (see above); it becomes the save point. On failure
     * nothing changes. */
    CoreStatus reload(CoreError *err);
    /* The file as it is now counts as read (the user keeps the document's text). */
    void       keepDisk();

    /* Reads `path` as `encoding`; on failure nothing changes. */
    CoreStatus load(const char *path, CoreTextEncoding encoding, CoreError *err);
    /* Writes the text to `path` in its format; it becomes the document's
     * path and the save point. */
    CoreStatus saveAs(const char *path, CoreError *err);
    /* Its file was moved to `path` (renamed in the Project panel): the
     * document's path follows it, the text is left as it is. */
    void       moved(const char *path);

    virtual void layout();
    virtual bool onNotify(const UINotification &n);

private:
    /* The notes into the gutter, or none while hidden. */
    void showNotes();

    UICodeEditor  *_editor;
    UIFindBar     *_findBar;
    UIString       _path;
    const IDELanguageService *_language;
    bool           _languageChosen;
    CoreTextFormat _format;
    int            _number;
    bool           _formatChanged;
    IDEHeaders              *_headers;
    IDEDocumentAnalysis     *_analysis;
    UITimer                  _analyzeTimer;
    UITimer                  _notesTimer;
    IDEDeclarationNavigator *_navigator;
    IDEWordDocumentation    *_words;
    IDEValueSource          *_values;
    IDEAnalysisListener     *_analysisListener;
    const IDEEditorSettingsSource *_settings;
    UICodeEditor::StripSpaces      _strip;          /* the save actions */
    bool                           _finalNewline;
    bool                           _showNotes;   /* editor.tstates */
    bool                           _onDisk;      /* its file, when read or saved: */
    uint64_t                       _diskSize;
    int64_t                        _diskTime;

    virtual void onTimer(UITimer &timer);
    /* The text's lines (CoreStr) into `out`. */
    void         lines(CoreArray *out) const;
    /* The analysis up to date, or NULL; `at` as it asks: its line and
     * that line's tokens (kept in `tokens`). */
    const IDEDocumentAnalysis *ask(UITextPos at, CoreArray *tokens, IDEAssistPoint *point);
    bool describePoint(const IDEDocumentAnalysis *a, const IDEAssistPoint &point, int begin,
                       int end, UITooltipContent *out);

    /* UICodeAssist */
    virtual void complete(UITextPos at, UICompletions *out);
    virtual bool describe(UITextPos at, UITooltipContent *out);
    virtual bool describeInserted(int line, CoreStr text, const UIToken *tokens, int count,
                                  int column, UITooltipContent *out);
    virtual bool signature(UITextPos at, UITooltipContent *out, int *open);
    virtual void goToDeclaration(UITextPos at);
    virtual bool hasDeclaration(UITextPos at);
    virtual UIWidget *valueView(const char *expression);
    /* After the text or its name changed under `before` (its language
     * then): analyses it, unless choosing the language already did. */
    void         reanalyze(const IDELanguageService *before);
    /* The text becomes `text` by replacing only what differs, as one step to undo. */
    void         replaceDiffering(CoreStr text);
};

#endif /* IDE_EDITOR_EDITOR_PAGE_H */
