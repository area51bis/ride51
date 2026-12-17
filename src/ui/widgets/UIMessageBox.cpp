#include "ui/widgets/UIMessageBox.h"

#include "ui/UILook.h"

struct MessageButton {
    unsigned    flag;
    const char *label;
    const char *command;   /* plain pointer: the table needs no constructor */
};

/* Display order. */
static const MessageButton BUTTONS[] = {
    { UI_MESSAGE_OK, "&OK", UI_COMMAND_OK },
    { UI_MESSAGE_YES, "&Yes", UI_COMMAND_YES },
    { UI_MESSAGE_NO, "&No", UI_COMMAND_NO },
    { UI_MESSAGE_CANCEL, "&Cancel", UI_COMMAND_CANCEL }
};

UIMessageBox::UIMessageBox(const char *title, const char *text, unsigned buttons,
                           const char *const *labels)
    : UIDialog(title), _text(new UIStaticText(text)), _buttonCount(0)
{
    size_t i;

    setResizable(false);   /* a message, not a view to make larger */
    if ((buttons & (UI_MESSAGE_OK | UI_MESSAGE_YES_NO_CANCEL)) == 0) {
        buttons = UI_MESSAGE_OK;
    }
    _text->setTextSize(MAX_TEXT_CHARS, 0);
    add(_text);
    for (i = 0; i < CORE_ARRAY_COUNT(BUTTONS); i++) {
        if (buttons & BUTTONS[i].flag) {
            const char *label = labels != NULL && labels[_buttonCount] != NULL
                                    ? labels[_buttonCount]
                                    : BUTTONS[i].label;
            _buttons[_buttonCount++] = addButton(new UIButton(label, BUTTONS[i].command));
        }
    }
    _buttons[0]->setDefault(true);
}

UICommandId UIMessageBox::show(UIWidget *over, const char *title, const char *text,
                               unsigned buttons, const char *const *labels)
{
    UIMessageBox box(title, text, buttons, labels);
    return box.exec(over);
}
