#include "ui/widgets/UIPanel.h"

#include "ui/UILook.h"

UIPanel::UIPanel(const char *title) : _title(title), _content(NULL)
{
}

void UIPanel::setTitle(const char *title)
{
    _title.set(title);
    invalidate();
}

UIRect UIPanel::clientRect() const
{
    const UILook *l = look();
    return l ? l->panelClientRect(localRect()) : localRect();
}

void UIPanel::paint(UIPaintContext &ctx)
{
    UIPanelView v;
    v.title = _title.cStr();
    v.titleLen = _title.length();
    v.enabled = effectivelyEnabled();
    ctx.look->paintPanel(ctx, localRect(), v);
}

UIWidget *UIPanel::setContent(UIWidget *content)
{
    if (_content) {
        removeChild(_content);
        delete _content;
    }
    _content = content;
    if (content) {
        addChild(content);
        layout();
    }
    return content;
}

void UIPanel::layout()
{
    if (_content) {
        _content->setRect(clientRect());
    }
}

UISize UIPanel::preferredSize() const
{
    const UILook *l = look();
    UISize s;
    if (!l) {
        return size();
    }
    s = l->outerSize(&UILook::panelClientRect, _content ? _content->preferredSize() : UISize());
    return UISize(CORE_MAX(s.w, ((int)_title.charCount() + 4) * l->charWidth()), s.h);
}

UISize UIPanel::minimumSize() const
{
    const UILook *l = look();
    if (!l) {
        return size();
    }
    return l->outerSize(&UILook::panelClientRect, _content ? _content->minimumSize() : UISize());
}

bool UIPanel::expanding(UIOrientation o) const
{
    return _content && _content->expanding(o);
}
