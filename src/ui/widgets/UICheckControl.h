/*
 * ui/widgets/UICheckControl.h - What check boxes and radio buttons share
 * (spec §4.3): a marked label, toggling by click (release inside), Space or
 * the hotkey, and painting through UILook::paintCheck. Subclasses say what
 * toggling does and which mark to show.
 */
#ifndef UI_WIDGETS_CHECK_CONTROL_H
#define UI_WIDGETS_CHECK_CONTROL_H

#include "ui/UILook.h"
#include "ui/UIPressTracker.h"

class UICheckControl : public UIWidget {
public:
    void setLabel(const char *label);
    const UIHotkeyLabel &label() const { return _label; }

    virtual void     paint(UIPaintContext &ctx);
    virtual UISize   preferredSize() const;
    virtual bool     onKey(const UIKeyEvent &e);
    virtual bool     onMouse(const UIMouseEvent &e);
    virtual uint32_t hotkey() const;
    virtual void     activate();

protected:
    UICheckControl(const char *label, bool radio);

    /* The user asked to toggle (click, Space, hotkey). */
    virtual void         toggle() = 0;
    virtual UICheckState mark() const = 0;

private:
    UIHotkeyLabel _label;
    bool          _radio;
    UIPressTracker _press;

    UICheckView view() const;
};

#endif /* UI_WIDGETS_CHECK_CONTROL_H */
