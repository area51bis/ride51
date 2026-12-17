/*
 * ui/widgets/UIMessageBox.h - A dialog that shows a message and asks for
 * one of a few standard answers (spec §4.3).
 *
 * The text is wrapped to at most MAX_TEXT_CHARS characters; the buttons go
 * in the dialog's button row, in the order OK, Yes, No, Cancel, and the
 * first one is the default. Each button returns its
 * standard command; Esc and the close button return UI_COMMAND_CANCEL, also
 * when there is no Cancel button.
 *
 * Button labels are English source strings ("&OK", "&Yes"…), the keys of
 * the future translation catalogs (03 §9); a box may give its own, each
 * button's in their order ("&Trust project" for Yes), as a question whose
 * answers are actions names them (IntelliJ's "Trust and Open Project?").
 */
#ifndef UI_WIDGETS_MESSAGE_BOX_H
#define UI_WIDGETS_MESSAGE_BOX_H

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIStaticText.h"

/* The buttons of a message box (bits). */
enum UIMessageButtons {
    UI_MESSAGE_OK     = 1 << 0,
    UI_MESSAGE_YES    = 1 << 1,
    UI_MESSAGE_NO     = 1 << 2,
    UI_MESSAGE_CANCEL = 1 << 3,
    UI_MESSAGE_OK_CANCEL = UI_MESSAGE_OK | UI_MESSAGE_CANCEL,
    UI_MESSAGE_YES_NO = UI_MESSAGE_YES | UI_MESSAGE_NO,
    UI_MESSAGE_YES_NO_CANCEL = UI_MESSAGE_YES | UI_MESSAGE_NO | UI_MESSAGE_CANCEL
};

class UIMessageBox : public UIDialog {
public:
    enum { MAX_TEXT_CHARS = 56, MAX_BUTTONS = 4 };

    /* `buttons`: UIMessageButtons bits; none means OK. `labels`: the buttons' own, in their
     * order (NULL, or a NULL label: the standard one). */
    UIMessageBox(const char *title, const char *text, unsigned buttons,
                 const char *const *labels = NULL);

    /* Shows a message box centred over `over` and returns the answer. */
    static UICommandId show(UIWidget *over, const char *title, const char *text,
                            unsigned buttons, const char *const *labels = NULL);

    UIStaticText *textWidget() const { return _text; }
    int           buttonCount() const { return _buttonCount; }
    UIButton     *button(int i) const { return _buttons[i]; }

private:
    UIStaticText *_text;
    UIButton     *_buttons[MAX_BUTTONS];
    int           _buttonCount;
};

#endif /* UI_WIDGETS_MESSAGE_BOX_H */
