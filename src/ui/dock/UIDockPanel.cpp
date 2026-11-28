#include "ui/dock/UIDockPanel.h"

#include "ui/UIScreen.h"
#include "ui/dock/UIDockGroup.h"

UIDockPanel::UIDockPanel(const char *id, const char *label, UIDockSide side)
    : _id(id), _marked(label), _label(label),
      _defaultSide(side == UI_DOCK_CENTER ? UI_DOCK_LEFT : side), _anchor(_defaultSide),
      _mode(UI_DOCK_MODE_DOCKED), _content(NULL), _hidden(false), _apart(false),
      _shownByDefault(true), _dockedSize(0)
{
    CORE_VERIFY(validId(id));
    setFocusable(true);
    setFocusScope(true);
}

bool UIDockPanel::validId(const char *id)
{
    const char *c;
    if (!id || !*id) {
        return false;
    }
    for (c = id; *c; c++) {
        bool ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') ||
                  (*c >= '0' && *c <= '9') || *c == '.' || *c == '-' || *c == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

void UIDockPanel::setContent(UIWidget *content)
{
    if (_content) {
        UIWidget *old = _content;
        removeChild(old);
        delete old;
    }
    _content = content;
    if (_content) {
        addChild(_content);
        _content->setScrollBarsWhenNeeded(true);
        layout();
    }
}

const UITheme *UIDockPanel::childTheme(const UITheme *theme, const UILook *look)
{
    look->panelTheme(*theme, &_contentTheme);
    return &_contentTheme;
}

UIDockGroup *UIDockPanel::group() const
{
    return static_cast<UIDockGroup *>(parent());   /* panels live in groups */
}

void UIDockPanel::layout()
{
    if (_content) {
        _content->setRect(localRect());
    }
}

void UIDockPanel::onFocusChanged(bool focused)
{
    UIScreen *s = screen();
    /* Focus given to the panel itself goes on to its first control. */
    if (focused && s) {
        s->focusFirstIn(this);
    }
}
