/*
 * ui/widgets/UIPopupSession.h - A transparent modal overlay for transient
 * popups: open menus, drop-down lists, context menus (03 §8).
 *
 * open() lays the session over the whole root, above everything, and makes
 * it modal: the popups it shows are its children, and input anywhere else
 * reaches the session itself. The focus stays where it was (keys reach
 * the session while it lies outside), unless open() is given a popup to
 * focus (the list of a drop-down). By default a press outside the popups
 * dismisses it (the press is consumed) and every other event is swallowed.
 * dismiss() removes it with deferred destruction; the focus goes back to
 * where it was before open().
 *
 * Ownership: after open() the root owns the session (dismiss() deletes it
 * later). A session that was never opened belongs to its creator.
 * Limits: the overlay keeps the root size it had when opened.
 */
#ifndef UI_WIDGETS_POPUP_SESSION_H
#define UI_WIDGETS_POPUP_SESSION_H

#include "ui/UIWidget.h"

class UIPopupSession : public UIWidget {
public:
    UIPopupSession();

    /* Opens over the root of `owner`'s screen. The focus goes to `focus`
     * (a popup inside the session), if given. Returns false when `owner`
     * is not on a screen. */
    bool open(UIWidget *owner, UIWidget *focus = NULL);
    /* Closes the session (safe to call more than once). */
    virtual void dismiss();
    bool isOpen() const { return _open; }

    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);

private:
    bool _open;
};

#endif /* UI_WIDGETS_POPUP_SESSION_H */
