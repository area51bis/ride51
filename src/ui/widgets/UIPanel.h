/*
 * ui/widgets/UIPanel.h - A titled group of related controls (spec §4.3):
 * a frame (retro) or a title line (modern) around its content, usually a
 * UIBox or UIGrid (setContent), which fills clientRect().
 */
#ifndef UI_WIDGETS_PANEL_H
#define UI_WIDGETS_PANEL_H

#include "ui/UIWidget.h"

class UIPanel : public UIWidget {
public:
    explicit UIPanel(const char *title = "");

    void setTitle(const char *title);
    const UIString &title() const { return _title; }
    /* The area inside the frame, in panel coordinates. */
    UIRect clientRect() const;
    /* The widget (owned) that fills the client area; replaces (deletes)
     * the previous one. Returns `content`. */
    UIWidget *setContent(UIWidget *content);
    UIWidget *content() const { return _content; }

    virtual void   layout();
    /* The content's preferred size inside the frame, at least as wide as
     * the title. */
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const;

    virtual void paint(UIPaintContext &ctx);

private:
    UIString  _title;
    UIWidget *_content;
};

#endif /* UI_WIDGETS_PANEL_H */
