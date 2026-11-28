#include "ui/widgets/UILabel.h"

#include "ui/UILook.h"

UILabel::UILabel(const char *text, UIWidget *link)
    : _text(text), _icon(UI_ICON_NONE), _link(link)
{
}

void UILabel::setIcon(UIIcon icon)
{
    _icon = icon;
    invalidate();
}

bool UILabel::tooltipAt(int x, int y, UIString *out, UIRect *area) const
{
    if (_icon == UI_ICON_NONE) {
        return UIWidget::tooltipAt(x, y, out, area);
    }
    out->set(_text.text().cStr());
    *area = localRect();
    return true;
}

void UILabel::setText(const char *text)
{
    _text.set(text);
    invalidate();
}

void UILabel::paint(UIPaintContext &ctx)
{
    UILabelView view;
    view.label = &_text;
    view.icon = _icon;
    view.enabled = effectivelyEnabled();
    view.onDialog = onDialog();
    ctx.look->paintLabel(ctx, localRect(), view);
}

/* Its text, at least as wide as a text size set (a label whose text
 * changes, such as a count, keeps its room). */
UISize UILabel::preferredSize() const
{
    const UILook *l = look();
    UISize        s;
    if (!l) {
        return size();
    }
    UILabelView view;
    view.label = &_text;
    view.icon = _icon;
    view.enabled = true;
    view.onDialog = true;
    s = l->labelSize(view);
    s.w = CORE_MAX(s.w, textSize(UISize(0, 0)).w * l->charWidth());
    return s;
}

uint32_t UILabel::hotkey() const
{
    return _link ? _text.hotkey() : 0;   /* a label without a link has nothing to activate */
}

void UILabel::activate()
{
    if (_link) {
        _link->setFocus();
    }
}
