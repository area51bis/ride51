/*
 * ide/debug/IDEDebugPanel.h - The Debug panel (IntelliJ's Debug tool
 * window, 08 §1): where the program stopped, in three sections side by
 * side under one header row (UISections), each with its own keys and
 * context menu:
 *
 *   ─ Call Stack ───────┬─ Variables ──────────────┬─ Watches ──────────
 *   ► twice  types.c:22 │   n = {int} 3            │   counter * 2 = 14
 *     main   types.c:34 │ > origin = {Point} {...} │
 *
 * Call Stack (IDECallStackPanel) chooses the frame whose variables
 * (IDEVariablesPanel) and watches (IDEWatchesPanel) show. The sections
 * share the panel's width in proportion; the lines between them move.
 * Ownership: owns its sections. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_DEBUG_PANEL_H
#define IDE_DEBUG_DEBUG_PANEL_H

#include "ide/debug/IDECallStackPanel.h"
#include "ide/debug/IDEVariablesPanel.h"
#include "ide/debug/IDEWatchesPanel.h"
#include "ui/dock/UIDockPanel.h"

class UISections;

class IDEDebugPanel : public UIDockPanel {
public:
    IDEDebugPanel();

    IDECallStackPanel *callStack() const { return _callStack; }
    IDEVariablesPanel *variables() const { return _variables; }
    IDEWatchesPanel   *watches() const { return _watches; }
    UISections        *sections() const { return _sections; }

private:
    UISections        *_sections;
    IDECallStackPanel *_callStack;
    IDEVariablesPanel *_variables;
    IDEWatchesPanel   *_watches;
};

#endif /* IDE_DEBUG_DEBUG_PANEL_H */
