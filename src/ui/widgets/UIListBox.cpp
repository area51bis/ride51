#include "ui/widgets/UIListBox.h"

UIListBox::UIListBox()
{
    core_array_init(&_icons, sizeof(UIIcon));
}

UIListBox::~UIListBox()
{
    core_array_fini(&_icons);
}

int UIListBox::addItem(const char *utf8, UIIcon icon)
{
    int index = _items.add(utf8);
    core_array_append(&_icons, &icon);
    rowsChanged(selected());
    return index;
}

UIIcon UIListBox::icon(int index) const
{
    return *CORE_ARRAY_AT(&_icons, UIIcon, (size_t)index);
}

void UIListBox::setItems(const UIStringList &items)
{
    UIIcon none = UI_ICON_NONE;
    _items.assign(items);
    core_array_clear(&_icons);
    for (int i = 0; i < _items.count(); i++) {
        core_array_append(&_icons, &none);
    }
    setTopItem(0);
    rowsChanged(-1);
}

void UIListBox::clear()
{
    _items.clear();
    core_array_clear(&_icons);
    rowsChanged(-1);
}

void UIListBox::paintRow(UIPaintContext &ctx, const UIRect &r, int row)
{
    UIListRowView v;
    v.text = item(row).cStr();
    v.len = item(row).length();
    v.selected = row == selected();
    v.focused = hasFocus();
    v.enabled = effectivelyEnabled();
    v.icon = icon(row);
    ctx.look->paintListRow(ctx, r, v);
}
