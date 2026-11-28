#include "ui/widgets/UIInputDialog.h"

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"

/* Label: [field]; OK, Cancel. */
UIInputDialog::UIInputDialog(const char *title, const char *label, const char *text, int chars,
                             int maxLength)
    : UIDialog(title), _field(new UITextInput(maxLength))
{
    UIGrid *form = new UIGrid();
    form->addRow(new UILabel(label, _field), _field);
    add(form);
    _field->setText(text);
    _field->setTextSize(chars, 1);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    setInitialFocus(_field);
}

bool UIInputDialog::canEnd(UICommandId result)
{
    return result != UI_COMMAND_OK || accept(_field->text().cStr());
}

bool UIInputDialog::accept(const char *text)
{
    (void)text;
    return true;
}
