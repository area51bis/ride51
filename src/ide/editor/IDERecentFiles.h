/*
 * ide/editor/IDERecentFiles.h - The files shown last in the editor (D-081), the most recent
 * first, as IntelliJ's Recent Files (Ctrl+E, IDENavigator's search.recentFiles) lists them.
 *
 * A file goes first each time its document is shown (opened, chosen in the tabs, saved under a
 * new name); MAX_FILES are kept. They are the user's state (IDEWorkspaceState): an open
 * project's in its .ride51/workspace.json ("recentFiles", relative to the project's directory
 * when inside it), the loose files' in the IDE's loose state file; opening or closing a project
 * shows its own.
 *
 * Ownership: owns its list; not the documents or the workspace. Thread-safety: UI thread only.
 */
#ifndef IDE_EDITOR_RECENT_FILES_H
#define IDE_EDITOR_RECENT_FILES_H

#include "ide/editor/IDEDocuments.h"
#include "ide/workspace/IDEWorkspace.h"
#include "ui/UIStringList.h"

class IDERecentFiles : public IDEDocumentsListener, public IDEWorkspaceState {
public:
    enum { MAX_FILES = 50 };   /* IntelliJ's "Recent files limit" */

    explicit IDERecentFiles(IDEDocuments *documents);
    virtual ~IDERecentFiles();
    /* Where the list is kept (not owned; NULL: nowhere). */
    void setWorkspace(IDEWorkspace *workspace);

    /* The files (absolute), the most recent first. */
    int             count() const { return _files.count(); }
    const UIString &at(int index) const { return _files.at(index); }
    /* `path` (absolute) becomes the most recent; the list is saved when it changed. */
    void            add(const char *path);

    /* IDEDocumentsListener */
    virtual void documentShown(IDEEditorPage *page);

    /* IDEWorkspaceState */
    virtual void readWorkspaceState(const CoreJsonValue *root, const char *dir);
    virtual void writeWorkspaceState(CoreJsonWriter *w, const char *dir) const;

private:
    IDEDocuments *_documents;
    IDEWorkspace *_workspace;
    UIStringList  _files;

    IDERecentFiles(const IDERecentFiles &);
    IDERecentFiles &operator=(const IDERecentFiles &);
};

#endif /* IDE_EDITOR_RECENT_FILES_H */
