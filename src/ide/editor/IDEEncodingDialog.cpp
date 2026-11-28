#include "ide/editor/IDEEncodingDialog.h"

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIStaticText.h"

/* message; Encoding: [list]; the buttons of the mode. */
IDEEncodingDialog::IDEEncodingDialog(Mode mode, const char *message, CoreTextEncoding encoding)
    : UIDialog("File encoding"), _list(new UIComboBox())
{
    UIGrid *form = new UIGrid();
    int     i;

    for (i = 0; i < CORE_TEXT_ENCODING_COUNT; i++) {
        _list->addItem(core_text_encoding_name((CoreTextEncoding)i));
    }
    _list->setSelected((int)encoding);
    add(new UIStaticText(message));
    form->addRow(new UILabel("&Encoding:", _list), _list);
    add(form);
    if (mode == OPEN) {
        addButton(new UIButton("&Open", UI_COMMAND_OK))->setDefault(true);
    } else {
        addButton(new UIButton("&Reload", IDE_COMMAND_ENCODING_RELOAD))->setDefault(true);
        addButton(new UIButton("Con&vert", IDE_COMMAND_ENCODING_CONVERT));
    }
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    setInitialFocus(_list);
}

bool IDEEncodingDialog::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && (n.command == IDE_COMMAND_ENCODING_RELOAD ||
                                        n.command == IDE_COMMAND_ENCODING_CONVERT)) {
        end(n.command);
        return true;
    }
    return UIDialog::onNotify(n);
}
