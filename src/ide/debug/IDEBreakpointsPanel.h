/*
 * ide/debug/IDEBreakpointsPanel.h - The debugger's Breakpoints panel (08
 * §4; Visual Studio's Breakpoints window, IntelliJ's View Breakpoints):
 * every breakpoint, where it is and whether it is on.
 *
 *   ● rec.c:7     05BD:0037, when n == 1, hit 1 time
 *   ○ rec.c:12    disabled
 *   ● main_+1Bh   05BD:0078
 *   ● counter     2 bytes at 05D2:0020, written, hit count >= 3
 *   ● port 61h    in
 *   ● INT 21h     when ah == 0x4C
 *   ◌ rec.c:9     no code there
 *
 * A dot for one that is on, a ring (and the row dimmed) for one disabled;
 * while debugging, a dotted ring for one the program has no code for.
 * A list of items, not text (no selection of characters): a click on a
 * row goes to its source, as Enter; the right button chooses the row and
 * opens its context menu. Its commands (IDEPanelCommands, given by the
 * debugger): Enter goes to the source, F2 edits, Space enables or
 * disables, Delete removes; the context menu also has Enable all, Disable
 * all and Remove all.
 * Ownership: owns its list. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_BREAKPOINTS_PANEL_H
#define IDE_DEBUG_BREAKPOINTS_PANEL_H

#include "ide/debug/IDEBreakpoints.h"
#include "ide/debug/IDEDebugPanels.h"
#include "ui/widgets/UIListBox.h"

class IDEBreakpointList;

class IDEBreakpointsPanel : public UIDockPanel {
public:
    IDEBreakpointsPanel();
    UIListBox *list() const;
    void       setCommands(UICommandTable *table, const IDEPanelKey *keys, int count)
    {
        _commands.set(table, keys, count);
    }
    /* Shows `breakpoints` (`debugging`: a program is being debugged). */
    void update(const IDEBreakpoints &breakpoints, const RdpDescription *description,
                bool debugging);
    /* The breakpoint of the row chosen (an index), or -1. */
    int  atCursor() const;
    /* Chooses the row of breakpoint `i` (the last one past the end). */
    void choose(int i);
    /* Whether the list has the focus (its commands act then). */
    bool active() const;

    bool commandKey(const UIKeyEvent &e) { return _commands.key(e); }
    /* Go to source, as Enter (a click on a row). */
    void goToSource();
    virtual bool onNotify(const UINotification &n);
    virtual bool onContextMenu(int x, int y, bool keyboard);

private:
    IDEBreakpointList *_list;
    IDEPanelCommands   _commands;
    int                _shown;
};

#endif /* IDE_DEBUG_BREAKPOINTS_PANEL_H */
