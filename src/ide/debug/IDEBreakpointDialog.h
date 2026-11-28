/*
 * ide/debug/IDEBreakpointDialog.h - A breakpoint's settings (Visual
 * Studio's Breakpoint Settings, IntelliJ's breakpoint editor): what it is
 * on, its condition and its hit count.
 *
 *   Location:   rec.c:7                      (a line, an address)
 *   Expression: [counter     ]  Bytes: [0 ]  Access: [Write       v]   (data)
 *   Port:       [60h         ]  Ports: [1 ]  Access: [In or out   v]   (port)
 *   Vector:     [21h         ]  Vectors: [1]                          (interrupt)
 *   Condition:  [ah == 4Ch                ]
 *   Hit count:  [Always                 v]  [  ]
 *
 * Numbers are decimal, 0x or h hex (60h). OK keeps the settings in the
 * breakpoint (when the numbers read), Cancel leaves it as it was.
 * Ownership: owns its controls; borrows the breakpoint. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_BREAKPOINT_DIALOG_H
#define IDE_DEBUG_BREAKPOINT_DIALOG_H

#include "ide/debug/IDEBreakpoints.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIStaticText.h"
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
    UIStaticText *message() const { return _message; }

    /* A number as the dialog reads them; false if it is none. */
    static bool parseNumber(const char *text, unsigned *out);

protected:
    virtual bool canEnd(UICommandId result);

private:
    IDEBreakpoint &_b;
    UITextInput   *_place, *_count, *_condition, *_hitCount;
    UIComboBox    *_access, *_hitMode;
    UIStaticText  *_message;
};

#endif /* IDE_DEBUG_BREAKPOINT_DIALOG_H */
