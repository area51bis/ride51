#include "RideDosDrivesDialog.h"

#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIInputDialog.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>

/* The buttons' own commands, handled here. */
#define CMD_MOUNT   "drives.mount"
#define CMD_UNMOUNT "drives.unmount"

enum { LIST_CHARS = 60, LIST_LINES = 8, WHERE_CHARS = 30 };

RideDosDrivesDialog::RideDosDrivesDialog(Front *front)
    : UIDialog("Drives"), _f(front), _list(new UIListBox()),
      _mount(new UIButton("&Mount...", CMD_MOUNT)), _unmount(new UIButton("&Unmount", CMD_UNMOUNT))
{
    UIBox *row = new UIBox(UI_HORIZONTAL), *actions = new UIBox(UI_VERTICAL);
    _list->setFramed(true);
    _list->setTextSize(LIST_CHARS, LIST_LINES);
    row->add(_list);
    actions->add(_mount, -1, UI_ALIGN_FILL);
    actions->add(_unmount, -1, UI_ALIGN_FILL);
    row->add(actions, -1, UI_ALIGN_START);
    add(row);
    addButton(new UIButton("Close", UI_COMMAND_CANCEL));
    _mount->setDefault(true);
    fill(0);
}

void RideDosDrivesDialog::fill(int selected)
{
    int i, n = (int)dos_mount_count(_f->dos);
    _list->clear();
    for (i = 0; i < n; i++) {
        DosMountInfo info;
        char line[DOS_WHERE_MAX + 300];
        dos_mount_get(_f->dos, (size_t)i, &info);
        snprintf(line, sizeof line, "%-12s %s%s", info.where, info.host_dir,
                 info.read_only ? " (read only)" : "");
        _list->addItem(line);
    }
    _list->setSelected(n > 0 ? CORE_CLAMP(selected, 0, n - 1) : -1);
    _unmount->setEnabled(n > 0);
}

void RideDosDrivesDialog::mount()
{
    UIFileDialog folder(UIFileDialog::MODE_FOLDER, "Directory to mount");
    char where[DOS_WHERE_MAX];
    CoreError err;
    if (folder.exec(this) != UI_COMMAND_OK) {
        return;
    }
    front_mount_point(_f, folder.path().cStr(), where);
    UIInputDialog ask("Mount", "&At (drive:\\directory):", where, WHERE_CHARS,
                      DOS_WHERE_MAX - 1);
    if (ask.exec(this) != UI_COMMAND_OK) {
        return;
    }
    if (dos_mount(_f->dos, ask.text().cStr(), folder.path().cStr(), false, &err) !=
        CORE_STATUS_OK) {
        UIMessageBox::show(this, "Mount", err.message, UI_MESSAGE_OK);
        return;
    }
    fill((int)dos_mount_count(_f->dos) - 1);
}

void RideDosDrivesDialog::unmount()
{
    int at = _list->selected();
    DosMountInfo info;
    CoreError err;
    if (at < 0) {
        return;
    }
    dos_mount_get(_f->dos, (size_t)at, &info);
    if (dos_unmount(_f->dos, info.where, &err) != CORE_STATUS_OK) {
        UIMessageBox::show(this, "Unmount", err.message, UI_MESSAGE_OK);
    }
    fill(at);
}

bool RideDosDrivesDialog::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_MOUNT)) {
        mount();
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_UNMOUNT)) {
        unmount();
        return true;
    }
    return UIDialog::onNotify(n);
}
