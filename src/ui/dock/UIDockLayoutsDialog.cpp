#include "ui/dock/UIDockLayoutsDialog.h"

#include "ui/dock/UIDockArea.h"

/* The buttons' own commands, handled here. */
#define CMD_APPLY  "ui.dock.layouts.apply"
#define CMD_DELETE "ui.dock.layouts.delete"

enum { LIST_CHARS = 30, LIST_LINES = 8 };

UIDockLayoutsDialog::UIDockLayoutsDialog(UIDockArea *area)
    : UIDialog("Layouts"), _area(area), _list(new UIListBox()),
      _apply(new UIButton("&Apply", CMD_APPLY)), _delete(new UIButton("&Delete", CMD_DELETE))
{
    UIBox *row = new UIBox(UI_HORIZONTAL), *actions = new UIBox(UI_VERTICAL);
    _list->setFramed(true);
    _list->setTextSize(LIST_CHARS, LIST_LINES);
    row->add(_list);
    actions->add(_apply, -1, UI_ALIGN_FILL);
    actions->add(_delete, -1, UI_ALIGN_FILL);
    row->add(actions, -1, UI_ALIGN_START);
    add(row);
    addButton(new UIButton("Close", UI_COMMAND_CANCEL));
    _apply->setDefault(true);
    fill(0);
}

void UIDockLayoutsDialog::fill(int selected)
{
    int i, n = _area->namedLayoutCount();
    _list->clear();
    for (i = 0; i < n; i++) {
        _list->addItem(_area->namedLayoutName(i).cStr());
    }
    _list->setSelected(n > 0 ? CORE_CLAMP(selected, 0, n - 1) : -1);
    _apply->setEnabled(n > 0);
    _delete->setEnabled(n > 0);
}

bool UIDockLayoutsDialog::onNotify(const UINotification &n)
{
    int at = _list->selected();
    bool apply = (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_APPLY)) ||
                 (n.kind == UI_NOTIFY_ACTIVATED && n.source == _list);
    if (apply && at >= 0) {
        end(UI_COMMAND_OK);
        _area->applyNamedLayout(at);
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_DELETE)) {
        if (at >= 0) {
            _area->deleteNamedLayout(at);
            fill(at);
        }
        return true;
    }
    return UIDialog::onNotify(n);
}
