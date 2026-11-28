/*
 * apps/dos51/Dos51DrivesDialog.h - File > Drives...: the directories of
 * the host mounted in the DOS, each where it shows ("C:\MYGAME") and
 * which directory it is, with Mount... and Unmount beside the list; Close
 * ends. Mount... asks for a directory of the host, then where it goes
 * (C:\NAME by default, front_mount_point). Changes take effect at once.
 *
 * Ownership: refers to the front end. Thread-safety: UI thread only.
 */
#ifndef APPS_DOS51_DOS51_DRIVES_DIALOG_H
#define APPS_DOS51_DOS51_DRIVES_DIALOG_H

#include "dos51.h"

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIListBox.h"

class Dos51DrivesDialog : public UIDialog {
public:
    explicit Dos51DrivesDialog(Front *front);

    virtual bool onNotify(const UINotification &n);

private:
    Front     *_f;
    UIListBox *_list;
    UIButton  *_mount;
    UIButton  *_unmount;

    void fill(int selected);
    void mount();
    void unmount();
};

#endif /* APPS_DOS51_DOS51_DRIVES_DIALOG_H */
