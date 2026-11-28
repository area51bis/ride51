#include "ui/widgets/UICommandStrip.h"

#include "ui/UIScreen.h"

UICommandStrip::UICommandStrip(UICommandTable *commands) : _commands(commands), _pressed(-1)
{
    core_array_init(&_items, sizeof(Item *));
}

UICommandStrip::~UICommandStrip()
{
    clear();
    core_array_fini(&_items);
}

void UICommandStrip::clear()
{
    size_t i;
    for (i = 0; i < _items.count; i++) {
        delete *CORE_ARRAY_AT(&_items, Item *, i);
    }
    core_array_clear(&_items);
    _pressed = -1;
    invalidate();
}

void UICommandStrip::addItem(UICommandId id, const char *text, bool separator)
{
    Item *it = new Item();
    it->id = id;
    it->text.set(text ? text : "");
    it->separator = separator;
    it->shownEnabled = false;
    core_array_append(&_items, &it);
    invalidate();
}

int UICommandStrip::shownCount() const
{
    return itemCount();
}

int UICommandStrip::itemX(int i) const
{
    const UILook *l = look();
    int k, x;
    if (!l) {
        return 0;
    }
    x = firstItemX(*l);
    for (k = 0; k < i; k++) {
        x += itemWidth(*l, k);
    }
    return x;
}

int UICommandStrip::itemAt(int x) const
{
    const UILook *l = look();
    int i, start, n = shownCount();
    if (!l) {
        return -1;
    }
    start = firstItemX(*l);
    for (i = 0; i < n; i++) {
        int w = itemWidth(*l, i);
        if (x >= start && x < start + w) {
            return isSeparator(i) ? -1 : i;
        }
        start += w;
    }
    return -1;
}

bool UICommandStrip::pressOutsideItems(const UIMouseEvent &e)
{
    CORE_UNUSED(e);
    return false;
}

bool UICommandStrip::onMouse(const UIMouseEvent &e)
{
    int i;
    switch (e.kind) {
    case UI_MOUSE_DOWN:
        if (e.button != PLAT_MOUSE_LEFT) {
            return false;
        }
        _pressed = itemAt(e.x);
        if (_pressed < 0) {
            return pressOutsideItems(e);
        }
        invalidate();
        return true;
    case UI_MOUSE_UP:
        i = _pressed;
        if (i < 0) {
            return false;
        }
        _pressed = -1;
        invalidate();
        if (localRect().contains(e.x, e.y) && itemAt(e.x) == i) {
            _commands->execute(itemCommand(i));
        }
        return true;
    default:
        return false;
    }
}

void UICommandStrip::painting()
{
    UIScreen *s = screen();
    int i;
    if (s) {
        s->watchCommands(this);
    }
    for (i = 0; i < itemCount(); i++) {
        Item &it = item(i);
        it.shownEnabled = !it.separator && _commands->enabled(it.id);
    }
}

void UICommandStrip::refreshCommandState()
{
    int i;
    for (i = 0; i < itemCount(); i++) {
        const Item &it = item(i);
        if (!it.separator && _commands->enabled(it.id) != it.shownEnabled) {
            invalidate();
            return;
        }
    }
}
