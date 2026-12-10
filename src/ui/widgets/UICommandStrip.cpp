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
        Item *it = *CORE_ARRAY_AT(&_items, Item *, i);
        delete it->widget;   /* a child: it leaves the strip */
        while (it != NULL) {
            Item *next = it->next;
            delete it;
            it = next;
        }
    }
    core_array_clear(&_items);
    _pressed = -1;
    invalidate();
}

UICommandStrip::Item *UICommandStrip::make(UICommandId id, const char *text, bool separator,
                                           const UICommandChooser *chooser)
{
    Item *it = new Item();
    it->id = id;
    it->text.set(text ? text : "");
    it->separator = separator;
    it->widget = NULL;
    it->shownEnabled = false;
    it->next = NULL;
    it->chooser = chooser;
    it->painted = it;
    return it;
}

void UICommandStrip::addItem(UICommandId id, const char *text, bool separator)
{
    Item *it = make(id, text, separator, NULL);
    core_array_append(&_items, &it);
    invalidate();
}

void UICommandStrip::addWidget(UIWidget *widget)
{
    Item *it = make(UICommandId(), NULL, false, NULL);
    it->widget = widget;
    addChild(widget);
    core_array_append(&_items, &it);
    invalidate();
}

void UICommandStrip::addAlternative(UICommandId id, const char *text,
                                    const UICommandChooser *chooser)
{
    Item *last;
    CORE_ASSERT(_items.count > 0);
    last = *CORE_ARRAY_AT(&_items, Item *, _items.count - 1);   /* its first command */
    CORE_ASSERT(isCommand(*last));
    while (last->next != NULL) {
        last = last->next;
    }
    last->next = make(id, text, false, chooser);
    invalidate();
}

UICommandStrip::Item *UICommandStrip::shown(Item *it) const
{
    Item *other;
    for (other = it->next; other != NULL; other = other->next) {
        if (other->chooser != NULL ? other->chooser->commandReplaces(other->id)
                                   : _commands->enabled(other->id)) {
            return other;
        }
    }
    return it;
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
            return isCommand(item(i)) ? i : -1;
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
    size_t i;
    if (s) {
        s->watchCommands(this);
    }
    for (i = 0; i < _items.count; i++) {
        Item *first = *CORE_ARRAY_AT(&_items, Item *, i), *on = shown(first);
        first->painted = on;
        on->shownEnabled = isCommand(*on) && _commands->enabled(on->id);
    }
}

/* Repaints when a command shown changed its state, or an item shows another command. */
void UICommandStrip::refreshCommandState()
{
    size_t i;
    for (i = 0; i < _items.count; i++) {
        Item *first = *CORE_ARRAY_AT(&_items, Item *, i), *on = shown(first);
        if (on != first->painted ||
            (isCommand(*on) && _commands->enabled(on->id) != on->shownEnabled)) {
            invalidate();
            return;
        }
    }
}
