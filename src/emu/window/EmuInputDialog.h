/*
 * emu/window/EmuInputDialog.h - Options ▸ Input... (D-112): the controllers' mappings.
 *
 * A tab a controller; a row a button: its label and its EMU_INPUT_MAPPINGS mappings as
 * buttons (Mesen's). Pressing one (click, Enter, Space) waits for the next key or gamepad
 * control pressed, which becomes that mapping (Esc: none taken; the line below the tabs says
 * what is awaited); Delete or Backspace on one clears it. Default puts the shown
 * controller's own mappings back. The mappings change in the EmuInput as they are chosen;
 * EmuWindow keeps them (OK) or reads its file again (Cancel).
 *
 * While it waits the gamepads are read by a timer of its own (the machine is held).
 * Ownership: the input is the caller's. Thread-safety: UI thread only.
 */
#ifndef EMU_WINDOW_EMU_INPUT_DIALOG_H
#define EMU_WINDOW_EMU_INPUT_DIALOG_H

#include "emu/front/emu_input.h"
#include "ui/UITimer.h"
#include "ui/widgets/UIDialog.h"

class UIButton;
class UILabel;
class UITabControl;

class EmuInputDialog : public UIDialog, private UITimerClient {
public:
    explicit EmuInputDialog(EmuInput *input);
    virtual ~EmuInputDialog();

    /* The mapping button of controller `controller`, button `button`, mapping `slot`. */
    UIButton *mappingButton(int controller, int button, int slot) const;
    /* Whether a mapping waits for its key or control. */
    bool      waiting() const { return _waiting != NULL; }

    virtual bool onNotify(const UINotification &n);

private:
    class MappingButton;
    friend class MappingButton;

    EmuInput      *_input;
    UITabControl  *_tabs;
    UILabel       *_prompt;
    MappingButton *_waiting;
    UITimer        _poll;
    CoreArray      _buttons;   /* MappingButton*, controller by controller, row by row */

    void wait(MappingButton *b);
    /* `mapping` (NONE: cleared) into `b`; the wait ends. */
    void choose(MappingButton *b, EmuMapping mapping);
    void stopWaiting();
    void showMappings();
    virtual void onTimer(UITimer &timer);
};

#endif /* EMU_WINDOW_EMU_INPUT_DIALOG_H */
