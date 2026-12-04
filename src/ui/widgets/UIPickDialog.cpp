#include "ui/widgets/UIPickDialog.h"

#include "ui/text/UINameMatch.h"
#include "ui/widgets/UIButton.h"

UIPickDialog::UIPickDialog(const char *title, const UICompletions &items)
    : UIDialog(title), _items(items), _field(new UITextInput()), _list(new UICompletionList()),
      _picked(-1)
{
    core_array_init(&_order, sizeof(int));
    _field->setTextSize(LIST_CHARS, 1);
    _list->setFramed(true);
    _list->setActive(true);   /* the field has the focus; the list is in use */
    _list->setTextSize(LIST_CHARS, LIST_ROWS);
    add(_field);
    add(_list, 1);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    setInitialFocus(_field);
    filter();
}

UIPickDialog::~UIPickDialog()
{
    core_array_fini(&_order);
}

void UIPickDialog::filter()
{
    const UIString &text = _field->text();
    UINameMatch::filter(_items, core_str_make(text.cStr(), text.length()), &_order);
    _list->setItems(&_items, &_order, _order.count > 0 ? 0 : -1);
}

void UIPickDialog::setFilter(const char *text)
{
    _field->setText(text);
    _field->selectAll();
    filter();
}

bool UIPickDialog::onKey(const UIKeyEvent &e)
{
    if (!(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT)) &&
        (e.scancode == PLAT_SCANCODE_UP || e.scancode == PLAT_SCANCODE_DOWN ||
         e.scancode == PLAT_SCANCODE_PAGEUP || e.scancode == PLAT_SCANCODE_PAGEDOWN)) {
        return _list->onKey(e);
    }
    return UIDialog::onKey(e);
}

bool UIPickDialog::onNotify(const UINotification &n)
{
    if (n.source == _field && n.kind == UI_NOTIFY_CHANGED) {
        filter();
        return true;
    }
    if (n.source == _list && n.kind == UI_NOTIFY_ACTIVATED) {
        end(UI_COMMAND_OK);
        return true;
    }
    return UIDialog::onNotify(n);
}

bool UIPickDialog::canEnd(UICommandId result)
{
    _picked = _list->itemOf(_list->selected());
    return result != UI_COMMAND_OK || _picked >= 0;
}
