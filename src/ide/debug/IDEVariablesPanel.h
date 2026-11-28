/*
 * ide/debug/IDEVariablesPanel.h - The Variables section of the Debug panel (08 §1,
 * IntelliJ's Variables view): in the frame chosen of the call stack (the
 * one where the program stopped by default), the parameters and locals of
 * its function, then those of each block inside it down to the one it is
 * in, then the globals (a group, expanded at first), from the program's
 * types and variables (IDESymbols::variables). How each is shown and
 * opened: IDEValuePanel.
 *
 *     sum = {byte} 3
 *   > ship = {Ship} {x: 1.5, kind: ghost, hp: 9}
 *   v Globals
 *       score = {word} 1200
 *     > p = {*Ship} 8027h (ship)
 *     > text = {char *} 0022h "hi"
 *
 * Ownership: owns its tree. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_VARIABLES_PANEL_H
#define IDE_DEBUG_VARIABLES_PANEL_H

#include "ide/debug/IDEValuePanel.h"

class IDEVariablesPanel : public IDEValuePanel {
public:
    IDEVariablesPanel();
    /* Whether the program has variables to show (the stop is in a function of them, or it
     * has globals). */
    bool hasVariables(const IDEDebugSession &session) const;

protected:
    virtual void        addRoots();
    virtual void        addGroupParts(int group);
    virtual const char *emptyText() const { return "No variables here."; }
};

#endif /* IDE_DEBUG_VARIABLES_PANEL_H */
