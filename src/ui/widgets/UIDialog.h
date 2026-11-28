/*
 * ui/widgets/UIDialog.h - Modal dialog (spec §4.3, 03 §8).
 *
 * A window with the dialog frame whose content holds the controls (add()).
 * exec() shows it above everything else on the screen (windows, dock
 * panels and floating panels), centred over a widget (the dock area, the
 * desktop, another dialog), and runs it modally: input outside
 * it is ignored and the application's command shortcuts are off, while
 * timers and posted tasks keep running (UIScreen::runModal). exec returns
 * the command that ended the dialog:
 *   - a button with a standard command (UI_COMMAND_OK, _CANCEL, _YES, _NO);
 *   - UI_COMMAND_CANCEL for Esc, the close button, or the application
 *     quitting meanwhile;
 *   - any command a subclass passes to end().
 * Enter presses the default button (UIWindow). Before ending, canEnd() may
 * refuse (e.g. OK with an invalid field). Buttons with other commands run
 * them through the command table as usual (a Help button, for instance).
 *
 * Layout (D-038): nothing in a dialog is placed by hand. Its controls go
 * in the body, a column (UIBox) whose parts are groups kept apart by the
 * look's group spacing; each part is usually a UIGrid or UIBox of related
 * controls, or a titled UIPanel. Its buttons go in the button row at the
 * bottom: OK, Cancel and the like at the right, in the order added, all
 * as wide as the widest; Help-like buttons at the left (addLeftButton).
 * The look's dialog margins surround everything, and exec() sizes the
 * dialog to what its content prefers (never more than the screen), so
 * every dialog has the same margins and spacing in every style. Every
 * dialog can be made larger by its edges (its controls that expand take
 * the room), never smaller than that size.
 *
 * Ownership: whoever creates the dialog owns it. exec() puts it on the
 * screen's root and takes it off again before returning, so the caller can read
 * the controls' values and then delete it (or let it go out of scope).
 * A modeless tool window is a UIWindow, not a UIDialog.
 */
#ifndef UI_WIDGETS_DIALOG_H
#define UI_WIDGETS_DIALOG_H

#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIWindow.h"

class UIButton;
class UIDialogContent;

class UIDialog : public UIWindow {
public:
    explicit UIDialog(const char *title);
    virtual ~UIDialog();
    virtual bool isDialogFace() const { return true; }

    /* The column the controls go in (see above). */
    UIBox    *body() const;
    /* Appends a part (owned) to the body; see UIBox::add. Returns `part`. */
    UIWidget *add(UIWidget *part, int stretch = -1, UIAlign align = UI_ALIGN_AUTO);
    /* Appends a button (owned) to the right end of the button row, or to
     * its left end. Returns `button`. */
    UIButton *addButton(UIButton *button);
    UIButton *addLeftButton(UIButton *button);
    /* The control that has the focus when the dialog opens (default: the
     * first one in Tab order). */
    void      setInitialFocus(UIWidget *control) { _initialFocus = control; }

    /* Runs the dialog modally, centred over `over` (see above). Not
     * reentrant. */
    UICommandId exec(UIWidget *over);
    /* Ends the running exec with `result`, if canEnd agrees. A command that
     * is not standard must outlive the dialog's caller (UICommandId). */
    void end(UICommandId result);
    /* Whether exec is running and the dialog has not ended yet. */
    bool running() const { return _running && !_done; }

    /* The close button ends the dialog with UI_COMMAND_CANCEL. */
    virtual void close();
    virtual bool onKey(const UIKeyEvent &e);
    virtual void onFocusChanged(bool focused);
    /* Standard commands end the dialog. */
    virtual bool onNotify(const UINotification &n);

protected:
    /* exec starts: the dialog is on the screen, not sized yet. Default:
     * nothing. */
    virtual void onExec();
    /* Whether the dialog may end with `result`. Default: yes. */
    virtual bool canEnd(UICommandId result);

private:
    UIDialogContent *_layout;
    UIWidget        *_initialFocus;
    UICommandId      _result;
    bool             _running;
    bool             _done;

    /* The size its content prefers, within the root. */
    void fitToContent();
};

#endif /* UI_WIDGETS_DIALOG_H */
