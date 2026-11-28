/*
 * ui/dock/UIDockNameDialog.h - Asks for the name of a layout to save
 * (ui.dock.saveLayout, 03 §6). OK needs a name.
 */
#ifndef UI_DOCK_DOCK_NAME_DIALOG_H
#define UI_DOCK_DOCK_NAME_DIALOG_H

#include "ui/widgets/UIInputDialog.h"

class UIDockNameDialog : public UIInputDialog {
public:
    UIDockNameDialog();

    const UIString &name() const { return text(); }

protected:
    virtual bool accept(const char *text);
};

#endif /* UI_DOCK_DOCK_NAME_DIALOG_H */
