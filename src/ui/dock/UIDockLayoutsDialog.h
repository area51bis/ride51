/*
 * ui/dock/UIDockLayoutsDialog.h - The named layouts of a dock area
 * (ui.dock.layouts, 03 §6): the list, with Apply (or Enter, double click)
 * to use the one chosen and Delete to remove it beside it; Close ends.
 */
#ifndef UI_DOCK_DOCK_LAYOUTS_DIALOG_H
#define UI_DOCK_DOCK_LAYOUTS_DIALOG_H

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIListBox.h"

class UIDockArea;

class UIDockLayoutsDialog : public UIDialog {
public:
    explicit UIDockLayoutsDialog(UIDockArea *area);

    virtual bool onNotify(const UINotification &n);

private:
    UIDockArea *_area;
    UIListBox  *_list;
    UIButton   *_apply;
    UIButton   *_delete;

    void fill(int selected);
};

#endif /* UI_DOCK_DOCK_LAYOUTS_DIALOG_H */
