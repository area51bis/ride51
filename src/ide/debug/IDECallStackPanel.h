/*
 * ide/debug/IDECallStackPanel.h - The Call Stack section of the Debug
 * panel (IDEDebugPanel; 08 §1,
 * §7; Visual Studio's Call Stack, IntelliJ's Frames): the frames of where
 * the program stopped (IDEFrames), the innermost first, each with its
 * function, its source line and its address; the chosen frame marked.
 *
 *   ► twice    types.c:22   05BD:0027
 *     main     types.c:34   05BD:00A1
 *
 * A list: a frame chosen with the mouse or the keys (IntelliJ's Frames)
 * is the one whose line the debugger shows in the editor and whose
 * variables it shows (IDEDebugger, through the listener).
 * Ownership: owns its list. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_CALL_STACK_PANEL_H
#define IDE_DEBUG_CALL_STACK_PANEL_H

#include "ide/debug/IDEDebugPanels.h"
#include "ide/debug/IDEFrames.h"
#include "ui/widgets/UIListBox.h"

class IDECallStackPanel : public UIWidget {
public:
    class Listener {
    public:
        virtual ~Listener();
        virtual void frameChosen(int frame) = 0;
    };

    IDECallStackPanel();
    virtual ~IDECallStackPanel();
    UIListBox    *list() const { return _list; }
    void          setListener(Listener *listener) { _listener = listener; }
    /* Shows `frames` of where `session` stopped, `chosen` marked. */
    void update(IDEDebugSession &session, const IDEFrames &frames, int chosen);
    /* Chooses the frame of row `row`; false when it is none. */
    bool choose(int row);

    virtual void layout();
    virtual bool onNotify(const UINotification &n);

private:
    UIListBox    *_list;
    Listener     *_listener;
    int           _frames;   /* shown */
};

#endif /* IDE_DEBUG_CALL_STACK_PANEL_H */
