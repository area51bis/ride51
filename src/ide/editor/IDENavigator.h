/*
 * ide/editor/IDENavigator.h - Going to the declarations of names and back
 * (04 §2 Navigation, D-047), as IntelliJ's Navigate commands:
 *
 *   search.declaration (Ctrl+B, and Ctrl+click in the editor): the
 *     declaration of the name at the cursor, from the document's analysis
 *     (its own declarations and its includes'), or else from the other
 *     open documents. A name declared in several places (a prototype and
 *     its body, a method in its class and outside it) goes to its
 *     definition first (the body, IntelliJ's), and from one of them to the
 *     next: from the body to the prototype. A function the document sees
 *     only declared (in a header) has its body looked for in the other
 *     open documents, then in the sources the build compiles
 *     (IDEEditorPage::definitionsElsewhere). Its file is opened if needed.
 *   search.fileStructure (Ctrl+F12, IntelliJ's File Structure): picks a
 *     declaration of the current document by typing part of its name
 *     (UIPickDialog).
 *   search.symbol (Ctrl+Alt+Shift+N, IntelliJ's Go to Symbol): the same
 *     over the open documents and the project: the sources the build
 *     compiles and what they include (IDEHeaders::indexes), read as the
 *     current document's language reads them, or, with none open, as the
 *     first source of the build's.
 *   search.file (Ctrl+Shift+N, IntelliJ's Go to File): picks a file of the
 *     project (IDEProject::files; without one, of the open documents) by
 *     typing part of its name, and opens it.
 *   search.recentFiles (Ctrl+E, IntelliJ's Recent Files, D-081): the same
 *     over the files shown last (IDERecentFiles), the most recent first,
 *     but the current one; those no longer on the disk are left out.
 *   search.back (Ctrl+Alt+Left), search.forward (Ctrl+Alt+Right): the
 *     places left by those jumps, by Go to line and by going to a
 *     diagnostic, as a browser's history (MAX_HISTORY places).
 *
 * When there is nothing to go to, a tooltip at the cursor says so.
 *
 * Limits: only open documents, what they include and, for a function's
 * body, the sources the build compiles are searched (no project index yet:
 * 04 §3 "workspace index"); history entries of a
 * document closed without a file are dropped.
 * Ownership: owns its history; not the documents. Thread-safety: UI
 * thread only.
 */
#ifndef IDE_EDITOR_NAVIGATOR_H
#define IDE_EDITOR_NAVIGATOR_H

#include "ide/editor/IDEDocuments.h"
#include "ide/editor/IDERecentFiles.h"
#include "ide/workspace/IDEWorkspace.h"

class IDENavigator : public UICommandHandler, public IDEDeclarationNavigator,
                     public IDEDocumentsListener {
public:
    enum { MAX_HISTORY = 100, MAX_FILES = 20000 };

    IDENavigator(IDEDocuments *documents, UICommandTable &commands, UIWidget *dialogsOver);
    virtual ~IDENavigator();
    /* Whose project's files Go to file offers and where the recent files are kept (not
     * owned; NULL: the open documents', kept nowhere). */
    void setWorkspace(IDEWorkspace *workspace);
    const IDERecentFiles &recentFiles() const { return _recent; }

    /* Remembers where the current document's cursor is, before a jump. */
    void remember();
    /* Goes to `at` in `page` (an open document), the place left remembered (the Structure
     * panel's jumps). */
    void goTo(IDEEditorPage *page, UITextPos at);
    bool canGoBack() const;
    bool canGoForward() const;
    void goBack();
    void goForward();
    int  historyCount() const { return (int)_history.count; }

    /* IDEDeclarationNavigator: Ctrl+click on a name. */
    virtual void goToDeclaration(IDEEditorPage *page, UITextPos at);
    virtual bool hasDeclaration(IDEEditorPage *page, UITextPos at);

    /* IDEDocumentsListener */
    virtual void documentOpened(IDEEditorPage *page);
    virtual void documentClosing(IDEEditorPage *page);
    virtual void aboutToJump() { remember(); }

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);

private:
    struct Place;
    struct Command;
    static const Command COMMANDS[];

    IDEDocuments *_documents;
    IDEWorkspace *_workspace;
    IDERecentFiles _recent;
    UIWidget     *_dialogsOver;
    CoreArray     _history;   /* Place* */
    int           _at;        /* the place shown while going back and forth; -1: none */

    Place *here() const;
    bool   show(const Place &place);
    void   push(Place *place);
    void   tell(IDEEditorPage *page, const char *text);
    static const Command *find(UICommandId id);

    void runDeclaration();
    void runFileStructure();
    void runSymbol();
    void projectIndexes(CoreArray *out);
    /* A document with names, or a project to read. */
    bool canSearchSymbols() const
    {
        return hasAnalysis() || (_workspace != NULL && _workspace->project() != NULL);
    }
    void runFile();
    void runRecentFiles();
    /* Picks one of `files` (absolute) and opens it. */
    void pickFile(const char *title, const UIStringList &files);
    /* Picks one of `items` (each at its place: `places`) and goes there. */
    void pick(const char *title, const UICompletions &items, const CoreArray &places);
    void runBack() { goBack(); }
    void runForward() { goForward(); }
    bool hasCurrent() const { return _documents->current() != NULL; }
    bool always() const { return true; }
    bool hasAnalysis() const;
    bool backEnabled() const { return canGoBack(); }
    bool forwardEnabled() const { return canGoForward(); }
};

#endif /* IDE_EDITOR_NAVIGATOR_H */
