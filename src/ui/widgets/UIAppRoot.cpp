#include "ui/widgets/UIAppRoot.h"

#include "ui/UILook.h"

UIAppRoot::UIAppRoot()
    : _desktop(new UIDesktop()), _tabs(NULL), _mode(UI_DOCUMENTS_WINDOWS),
      _dock(new UIDockArea(_desktop)), _menuBar(NULL),
      _statusBar(NULL), _toolBar(NULL)
{
    addChild(_dock);
}

void UIAppRoot::setDocumentMode(UIDocumentMode mode)
{
    if (mode == _mode || mode == UI_DOCUMENTS_WIDGET) {
        return;   /* a widget comes with setDocumentWidget */
    }
    CORE_ASSERT(!_tabs || _tabs->count() == 0);
    CORE_ASSERT(!_desktop || _desktop->topWindow() == NULL);
    _mode = mode;
    if (mode == UI_DOCUMENTS_TABS) {
        _tabs = new UIDocumentTabs();
        _desktop = NULL;
        _dock->documentsNode()->setContent(_tabs);
    } else {
        _desktop = new UIDesktop();
        _tabs = NULL;
        _dock->documentsNode()->setContent(_desktop);
    }
}

void UIAppRoot::setDocumentWidget(UIWidget *widget)
{
    CORE_ASSERT(!_tabs || _tabs->count() == 0);
    CORE_ASSERT(!_desktop || _desktop->topWindow() == NULL);
    _mode = UI_DOCUMENTS_WIDGET;
    _tabs = NULL;
    _desktop = NULL;
    _dock->documentsNode()->setContent(widget);
}

void UIAppRoot::replace(UIWidget **slot, UIWidget *w)
{
    if (*slot) {
        UIWidget *old = *slot;
        removeChild(old);
        delete old;
    }
    *slot = w;
    if (w) {
        addChild(w);
    }
    layout();
}

void UIAppRoot::setMenuBar(UIMenuBar *bar)
{
    UIWidget *w = _menuBar;
    replace(&w, bar);
    _menuBar = bar;
}

bool UIAppRoot::onKey(const UIKeyEvent &e)
{
    const uint32_t others = PLAT_MOD_CTRL | PLAT_MOD_SHIFT | PLAT_MOD_SUPER;
    if (_menuBar && (e.modifiers & PLAT_MOD_ALT) && !(e.modifiers & others) &&
        PLAT_KEY_IS_CHAR(e.key)) {
        return _menuBar->openByHotkey(UIHotkeyLabel::fold(e.key));
    }
    return false;
}

void UIAppRoot::setStatusBar(UIWidget *bar)
{
    replace(&_statusBar, bar);
}

void UIAppRoot::setToolBar(UIWidget *bar)
{
    replace(&_toolBar, bar);
}

void UIAppRoot::addPopup(UIWidget *popup)
{
    addChild(popup);   /* last child = painted last = on top */
}

void UIAppRoot::layout()
{
    const UILook *l = look();
    int top = 0, bottom = rect().h;

    if (!l) {
        return;
    }
    if (_menuBar) {
        top = l->menuBarHeight();
        _menuBar->setRect(UIRect(0, 0, rect().w, top));
    }
    if (_toolBar) {
        _toolBar->setVisible(l->hasToolBar());   /* a look without icons has none */
        if (l->hasToolBar()) {
            _toolBar->setRect(UIRect(0, top, rect().w, l->toolBarHeight()));
            top += l->toolBarHeight();
        }
    }
    if (_statusBar) {
        bottom = rect().h - l->statusBarHeight();
        _statusBar->setRect(UIRect(0, bottom, rect().w, l->statusBarHeight()));
    }
    _dock->setRect(UIRect(0, top, rect().w, CORE_MAX(bottom - top, 0)));
}
