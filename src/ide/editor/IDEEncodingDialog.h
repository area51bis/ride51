/*
 * ide/editor/IDEEncodingDialog.h - Asks for the encoding of a file (A-11):
 * when a file is not UTF-8 and is being opened (OPEN: Open, Cancel), or
 * from File > File properties > Encoding (CHANGE: Reload reads the file
 * again in that encoding, Convert keeps the text and saves it in that
 * encoding, Cancel).
 *
 * Ownership: owns its controls. Thread-safety: UI thread only.
 */
#ifndef IDE_EDITOR_ENCODING_DIALOG_H
#define IDE_EDITOR_ENCODING_DIALOG_H

#include "core/textcodec.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"

#define IDE_COMMAND_ENCODING_RELOAD  "ide.encoding.reload"
#define IDE_COMMAND_ENCODING_CONVERT "ide.encoding.convert"

class IDEEncodingDialog : public UIDialog {
public:
    enum Mode { OPEN, CHANGE };

    /* `message` says why it asks; `encoding` is chosen first. */
    IDEEncodingDialog(Mode mode, const char *message, CoreTextEncoding encoding);

    CoreTextEncoding encoding() const { return (CoreTextEncoding)_list->selected(); }
    UIComboBox      *list() const { return _list; }

    /* Reload and Convert end the dialog too. */
    virtual bool onNotify(const UINotification &n);

private:
    UIComboBox *_list;
};

#endif /* IDE_EDITOR_ENCODING_DIALOG_H */
