#include "ui/widgets/UIMenuBar.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"
#include "ui/widgets/UIMenuSession.h"

/* ======================================================================== */
/* Session of the bar: the menu sessions plus the bar's own items           */
/* ======================================================================== */

class UIMenuBarSession : public UIMenuSession {
public:
    explicit UIMenuBarSession(UIMenuBar *bar) : UIMenuSession(bar->commands()), _bar(bar) {}

    /* Selects bar item `index`; shows its menu if `open`. */
    void selectMenu(int index, bool open)
    {
        closePopups(0);
        _bar->setSelected(index);
        if (open) {
            openPopup(_bar->menu(index), UIPoint(_bar->itemX(index), _bar->rect().bottom()));
        }
    }

protected:
    /* Esc on a menu goes back to the highlighted bar; Esc on the bar ends. */
    virtual void escapeLastLevel()
    {
        if (depth() == 1) {
            closePopups(0);
        } else {
            finish(UICommandId());
        }
    }

    virtual void moveSideways(int dir)
    {
        int n = _bar->menuCount();
        selectMenu((_bar->_selected + dir + n) % n, depth() > 0);
    }

    virtual void openFromKeyboard() { selectMenu(_bar->_selected, true); }

    /* Alt+letter of a bar menu switches to it. */
    virtual bool altHotkey(uint32_t cp)
    {
        int i = barHotkey(cp);
        if (i >= 0) {
            selectMenu(i, true);
        }
        return i >= 0;
    }

    virtual void hotkeyWithoutPopup(uint32_t cp)
    {
        int i = barHotkey(cp);
        if (i >= 0) {
            selectMenu(i, true);
        }
    }

    /* Pressing a bar item opens it (or closes it when it is the open one);
     * pointing at another item while a menu is open switches to it. */
    virtual bool mouseOutside(const UIMouseEvent &e)
    {
        UIPoint barOrigin = _bar->screenOrigin(), me = screenOrigin();
        int bx = e.x + me.x - barOrigin.x, by = e.y + me.y - barOrigin.y;
        int item = _bar->localRect().contains(bx, by) ? _bar->itemAt(bx) : -1;

        if (item < 0) {
            return false;
        }
        if (e.kind == UI_MOUSE_DOWN) {
            if (item == _bar->_selected && depth() > 0) {
                finish(UICommandId());
            } else {
                selectMenu(item, true);
            }
        } else if (e.kind == UI_MOUSE_MOVE && item != _bar->_selected && depth() > 0) {
            selectMenu(item, true);
        }
        return true;
    }

    /* The command that opens the bar (F10) closes it instead. */
    virtual bool closesMenus(UICommandId id) const { return id == _bar->activateCommand(); }

    virtual void finishing()
    {
        _bar->setSelected(-1);
        _bar->_session = NULL;
    }

private:
    UIMenuBar *_bar;

    int barHotkey(uint32_t cp) const
    {
        int i;
        for (i = 0; i < _bar->menuCount(); i++) {
            if (_bar->menu(i)->label().hotkey() == cp) {
                return i;
            }
        }
        return -1;
    }
};

/* ======================================================================== */
/* Menu bar                                                                 */
/* ======================================================================== */

UIMenuBar::UIMenuBar(UICommandTable *commands)
    : _commands(commands), _activateCommand(), _selected(-1), _session(NULL)
{
    core_array_init(&_menus, sizeof(UIMenu *));
}

UIMenuBar::~UIMenuBar()
{
    size_t i;
    if (_session) {
        _session->dismiss();
        _session = NULL;
    }
    for (i = 0; i < _menus.count; i++) {
        delete *CORE_ARRAY_AT(&_menus, UIMenu *, i);
    }
    core_array_fini(&_menus);
}

void UIMenuBar::addMenu(UIMenu *menu)
{
    core_array_append(&_menus, &menu);
    invalidate();
}

void UIMenuBar::setSelected(int index)
{
    if (index != _selected) {
        _selected = index;
        invalidate();
    }
}

int UIMenuBar::itemX(int index) const
{
    const UILook *l = look();
    int i, x;
    if (!l) {
        return 0;
    }
    x = l->menuBarStart();
    for (i = 0; i < index; i++) {
        x += l->menuBarItemWidth(menu(i)->label());
    }
    return x;
}

int UIMenuBar::itemAt(int x) const
{
    const UILook *l = look();
    int i, start;
    if (!l) {
        return -1;
    }
    start = l->menuBarStart();
    for (i = 0; i < menuCount(); i++) {
        int w = l->menuBarItemWidth(menu(i)->label());
        if (x >= start && x < start + w) {
            return i;
        }
        start += w;
    }
    return -1;
}

void UIMenuBar::startSession(int index, bool open)
{
    if (!screen() || menuCount() == 0) {
        return;
    }
    if (!_session) {
        _session = new UIMenuBarSession(this);
        _session->open(this);
    }
    _session->selectMenu(index, open);
}

void UIMenuBar::activate()
{
    startSession(0, false);
}

void UIMenuBar::openMenu(int index)
{
    if (index >= 0 && index < menuCount()) {
        startSession(index, true);
    }
}

bool UIMenuBar::openByHotkey(uint32_t cp)
{
    int i;
    for (i = 0; i < menuCount(); i++) {
        if (menu(i)->label().hotkey() == cp) {
            openMenu(i);
            return true;
        }
    }
    return false;
}

void UIMenuBar::paint(UIPaintContext &ctx)
{
    int i, n = menuCount();
    const UIHotkeyLabel **labels = new const UIHotkeyLabel *[n > 0 ? n : 1];
    for (i = 0; i < n; i++) {
        labels[i] = &menu(i)->label();
    }
    ctx.look->paintMenuBar(ctx, localRect(), labels, n, _selected);
    delete[] labels;
}

bool UIMenuBar::onMouse(const UIMouseEvent &e)
{
    int i;
    if (e.kind != UI_MOUSE_DOWN || e.button != PLAT_MOUSE_LEFT) {
        return false;
    }
    i = itemAt(e.x);
    if (i >= 0) {
        openMenu(i);
        return true;
    }
    return false;
}
