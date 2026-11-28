/*
 * ui/widgets/UIInputDialog.h - Asks for one line of text: a label and its
 * field, OK and Cancel. accept() says whether the text lets OK end it (a
 * subclass checks its form); Cancel always ends it.
 *
 * Ownership: owns its controls. Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_INPUT_DIALOG_H
#define UI_WIDGETS_INPUT_DIALOG_H

#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UITextInput.h"

class UIInputDialog : public UIDialog {
public:
    /* `chars` wide, at most `maxLength` long, starting with `text`. */
    UIInputDialog(const char *title, const char *label, const char *text, int chars,
                  int maxLength);

    UITextInput    *field() const { return _field; }
    const UIString &text() const { return _field->text(); }

protected:
    virtual bool canEnd(UICommandId result);
    /* Whether OK may end the dialog with `text`; any text by default. */
    virtual bool accept(const char *text);

private:
    UITextInput *_field;
};

#endif /* UI_WIDGETS_INPUT_DIALOG_H */
