#include "ui/widgets/UICompletionList.h"

#include "ui/UILook.h"
#include "ui/text/UITokenStyle.h"

#include <string.h>

UICompletionList::UICompletionList() : _items(NULL), _order(NULL), _active(false)
{
}

void UICompletionList::setItems(const UICompletions *items, const CoreArray *order, int selected)
{
    _items = items;
    _order = order;
    setTopItem(0);
    rowsChanged(selected < rowCount() ? selected : -1);
}

int UICompletionList::rowCount() const
{
    return _items && _order ? (int)_order->count : 0;
}

int UICompletionList::itemOf(int row) const
{
    return row >= 0 && row < rowCount() ? *CORE_ARRAY_AT(_order, int, (size_t)row) : -1;
}

void UICompletionList::widest(int rows, int *text, int *detail) const
{
    int row, n = rows < 0 ? rowCount() : CORE_MIN(rows, rowCount());
    *text = *detail = 0;
    for (row = 0; row < n; row++) {
        const UICompletion &c = _items->at(itemOf(row));
        int t = (int)core_utf8_count(c.label, c.labelLength) +
                (int)core_utf8_count(c.tail, strlen(c.tail));
        *text = CORE_MAX(*text, t);
        *detail = CORE_MAX(*detail, (int)core_utf8_count(c.detail, strlen(c.detail)));
    }
}

bool UICompletionList::onText(uint32_t codepoint, uint32_t modifiers)
{
    CORE_UNUSED(codepoint);
    CORE_UNUSED(modifiers);
    return false;   /* letters filter the list; they do not jump in it */
}

const UIString &UICompletionList::rowText(int row) const
{
    static const UIString none;
    CORE_UNUSED(row);
    return none;
}

void UICompletionList::paintRow(UIPaintContext &ctx, const UIRect &r, int row)
{
    const UICompletion &c = _items->at(itemOf(row));
    UICompletionRowView v;
    v.badge = UITokenStyle::badge(c.kind);
    v.role = UITokenStyle::role(c.kind);
    v.label = c.label;
    v.labelLen = c.labelLength;
    v.tail = c.tail;
    v.tailLen = strlen(c.tail);
    v.detail = c.detail;
    v.detailLen = strlen(c.detail);
    v.selected = row == selected();
    v.focused = _active || hasFocus();
    v.enabled = effectivelyEnabled();
    ctx.look->paintCompletionRow(ctx, r, v);
}
