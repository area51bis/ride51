/*
 * ui/widgets/UIButton.h - Push button (spec §4.3).
 *
 * A button carries a command id. Pressing it (click, Space or Enter while
 * focused, its hotkey, or Enter anywhere in its window when it is the
 * default button) sends UI_NOTIFY_COMMAND to its ancestors; a dialog ends
 * on its own commands, and any command nobody handles runs through the
 * command table (UIWidget::notify). When the command is in the table, the
 * button is shown disabled while the command is.
 *
 * Mouse: the button is drawn pressed while the pointer is held inside it,
 * and fires on release inside it.
 *
 * A text button with an icon (setIcon: a tool of a panel's row) shows the
 * icon (the retro look: its character) instead of its label, which the
 * tooltip tells with the command's shortcut.
 */
#ifndef UI_WIDGETS_BUTTON_H
#define UI_WIDGETS_BUTTON_H

#include "ui/UILook.h"
#include "ui/UIPressTracker.h"

class UIButton : public UIWidget {
public:
    UIButton(const char *label, UICommandId command, UIButtonKind kind = UI_BUTTON_PUSH);

    void setLabel(const char *label);
    const UIHotkeyLabel &label() const { return _label; }
    UICommandId command() const { return _command; }
    void setDefault(bool isDefault);
    void setIcon(UIIcon icon);
    UIIcon icon() const { return _icon; }
    bool isDefault() const { return _isDefault; }

    /* Whether the button can be pressed now (enabled, command available). */
    bool available() const;
    /* Presses the button as if clicked (no effect when unavailable). */
    void press();

    virtual void     paint(UIPaintContext &ctx);
    virtual UISize   preferredSize() const;
    virtual bool     onKey(const UIKeyEvent &e);
    virtual bool     onMouse(const UIMouseEvent &e);
    virtual uint32_t hotkey() const;
    virtual bool     isDefaultAction() const;
    virtual void     activate();
    virtual bool     tooltipAt(int x, int y, UIString *out, UIRect *area) const;

private:
    UIHotkeyLabel _label;
    UICommandId   _command;
    UIButtonKind  _kind;
    UIIcon        _icon;
    bool          _isDefault;
    UIPressTracker _press;

    UIButtonView view() const;
};

#endif /* UI_WIDGETS_BUTTON_H */
