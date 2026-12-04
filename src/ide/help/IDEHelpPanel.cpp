#include "ide/help/IDEHelpPanel.h"

#include "ui/UIClipboard.h"
#include "ui/UIScreen.h"

#include <string.h>

IDEHelpPanelOwner::~IDEHelpPanelOwner()
{
}

IDEHelpPanel::IDEHelpPanel(IDEHelpPanelOwner *owner)
    : UIDockPanel("help", "&Help", UI_DOCK_RIGHT), _owner(owner),
      _view(new UIRichTextView()), _at(-1)
{
    core_array_init(&_history, sizeof(IDEHelpPlace));
    setShownByDefault(false);
    setContent(_view);
}

IDEHelpPanel::~IDEHelpPanel()
{
    core_array_fini(&_history);
}

void IDEHelpPanel::showAt(int at)
{
    IDEHelpPlace place = *CORE_ARRAY_AT(&_history, IDEHelpPlace, (size_t)at);
    _at = at;
    _page.write(_owner->library(), place, canGoBack(), canGoForward(), &_view->text());
    _view->textChanged();
}

void IDEHelpPanel::show(const IDEHelpPlace &place)
{
    IDEHelpPlace now;
    if (shown(&now) && now.equals(place)) {
        showAt(_at);   /* again from its top */
        return;
    }
    _history.count = (size_t)(_at + 1);   /* those ahead are forgotten */
    if (_history.count == MAX_HISTORY) {
        core_array_remove(&_history, 0);
    }
    core_array_append(&_history, &place);
    showAt((int)_history.count - 1);
}

bool IDEHelpPanel::shown(IDEHelpPlace *out) const
{
    if (_at < 0) {
        return false;
    }
    *out = *CORE_ARRAY_AT(&_history, IDEHelpPlace, (size_t)_at);
    return true;
}

void IDEHelpPanel::back()
{
    if (canGoBack()) {
        showAt(_at - 1);
    }
}

void IDEHelpPanel::forward()
{
    if (canGoForward()) {
        showAt(_at + 1);
    }
}

/* Seen with no place yet (before its view paints it): Contents. */
void IDEHelpPanel::paint(UIPaintContext &ctx)
{
    if (_at < 0) {
        show(IDEHelpPlace::contents());
    }
    UIDockPanel::paint(ctx);
}

bool IDEHelpPanel::onKey(const UIKeyEvent &e)
{
    if (e.scancode == PLAT_SCANCODE_BACKSPACE && e.modifiers == 0) {
        back();
        return true;
    }
    return UIDockPanel::onKey(e);
}

bool IDEHelpPanel::onNotify(const UINotification &n)
{
    if (n.source != _view || n.kind != UI_NOTIFY_ACTIVATED || _view->followed() < 0) {
        return UIDockPanel::onNotify(n);
    }
    const IDEHelpPage::Target t = _page.target(_view->followed());
    switch (t.action) {
    case IDEHelpPage::GO: show(t.place); break;
    case IDEHelpPage::BACK: back(); break;
    case IDEHelpPage::FORWARD: forward(); break;
    case IDEHelpPage::INDEX: _owner->openIndex(); break;
    case IDEHelpPage::COPY:
        if (screen() != NULL) {
            screen()->clipboard()->setText(t.copy, strlen(t.copy));
        }
        break;
    }
    return true;
}
