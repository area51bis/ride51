#include "ui/widgets/UITabControl.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"

UITabControl::UITabControl() : _current(-1)
{
    core_array_init(&_tabs, sizeof(Tab));
    setFocusable(true);
}

UITabControl::~UITabControl()
{
    size_t i;
    for (i = 0; i < _tabs.count; i++) {
        delete CORE_ARRAY_AT(&_tabs, Tab, i)->label;   /* the pages are children */
    }
    core_array_fini(&_tabs);
}

/* ---- Tabs -------------------------------------------------------------- */

int UITabControl::addTab(const char *label, UIWidget *page)
{
    Tab t;
    t.label = new UIHotkeyLabel(label);
    t.page = page;
    core_array_append(&_tabs, &t);
    addChild(page);
    page->setRect(pageRect());
    page->setVisible(false);
    if (_current < 0) {
        setCurrent(0);
    }
    invalidate();
    return count() - 1;
}

UIWidget *UITabControl::page(int index) const
{
    return tab(index).page;
}

const UIHotkeyLabel &UITabControl::tabLabel(int index) const
{
    return *tab(index).label;
}

void UITabControl::setCurrent(int index)
{
    UIScreen *s = screen();
    if (index < 0 || index >= count() || index == _current) {
        return;
    }
    if (_current >= 0) {
        UIWidget *old = page(_current);
        if (s && s->focus() && old->isAncestorOf(s->focus())) {
            setFocus();   /* the focus must not stay on a hidden page */
        }
        old->setVisible(false);
    }
    _current = index;
    page(index)->setVisible(true);
    keepCurrentShown();
    invalidate();
}

void UITabControl::choose(int index)
{
    int old = _current;
    setCurrent(index);
    if (_current != old) {
        notify(UI_NOTIFY_CHANGED);
    }
}

void UITabControl::cycle(int dir)
{
    if (count() > 0) {
        choose((_current + dir + count()) % count());
    }
}

/* ---- Geometry ---------------------------------------------------------- */

UIRect UITabControl::pageRect() const
{
    const UILook *l = look();
    return l ? l->tabPageRect(localRect()) : localRect();
}

int *UITabControl::tabWidths(int *room) const
{
    const UILook *l = look();
    int *widths, i;
    if (!l) {
        return NULL;
    }
    widths = new int[count() > 0 ? count() : 1];
    for (i = 0; i < count(); i++) {
        widths[i] = l->tabWidth(tabLabel(i));
    }
    *room = l->tabStripRect(localRect()).w - l->tabStripStart();
    return widths;
}

int UITabControl::lastShown() const
{
    int room, last;
    int *widths = tabWidths(&room);
    if (!widths) {
        return count() - 1;
    }
    last = _strip.lastShown(widths, count(), room);
    delete[] widths;
    return last;
}

void UITabControl::keepCurrentShown()
{
    int room;
    int *widths = tabWidths(&room);
    if (widths && _strip.keepShown(widths, count(), _current, room)) {
        invalidate();
    }
    delete[] widths;
}

int UITabControl::tabAt(int x, int y) const
{
    const UILook *l = look();
    UIRect strip;
    int room, i;
    int *widths;
    if (!l) {
        return -1;
    }
    strip = l->tabStripRect(localRect());
    if (!strip.contains(x, y)) {
        return -1;
    }
    widths = tabWidths(&room);
    i = _strip.tabAt(widths, count(), room, x - strip.x - l->tabStripStart());
    delete[] widths;
    return i;
}

void UITabControl::layout()
{
    int i;
    for (i = 0; i < count(); i++) {
        page(i)->setRect(pageRect());
    }
    keepCurrentShown();
}

/* ---- Painting ---------------------------------------------------------- */

void UITabControl::paint(UIPaintContext &ctx)
{
    int first = _strip.first(), last = lastShown(), n = count() > 0 ? last - first + 1 : 0, i;
    const UIHotkeyLabel **labels = new const UIHotkeyLabel *[n > 0 ? n : 1];
    UITabStripView v;

    for (i = 0; i < n; i++) {
        labels[i] = &tabLabel(first + i);
    }
    v.labels = labels;
    v.count = n;
    v.current = _current >= first && _current <= last ? _current - first : -1;
    v.moreBefore = first > 0;
    v.moreAfter = last < count() - 1;
    v.state = UILook::controlState(*this, false);
    ctx.look->paintTabControl(ctx, localRect(), v);
    delete[] labels;
}

/* ---- Events ------------------------------------------------------------ */

bool UITabControl::onKey(const UIKeyEvent &e)
{
    const uint32_t mods = e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT);
    UIScreen *s = screen();

    /* From anywhere inside: keys the focused control left unhandled. */
    if (mods == PLAT_MOD_CTRL || mods == (PLAT_MOD_CTRL | PLAT_MOD_SHIFT)) {
        switch (e.scancode) {
        case PLAT_SCANCODE_TAB:
            cycle(mods & PLAT_MOD_SHIFT ? -1 : 1);
            return true;
        case PLAT_SCANCODE_PAGEDOWN:
            cycle(1);
            return true;
        case PLAT_SCANCODE_PAGEUP:
            cycle(-1);
            return true;
        default:
            return false;
        }
    }
    /* On the strip itself. */
    if (mods != 0 || !hasFocus()) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_LEFT:
        choose(CORE_MAX(_current - 1, 0));
        return true;
    case PLAT_SCANCODE_RIGHT:
        choose(CORE_MIN(_current + 1, count() - 1));
        return true;
    case PLAT_SCANCODE_HOME:
        choose(0);
        return true;
    case PLAT_SCANCODE_END:
        choose(count() - 1);
        return true;
    case PLAT_SCANCODE_DOWN:
        return _current >= 0 && s && s->focusFirstIn(page(_current));
    default:
        return false;
    }
}

bool UITabControl::onMouse(const UIMouseEvent &e)
{
    const UILook *l = look();
    UIRect strip;
    int i;

    if (e.kind != UI_MOUSE_DOWN || e.button != PLAT_MOUSE_LEFT || !l) {
        return false;
    }
    strip = l->tabStripRect(localRect());
    if (!strip.contains(e.x, e.y)) {
        return false;
    }
    i = tabAt(e.x, e.y);
    if (i < 0 && e.x < strip.x + l->tabStripStart() && _strip.first() > 0) {
        i = _current - 1;   /* the ◄ mark */
    } else if (i < 0 && e.x >= strip.right() - 1 && lastShown() < count() - 1) {
        i = _current + 1;   /* the ► mark */
    }
    if (i >= 0) {
        choose(i);
    }
    setFocus();
    return true;
}

bool UITabControl::hasHotkey(uint32_t cp) const
{
    int i;
    for (i = 0; i < count(); i++) {
        if (tabLabel(i).hotkey() == cp) {
            return true;
        }
    }
    return false;
}

void UITabControl::activateHotkey(uint32_t cp)
{
    int i;
    for (i = 0; i < count(); i++) {
        if (tabLabel(i).hotkey() == cp) {
            choose(i);
            setFocus();
            return;
        }
    }
}

UISize UITabControl::preferredSize() const
{
    const UILook *l = look();
    UISize pages, outer;
    int tabs = 0, i;
    if (!l) {
        return size();
    }
    for (i = 0; i < count(); i++) {
        UISize p = page(i)->preferredSize();
        pages = UISize(CORE_MAX(pages.w, p.w), CORE_MAX(pages.h, p.h));
        tabs += l->tabWidth(tabLabel(i));
    }
    outer = l->outerSize(&UILook::tabPageRect, pages);
    return UISize(CORE_MAX(outer.w, l->tabStripStart() + tabs), outer.h);
}

UISize UITabControl::minimumSize() const
{
    const UILook *l = look();
    UISize pages;
    if (!l) {
        return size();
    }
    for (int i = 0; i < count(); i++) {
        UISize p = page(i)->minimumSize();
        pages = UISize(CORE_MAX(pages.w, p.w), CORE_MAX(pages.h, p.h));
    }
    return l->outerSize(&UILook::tabPageRect, pages);
}

bool UITabControl::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return true;
}
