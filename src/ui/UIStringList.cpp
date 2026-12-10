#include "ui/UIStringList.h"

#include "core/str.h"
#include "ui/UIHotkeyLabel.h"

UIStringList::UIStringList()
{
    core_array_init(&_items, sizeof(UIString *));
}

UIStringList::~UIStringList()
{
    clear();
    core_array_fini(&_items);
}

int UIStringList::add(const char *utf8)
{
    UIString *s = new UIString(utf8);
    core_array_append(&_items, &s);
    return count() - 1;
}

void UIStringList::insert(int index, const char *utf8)
{
    UIString *s = new UIString(utf8);
    core_array_insert(&_items, (size_t)index, &s);
}

void UIStringList::set(int index, const char *utf8)
{
    (*CORE_ARRAY_AT(&_items, UIString *, index))->set(utf8);
}

void UIStringList::removeAt(int index)
{
    delete *CORE_ARRAY_AT(&_items, UIString *, (size_t)index);
    core_array_remove(&_items, (size_t)index);
}

bool UIStringList::putFirst(const char *utf8, int max)
{
    int at = find(utf8);
    if (at == 0) {
        return false;
    }
    if (at > 0) {
        removeAt(at);
    }
    insert(0, utf8);
    while (count() > max) {
        removeAt(count() - 1);
    }
    return true;
}

void UIStringList::clear()
{
    size_t i;
    for (i = 0; i < _items.count; i++) {
        delete *CORE_ARRAY_AT(&_items, UIString *, i);
    }
    core_array_clear(&_items);
}

void UIStringList::assign(const UIStringList &other)
{
    int i;
    if (&other == this) {
        return;
    }
    clear();
    for (i = 0; i < other.count(); i++) {
        add(other.at(i).cStr());
    }
}

static const UIString &itemAt(int index, const void *user)
{
    return static_cast<const UIStringList *>(user)->at(index);
}

int UIStringList::findByInitial(uint32_t key, int after) const
{
    return findByInitial(count(), itemAt, this, key, after);
}

int UIStringList::findByInitial(int count, TextAt text, const void *user, uint32_t key,
                                int after)
{
    int i;
    for (i = 1; i <= count; i++) {
        int k = (after + i + count) % count;
        const UIString &s = text(k, user);
        uint32_t first;
        if (!s.empty()) {
            core_utf8_decode(s.cStr(), s.length(), &first);
            if (UIHotkeyLabel::fold(first) == key) {
                return k;
            }
        }
    }
    return -1;
}

int UIStringList::find(const char *utf8) const
{
    int i;
    for (i = 0; i < count(); i++) {
        if (at(i).equals(utf8)) {
            return i;
        }
    }
    return -1;
}
