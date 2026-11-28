/*
 * ui/widgets/UILabel.h - Static text with an optional hotkey (spec §4.3).
 *
 * A label can name another control (its link, e.g. the text input to its
 * right): the label's hotkey then focuses that control, as in classic
 * dialogs. The link must live in the same window as the label (it is not
 * owned, and the window destroys both together).
 */
#ifndef UI_WIDGETS_LABEL_H
#define UI_WIDGETS_LABEL_H

#include "ui/UIIcon.h"
#include "ui/UIWidget.h"

class UILabel : public UIWidget {
public:
    explicit UILabel(const char *text, UIWidget *link = NULL);

    void setText(const char *text);
    const UIHotkeyLabel &text() const { return _text; }
    void      setLink(UIWidget *link) { _link = link; }
    /* Shows `icon` instead of the text, which its tooltip tells (a tool row's name of the
     * combo beside it). */
    void      setIcon(UIIcon icon);
    UIWidget *link() const { return _link; }

    virtual void     paint(UIPaintContext &ctx);
    virtual UISize   preferredSize() const;
    virtual uint32_t hotkey() const;
    virtual void     activate();
    virtual bool     tooltipAt(int x, int y, UIString *out, UIRect *area) const;

private:
    UIHotkeyLabel _text;
    UIIcon        _icon;
    UIWidget     *_link;
};

#endif /* UI_WIDGETS_LABEL_H */
