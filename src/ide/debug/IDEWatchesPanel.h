/*
 * ide/debug/IDEWatchesPanel.h - The Watches section of the Debug panel (08 §1, §6;
 * IntelliJ's Watches, Visual Studio's Watch): expressions (IDEExpression)
 * the user keeps, each evaluated in the frame chosen of the call stack at
 * every stop, shown as Variables shows a value (IDEValuePanel) and opened
 * the same way; one that cannot be evaluated there shows why.
 *
 *   > origin = {Point} {x: 1, y: 2, name: "orig", next: NULL}
 *     counter * 2 = 14
 *     $ax = 1234 (04D2h)
 *     nothere = 'nothere' is not known here
 *
 * The watches stay for the next sessions (the debugger keeps them).
 * Ownership: owns its tree. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_WATCHES_PANEL_H
#define IDE_DEBUG_WATCHES_PANEL_H

#include "ide/debug/IDEValuePanel.h"

class IDEWatchesPanel : public IDEValuePanel {
public:
    IDEWatchesPanel();

    int             count() const { return _watches.count(); }
    const UIString &watch(int i) const { return _watches.at(i); }
    void            add(const char *expression);
    void            set(int i, const char *expression);
    void            remove(int i);
    void            clear() { _watches.clear(); }
    /* The watch of the cursor's line (its root), or -1. */
    int             watchAtCursor() const;

protected:
    virtual void        addRoots();
    virtual const char *emptyText() const { return "No watches. Insert adds one."; }

private:
    UIStringList _watches;
};

#endif /* IDE_DEBUG_WATCHES_PANEL_H */
