/*
 * ide/editor/IDEFindInFiles.h - Find and Replace in files (D-072;
 * IntelliJ's Edit ▸ Find ▸ Find in Files, Ctrl+Shift+F, and Replace in
 * Files, Ctrl+Shift+R).
 *
 * search.findInFiles asks what to find (IDEFindInFilesDialog: the text,
 * Match case, Words, Regex as the find bar has them, where: the open
 * project's sources and resources, or a directory and what is below it,
 * and the files' names: "*.c;*.h"); the hits go to the Find panel, a
 * line per file ("src/main.c: 3") and one per hit under it ("  12: the
 * line"); Enter or a double click on a hit opens its file there, the hit
 * selected. Open documents are searched as they are in the editor (their
 * changes too), the others as their files are (UTF-8, else CP437).
 * search.replaceInFiles asks also what replaces it ($0-$9 with a regular
 * expression, as the find bar's Replace); Replace all asks first ("12
 * occurrences in 3 files"), then replaces in the open documents (each
 * one undoable, as Replace all in a document) and in the files of the
 * others, which are written keeping their encoding and line endings.
 * Hidden files and folders, and a project's build and dist directories,
 * are not searched; nor a file over MAX_FILE_BYTES.
 * Ownership: owns its hits; the dock area owns the panel. Thread-safety:
 * UI thread only.
 */
#ifndef IDE_EDITOR_FIND_IN_FILES_H
#define IDE_EDITOR_FIND_IN_FILES_H

#include "ide/build/IDEOutputPanel.h"
#include "ide/editor/IDEDocuments.h"
#include "ui/dock/UIDockArea.h"
#include "ui/text/UITextSearch.h"

class IDEWorkspace;

/* What to find, and where. */
struct IDEFindQuery {
    UIString            text;
    UITextSearchOptions options;
    UIString            dir;    /* where to look ("": the open project's sources and resources) */
    UIString            mask;   /* the files' names, ';' between ("" or "*": every file) */

    IDEFindQuery() { options.matchCase = options.wholeWords = options.regex = false; }
};

/* A place the text is: its file, line and columns [column, end) (bytes, from 0). */
struct IDEFindHit {
    UIString path;
    int      line;
    int      column, end;
};

class IDEFindInFiles : public UICommandHandler, private IDEDiagnosticNavigator {
public:
    enum { MAX_FILE_BYTES = 4 << 20, MAX_HITS = 10000 };

    IDEFindInFiles(IDEDocuments *documents, IDEWorkspace *workspace, UIDockArea *dock,
                   UICommandTable &commands);
    virtual ~IDEFindInFiles();

    IDEOutputPanel   *panel() const { return _panel; }
    int               hitCount() const { return (int)_hits.count; }
    const IDEFindHit &hit(int i) const;

    /* Finds `query` (the panel shows the hits); false with `why` when it cannot (a bad
     * regular expression, no place to look). */
    bool find(const IDEFindQuery &query, UIString *why);
    /* Replaces every hit of `query` by `with` (find() first); how many. */
    int  replaceAll(const IDEFindQuery &query, const char *with, UIString *why);
    /* Opens hit `i`'s file there, the hit selected. */
    void showHit(int i);

    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);

protected:
    /* What to find (and, `replace`, what replaces it; `query` holds the last one); false
     * if cancelled. Virtual so tests answer. */
    virtual bool askQuery(bool replace, IDEFindQuery *query, UIString *with);
    virtual bool confirm(const char *text);
    virtual void tell(const char *text);

private:
    IDEDocuments   *_documents;
    IDEWorkspace   *_workspace;
    UIDockArea     *_dock;
    IDEOutputPanel *_panel;
    CoreArray       _hits;   /* IDEFindHit* */
    IDEFindQuery    _last;
    UIString        _lastWith;

    void clearHits();
    /* The files `query` names, absolute and sorted, into `out`. */
    void listFiles(const IDEFindQuery &query, UIStringList *out) const;
    /* The text of `path`: its open document's, else its file's (and its format). */
    IDEEditorPage *openPage(const char *path) const;
    void           searchFile(UITextSearch &search, const char *path);
    int            replaceIn(UITextSearch &search, const char *path, const char *with,
                             UIString *why);
    virtual void   showDiagnostic(int index) { showHit(index); }
};

#endif /* IDE_EDITOR_FIND_IN_FILES_H */
