/*
 * ide/editor/IDEDocuments.h - The documents of the IDE (04, D-035): new,
 * open, save, save as, save all, close, the file properties (encoding,
 * line endings), and searching in the current one (its find bar, go to
 * line), on the document tabs of the application.
 *
 * Each document is an IDEEditorPage in a tab. The tab shows the file name,
 * a '*' while it has changes to save, and the full path as its tooltip.
 * Closing a document with changes asks whether to save them (Yes, No,
 * Cancel); so does closeAll, which the application calls before quitting.
 *
 * Opening: a file already open is shown; a file that is not UTF-8 asks for
 * its encoding (IDEEncodingDialog); mixed line endings are told (they are
 * saved with the most common one). Saving: in the document's encoding and
 * line endings; characters the encoding cannot hold are told before, and
 * the user may cancel.
 *
 * Files changed outside (D-081, IntelliJ's synchronization): checkFiles()
 * looks at every document's file (the application calls it when its window
 * gets the focus; file.reloadAll, Ctrl+Alt+Y, IntelliJ's Reload All from
 * Disk, too) and showing a document looks at its own: a document without
 * changes is read again (IDEEditorPage::reload: one step to undo), one
 * with changes asks whether to load the file's (IntelliJ's Load File
 * System Changes or Keep Memory Changes); a document without changes whose
 * file was removed closes, one with changes stays. Saving over a file
 * changed outside since it was read asks first.
 *
 * Commands (in the command table given; one definition each, ui-map.md):
 * file.new (Ctrl+N), file.open (Ctrl+O), file.save (Ctrl+S), file.saveAs
 * (Ctrl+Shift+S), file.saveAll, file.reloadAll (Ctrl+Alt+Y), file.encoding,
 * file.eol.lf, file.eol.crlf, file.eol.cr (checked: the current
 * document's), file.language.<id> (one per language, checked: the current
 * document's); search.find (Ctrl+F),
 * search.replace (Ctrl+R), search.findNext (F3), search.findPrevious
 * (Shift+F3) on the current document's find bar, search.goToLine (Ctrl+G).
 * Closing is the standard ui.document.close (UIDocumentTabs).
 *
 * Listeners (IDEDocumentsListener: the navigator, the debugger, the
 * builder) hear of documents opened and closing, of the current one, and
 * of the cursor about to jump (Go to line).
 *
 * Every document takes its editor's settings from one source
 * (setSettingsSource: the workspace's); applySettings() applies them
 * again to all (the IDE's or the project's changed).
 *
 * Dialogs (file chooser, questions) show centred over `dialogsOver`.
 * Limits: no autosave or recovery yet (04 §1); a new document is UTF-8 with
 * LF.
 * Ownership: owns nothing but its state; the tabs own the pages.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_EDITOR_DOCUMENTS_H
#define IDE_EDITOR_DOCUMENTS_H

#include "ide/editor/IDEEditorPage.h"
#include "ui/UICommandTable.h"
#include "ui/UIMenu.h"
#include "ui/dock/UIDocumentTabs.h"

/* Told when a document comes and goes (IDENavigator, IDEDebugger), and when
 * one is analysed again (the Structure panel); each does nothing unless
 * overridden. */
class IDEDocumentsListener {
public:
    virtual ~IDEDocumentsListener();
    virtual void documentOpened(IDEEditorPage *page);
    /* `page` is about to close (it is deleted after). */
    virtual void documentClosing(IDEEditorPage *page);
    /* The cursor is about to jump away from where it is (Go to line, a
     * diagnostic): where it was is worth going back to. */
    virtual void aboutToJump();
    /* `page` became the current document (NULL: none), or the current
     * one was saved under another name. */
    virtual void documentShown(IDEEditorPage *page);
    /* `page`'s text was analysed again (its declarations may have changed). */
    virtual void documentAnalyzed(IDEEditorPage *page);
};

class IDEDocuments : public UIDocumentTabsOwner, public UICommandHandler,
                     private IDEAnalysisListener {
public:
    IDEDocuments(UIDocumentTabs *tabs, UICommandTable &commands, UIWidget *dialogsOver);
    virtual ~IDEDocuments();

    UIDocumentTabs *tabs() const { return _tabs; }
    int             count() const { return _tabs->count(); }
    IDEEditorPage  *page(int index) const;
    /* The document shown, or NULL. */
    IDEEditorPage  *current() const;

    IDEEditorPage *newDocument();
    /* Opens `path` (or shows it if open); asks for the encoding if it is
     * not UTF-8. NULL if it could not be opened or the user cancelled. The
     * focus goes to it unless `focus` is false (the debugger's stops). */
    IDEEditorPage *open(const char *path, bool focus = true);
    /* Saves to its path (Save as for a new document); false if not saved. */
    bool           save(IDEEditorPage *page);
    /* Asks for a path and saves there. */
    bool           saveAs(IDEEditorPage *page);
    bool           saveAll();
    /* Closes every document, asking about changes; false if the user
     * cancelled (some documents may have closed). */
    bool           closeAll();
    /* The file or directory `from` was moved to `to` (the Project panel):
     * the documents of the files it was or held follow it. */
    void           filesMoved(const char *from, const char *to);
    /* The file or directory `path` was deleted: the documents of the
     * files it was or held close, without asking. */
    void           filesRemoved(const char *path);
    /* Whether a document of `path` (or of a file under it) has changes. */
    bool           hasChangesUnder(const char *path) const;
    /* Every document's file changed or removed outside (see above). */
    void           checkFiles();

    /* Who hears of documents coming and going (not owned), in the order
     * added; removed before it goes. */
    void           addListener(IDEDocumentsListener *listener);
    void           removeListener(IDEDocumentsListener *listener);
    /* The index of `page` among the documents, or -1. */
    int            indexOf(IDEEditorPage *page) const;
    /* Tells the listeners the cursor is about to jump (see there). */
    void           aboutToJump();

    /* Where the documents' editor settings come from (not owned; NULL: the built-in
     * defaults), for those open and those to come. */
    void           setSettingsSource(const IDEEditorSettingsSource *source);
    /* Applies the settings again to every document (they changed). */
    void           applySettings();
    /* The IDE's own editor settings (not owned; NULL: none), where the gutter's options
     * (Show line numbers, Show T-states: Settings ▸ Editor's) are turned on and off. */
    void           setIdeSettings(IDEEditorLayers *ide) { _ideSettings = ide; }

    /* What the documents include, read once for all (D-046); the IDE
     * gives it the include directories. */
    IDEHeaders    &headers() { return _headers; }

    /* A menu (owned by the caller) with one checked command per language,
     * "file.language.<id>", that colours the current document as it. */
    UIMenu        *createLanguageMenu(const char *label);

    /* The file chooser (Open, Save as); a test may replace it. Returns
     * false if cancelled, the path in `out` otherwise. */
    virtual bool choosePath(bool forSaving, const char *suggested, UIString *out);

    /* UIDocumentTabsOwner */
    virtual bool documentCanClose(UIDocumentTabs *tabs, UIWidget *page);
    virtual void documentChanged(UIDocumentTabs *tabs, UIWidget *page);
    virtual void documentShown(UIDocumentTabs *tabs, UIWidget *page);

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    virtual bool commandChecked(UICommandId id);
    virtual void commandExecute(UICommandId id);

private:
    struct Command;
    static const Command COMMANDS[];

    UIDocumentTabs *_tabs;
    IDEHeaders      _headers;
    CoreArray       _listeners;   /* IDEDocumentsListener * */
    UIWidget       *_dialogsOver;
    const IDEEditorSettingsSource *_settings;
    IDEEditorLayers               *_ideSettings;
    const char                    *_toggling;   /* the setting of the option running */
    CoreArray       _languageCommands;   /* const char *: the table's ids, per language */
    int             _untitled;   /* number of the last new document */
    bool            _checking;   /* checkFiles running (its questions may show documents) */
    bool            _closingAll;   /* closeAll running: the documents shown are not told */

    enum Event { OPENED, CLOSING, JUMPING, SHOWN, ANALYZED };
    virtual void analyzed(IDEEditorPage *page) { notify(ANALYZED, page); }
    void notify(Event event, IDEEditorPage *page);
    /* Shows `page` in a new tab and tells the listeners. */
    IDEEditorPage *addPage(IDEEditorPage *page, bool focus = true);
    void refreshTab(IDEEditorPage *page);
    /* The length of `dir` if `path` is `dir` or under it, else 0. */
    static size_t under(const char *path, const char *dir);
    /* Tells something went wrong with `path`. */
    void tell(const char *what, const char *path, const CoreError &err);
    bool write(IDEEditorPage *page, const char *path);
    void changeEncoding();
    /* `page`'s file changed or removed outside (see above): false when the page closed. */
    bool checkFile(IDEEditorPage *page, bool mayClose);
    static const Command *find(UICommandId id);
    /* The language a "file.language.*" command chooses, or -1. */
    int                   languageOf(UICommandId id) const;

    /* Command actions and conditions. */
    void runNew() { newDocument(); }
    void runOpen();
    void runSave() { save(current()); }
    void runSaveAs() { saveAs(current()); }
    void runSaveAll() { saveAll(); }
    void runReloadAll() { checkFiles(); }
    void runEncoding() { changeEncoding(); }
    void runEolLf();
    void runEolCrlf();
    void runEolCr();
    void runFind();
    void runReplace();
    void runFindNext();
    void runFindPrevious();
    void runGoToLine();
    void runOpenFolder();
    bool hasFile() const { return current() != NULL && current()->hasPath(); }
    bool always() const { return true; }
    bool hasCurrent() const { return current() != NULL; }
    bool hasIdeSettings() const { return _ideSettings != NULL; }
    bool hasLineNotes() const;
    bool settingOn(const char *key) const;
    void runToggleSetting();
};

#endif /* IDE_EDITOR_DOCUMENTS_H */
