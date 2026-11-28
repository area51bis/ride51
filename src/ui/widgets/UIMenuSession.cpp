#include "ui/widgets/UIMenuSession.h"

#include "core/str.h"
#include "ui/UILook.h"
#include "ui/UIScreen.h"

/* ======================================================================== */
/* Popup: one open menu                                                     */
/* ======================================================================== */

class UIMenuPopup : public UIWidget {
public:
    UIMenuPopup(UIMenu *menu, UICommandTable *commands)
        : _menu(menu), _commands(commands), _selected(-1)
    {
        int i;
        _shortcuts = new UIString[menu->count() > 0 ? menu->count() : 1];
        for (i = 0; i < menu->count(); i++) {
            const UIMenu::Entry &e = menu->entry(i);
            if (e.kind == UIMenu::ENTRY_COMMAND) {
                CoreStrBuf s;
                core_strbuf_init(&s);
                UICommandTable::formatShortcut(commands->shortcut(e.command), &s);
                _shortcuts[i].set(core_strbuf_cstr(&s), s.len);
                core_strbuf_fini(&s);
            }
        }
        selectFirst();
    }

    virtual ~UIMenuPopup() { delete[] _shortcuts; }

    UIMenu *menu() const { return _menu; }
    int     selected() const { return _selected; }

    bool selectable(int i) const
    {
        return i >= 0 && i < _menu->count() && _menu->entry(i).kind != UIMenu::ENTRY_SEPARATOR;
    }

    bool itemEnabled(int i) const
    {
        const UIMenu::Entry &e = _menu->entry(i);
        return e.kind == UIMenu::ENTRY_SUBMENU ||
               (e.kind == UIMenu::ENTRY_COMMAND && _commands->enabled(e.command));
    }

    bool isSubmenu(int i) const
    {
        return selectable(i) && _menu->entry(i).kind == UIMenu::ENTRY_SUBMENU;
    }

    void select(int i)
    {
        if (i != _selected && (i == -1 || selectable(i))) {
            _selected = i;
            invalidate();
        }
    }

    void selectFirst()
    {
        int i;
        for (i = 0; i < _menu->count() && !selectable(i); i++) {
        }
        _selected = i < _menu->count() ? i : -1;
    }

    void move(int dir)
    {
        int n = _menu->count(), i = _selected, step;
        for (step = 0; step < n; step++) {
            i = (i + dir + n) % n;
            if (selectable(i)) {
                select(i);
                return;
            }
        }
    }

    /* Item whose hotkey letter is `cp`, or -1. */
    int findHotkey(uint32_t cp) const
    {
        int i;
        for (i = 0; i < _menu->count(); i++) {
            if (selectable(i) && labelOf(i).hotkey() == cp) {
                return i;
            }
        }
        return -1;
    }

    const UIHotkeyLabel &labelOf(int i) const
    {
        const UIMenu::Entry &e = _menu->entry(i);
        return e.kind == UIMenu::ENTRY_SUBMENU ? e.submenu->label() : _commands->label(e.command);
    }

    /* Builds the look's views (caller frees with delete[]). */
    UIMenuItemView *views() const
    {
        int i, n = _menu->count();
        UIMenuItemView *v = new UIMenuItemView[n > 0 ? n : 1];
        for (i = 0; i < n; i++) {
            const UIMenu::Entry &e = _menu->entry(i);
            v[i].label = e.kind == UIMenu::ENTRY_SEPARATOR ? NULL : &labelOf(i);
            v[i].shortcut = _shortcuts[i].cStr();
            v[i].enabled = e.kind == UIMenu::ENTRY_SEPARATOR || itemEnabled(i);
            v[i].submenu = e.kind == UIMenu::ENTRY_SUBMENU;
            v[i].checked = e.kind == UIMenu::ENTRY_COMMAND && _commands->checked(e.command);
            v[i].icon = e.kind == UIMenu::ENTRY_COMMAND ? _commands->icon(e.command)
                                                       : UI_ICON_NONE;
        }
        return v;
    }

    /* Size including the shadow. */
    UISize fullSize(const UILook *look) const
    {
        UIMenuItemView *v = views();
        UISize frame = look->menuPopupSize(v, _menu->count());
        UISize shadow = look->shadowSize();
        delete[] v;
        return UISize(frame.w + shadow.w, frame.h + shadow.h);
    }

    UIRect frame() const
    {
        const UILook *l = look();
        UISize s = l ? l->shadowSize() : UISize(0, 0);
        return UIRect(0, 0, rect().w - s.w, rect().h - s.h);
    }

    /* Item at a local point, or -1. */
    int itemAt(int x, int y) const
    {
        const UILook *l = look();
        if (!l || !frame().contains(x, y)) {
            return -1;
        }
        UIMenuItemView *v = views();
        int i = l->menuPopupItemAt(v, _menu->count(), y);
        delete[] v;
        return i;
    }

    /* Local y of an item. */
    int itemY(int i) const
    {
        const UILook *l = look();
        UIMenuItemView *v;
        int y;
        if (!l) {
            return i;
        }
        v = views();
        y = l->menuPopupItemY(v, i);
        delete[] v;
        return y;
    }

    virtual bool containsPoint(int x, int y) const { return frame().contains(x, y); }

    virtual void paint(UIPaintContext &ctx)
    {
        UIMenuItemView *v = views();
        ctx.look->paintMenuPopup(ctx, frame(), v, _menu->count(), _selected);
        delete[] v;
    }

private:
    UIMenu         *_menu;
    UICommandTable *_commands;
    int             _selected;
    UIString       *_shortcuts;   /* formatted shortcut per entry */
};

/* ======================================================================== */
/* Session                                                                  */
/* ======================================================================== */

UIMenuSession::UIMenuSession(UICommandTable *commands)
    : _commands(commands), _depth(0), _armed(false)
{
}

UIMenuSession::~UIMenuSession()
{
}

UIMenu *UIMenuSession::menuAt(int level) const
{
    return level >= 0 && level < _depth ? _popups[level]->menu() : NULL;
}

int UIMenuSession::selectedAt(int level) const
{
    return level >= 0 && level < _depth ? _popups[level]->selected() : -1;
}

void UIMenuSession::finish(UICommandId command)
{
    UICommandTable *commands = _commands;
    finishing();
    dismiss();   /* restores the focus before the command runs */
    if (!command.empty()) {
        commands->execute(command);
    }
}

void UIMenuSession::openPopup(UIMenu *menu, UIPoint at)
{
    const UILook *l = look();
    UIMenuPopup *p;
    UISize size;
    UIRect area = localRect();

    if (!l || _depth == MAX_DEPTH || menu->count() == 0) {
        return;
    }
    p = new UIMenuPopup(menu, _commands);
    size = p->fullSize(l);
    /* Keep the popup on screen. */
    at.x = CORE_MAX(CORE_MIN(at.x, area.right() - size.w), 0);
    at.y = CORE_MAX(CORE_MIN(at.y, area.bottom() - size.h), 0);
    p->setRect(UIRect(at.x, at.y, size.w, size.h));
    addChild(p);
    _popups[_depth++] = p;
}

void UIMenuSession::closePopups(int keep)
{
    while (_depth > keep) {
        UIMenuPopup *p = _popups[--_depth];
        removeChild(p);
        delete p;
    }
}

int UIMenuSession::levelOf(const UIMenuPopup *p) const
{
    int level = 0;
    while (_popups[level] != p) {
        level++;
    }
    return level;
}

/* ---- Hooks -------------------------------------------------------------- */

void UIMenuSession::escapeLastLevel()
{
    finish(UICommandId());
}

void UIMenuSession::moveSideways(int dir)
{
    CORE_UNUSED(dir);
}

void UIMenuSession::openFromKeyboard()
{
}

bool UIMenuSession::altHotkey(uint32_t cp)
{
    CORE_UNUSED(cp);
    return false;
}

void UIMenuSession::hotkeyWithoutPopup(uint32_t cp)
{
    CORE_UNUSED(cp);
}

bool UIMenuSession::mouseOutside(const UIMouseEvent &e)
{
    CORE_UNUSED(e);
    return false;
}

bool UIMenuSession::closesMenus(UICommandId id) const
{
    CORE_UNUSED(id);
    return false;
}

void UIMenuSession::finishing()
{
}

/* ---- Input -------------------------------------------------------------- */

bool UIMenuSession::onKey(const UIKeyEvent &e)
{
    UIMenuPopup *p = top();

    switch (e.scancode) {
    case PLAT_SCANCODE_ESCAPE:
        if (_depth > 1) {
            closePopups(_depth - 1);
        } else {
            escapeLastLevel();
        }
        return true;
    case PLAT_SCANCODE_LEFT:
    case PLAT_SCANCODE_RIGHT: {
        int dir = e.scancode == PLAT_SCANCODE_LEFT ? -1 : 1;
        if (_depth > 1 && dir < 0) {
            closePopups(_depth - 1);
        } else if (p && dir > 0 && p->isSubmenu(p->selected())) {
            activateItem(p, p->selected());
        } else {
            moveSideways(dir);
        }
        return true;
    }
    case PLAT_SCANCODE_UP:
    case PLAT_SCANCODE_DOWN:
        if (!p) {
            openFromKeyboard();
        } else {
            p->move(e.scancode == PLAT_SCANCODE_UP ? -1 : 1);
        }
        return true;
    case PLAT_SCANCODE_HOME:
    case PLAT_SCANCODE_END:
        if (p) {
            p->select(-1);
            p->move(e.scancode == PLAT_SCANCODE_HOME ? 1 : -1);
        }
        return true;
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        if (!p) {
            openFromKeyboard();
        } else if (p->selected() >= 0) {
            activateItem(p, p->selected());
        }
        return true;
    default:
        break;
    }
    if ((e.modifiers & PLAT_MOD_ALT) && PLAT_KEY_IS_CHAR(e.key) &&
        altHotkey(UIHotkeyLabel::fold(e.key))) {
        return true;
    }
    /* A command shortcut closes the menus and runs the command. */
    {
        UICommandId id = _commands->findShortcut(e.key, e.modifiers);
        if (!id.empty()) {
            finish(closesMenus(id) ? UICommandId() : id);
            return true;
        }
    }
    return true;   /* the session swallows every other key */
}

bool UIMenuSession::onText(uint32_t cp, uint32_t modifiers)
{
    UIMenuPopup *p = top();
    uint32_t key = UIHotkeyLabel::fold(cp);
    /* Text typed with Alt/Ctrl is the echo of a shortcut (e.g. the 'f' of
     * the Alt+F that opened a menu), not an item hotkey. */
    if (modifiers & (PLAT_MOD_ALT | PLAT_MOD_CTRL)) {
        return true;
    }
    if (!p) {
        hotkeyWithoutPopup(key);
    } else {
        int i = p->findHotkey(key);
        if (i >= 0) {
            p->select(i);
            activateItem(p, i);
        }
    }
    return true;
}

bool UIMenuSession::onMouse(const UIMouseEvent &e)
{
    int level = -1, item = -1;

    findPopupItem(e.x, e.y, &level, &item);
    if (e.kind == UI_MOUSE_MOVE || e.kind == UI_MOUSE_DOWN) {
        _armed = true;
    }
    if (level < 0 && mouseOutside(e)) {
        return true;
    }
    switch (e.kind) {
    case UI_MOUSE_DOWN:
        if (level >= 0) {
            hoverItem(level, item);
        } else {
            finish(UICommandId());   /* outside: close (the press is consumed) */
        }
        return true;
    case UI_MOUSE_MOVE:
        if (level >= 0) {
            hoverItem(level, item);
        }
        return true;
    case UI_MOUSE_UP:
        /* Releasing on an item runs it, also after dragging to it. */
        if (_armed && level >= 0 && item >= 0 && _popups[level]->selectable(item)) {
            activateItem(_popups[level], item);
        }
        return true;
    default:
        return true;
    }
}

/* The pointer is over `item` of popup `level`: it is selected, and a
 * submenu entry opens its menu (kept open while the pointer stays on the
 * entry, so it can be reached); deeper menus of other entries close. */
void UIMenuSession::hoverItem(int level, int item)
{
    UIMenuPopup *p = _popups[level];
    p->select(item);
    if (p->isSubmenu(item)) {
        activateItem(p, item);
    } else {
        closePopups(level + 1);
    }
}

/* Topmost popup item under a local point. */
void UIMenuSession::findPopupItem(int x, int y, int *level, int *item) const
{
    int i;
    for (i = _depth - 1; i >= 0; i--) {
        const UIRect &r = _popups[i]->rect();
        if (_popups[i]->containsPoint(x - r.x, y - r.y)) {
            *level = i;
            *item = _popups[i]->itemAt(x - r.x, y - r.y);
            return;
        }
    }
}

void UIMenuSession::activateItem(UIMenuPopup *p, int i)
{
    const UIMenu::Entry &e = p->menu()->entry(i);
    if (e.kind == UIMenu::ENTRY_SUBMENU) {
        int level = levelOf(p);
        if (_depth > level + 1 && _popups[level + 1]->menu() == e.submenu) {
            return;   /* already open: keep it (and its selection) */
        }
        closePopups(level + 1);
        openPopup(e.submenu, UIPoint(p->rect().x + p->frame().w - 1,
                                     p->rect().y + p->itemY(i)));
    } else if (e.kind == UIMenu::ENTRY_COMMAND && p->itemEnabled(i)) {
        finish(e.command);
    }
}
