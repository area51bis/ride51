/*
 * ide/debug/IDEBreakpointDialog.h - A breakpoint's settings (Visual
 * Studio's Breakpoint Settings, IntelliJ's breakpoint editor): what it is
 * on, whether it stops the program (IntelliJ's Suspend), its condition,
 * its hit count and its message (VS Code's Log Message).
 *
 *   Location:   rec.c:7                      (a line, an address)
 *   Expression: [counter     ]  Bytes: [0 ]  Access: [Write       v]   (data)
 *   Port:       [60h         ]  Ports: [1 ]  Access: [In or out   v]   (port)
 *   Vector:     [21h         ]  Vectors: [1]                          (interrupt)
 *               [x] Suspend
 *   Condition:  [ah == 4Ch                ]
 *   Hit count:  [Always                 v]  [  ]
 *   Log message: [x = {x}                 ]
 *
 * Numbers are decimal, 0x or h hex (60h). OK keeps the settings in the
 * breakpoint; a field that does not read is told in a message box and
 * gets the focus. Cancel leaves it as it was.
 * Ownership: owns its controls; borrows the breakpoint. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_BREAKPOINT_DIALOG_H
#define IDE_DEBUG_BREAKPOINT_DIALOG_H

#include "ide/debug/IDEBreakpoints.h"
#include "ui/widgets/UICheckBox.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UITextInput.h"

class IDEBreakpointDialog : public UIDialog {
public:
    IDEBreakpointDialog(IDEBreakpoint &b, const char *title, const RdpDescription *d);

    UITextInput *place() const { return _place; }       /* data, port, interrupt */
    UITextInput *count() const { return _count; }       /* their bytes, ports, vectors */
    UIComboBox  *access() const { return _access; }     /* data, port */
    UITextInput *condition() const { return _condition; }
    UIComboBox  *hitMode() const { return _hitMode; }
    UITextInput *hitCount() const { return _hitCount; }
    UITextInput *logMessage() const { return _logMessage; }
    UICheckBox  *suspend() const { return _suspend; }

    /* A number as the dialog reads them; false if it is none. */
    static bool parseNumber(const char *text, unsigned *out);

protected:
    virtual bool canEnd(UICommandId result);

private:
    /* `text` told, `field` focused: false (OK does not end). */
    bool refuse(UIWidget *field, const char *text);

    IDEBreakpoint &_b;
    UITextInput   *_place, *_count, *_condition, *_hitCount, *_logMessage;
    UICheckBox    *_suspend;
    UIComboBox    *_access, *_hitMode;
};

#endif /* IDE_DEBUG_BREAKPOINT_DIALOG_H */
