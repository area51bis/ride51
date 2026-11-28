/*
 * ide/build/IDEProblemsPanel.h - The Problems panel (D-044): the
 * diagnostics of the last build as a tree, as IntelliJ shows them: one
 * node per file ("hello.c: 1 error, 2 warnings"), its diagnostics below
 * in the order they came ("13: Error E1011: Symbol 'x' has not been
 * declared", with the severity's icon), and the notes of each below it.
 * Diagnostics that name no file (a linker's) go under "Without a file".
 *
 * Enter or a double-click on a diagnostic or a note asks the navigator to
 * show it (its file opened at its line).
 *
 * Limits: the last build only; no filters or sorting yet.
 * Ownership: the panel owns its tree. Thread-safety: UI thread only.
 */
#ifndef IDE_BUILD_PROBLEMS_PANEL_H
#define IDE_BUILD_PROBLEMS_PANEL_H

#include "ide/build/IDEDiagnosticNavigator.h"
#include "ide/build/IDEDiagnostics.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UITreeView.h"

class IDEProblemsPanel : public UIDockPanel {
public:
    explicit IDEProblemsPanel(IDEDiagnosticNavigator *navigator);

    UITreeView *tree() const { return _tree; }

    /* Shows the diagnostics of `parser`. */
    void setDiagnostics(const IDEDiagnosticParser &parser);
    void clear() { _tree->clear(); }
    /* The node of diagnostic `index`, or NULL. */
    UITreeNode *nodeOf(int index) const;
    /* Selects diagnostic `index` and brings it into view. */
    void        select(int index);

    virtual bool onNotify(const UINotification &n);

private:
    UITreeView             *_tree;
    IDEDiagnosticNavigator *_navigator;

    static int diagnosticOf(const UITreeNode *node);
};

#endif /* IDE_BUILD_PROBLEMS_PANEL_H */
