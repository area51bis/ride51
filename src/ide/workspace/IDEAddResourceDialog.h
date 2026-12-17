/*
 * ide/workspace/IDEAddResourceDialog.h - Add resource (D-143; the Project
 * panel's Add resource...): a file and whose it is.
 *
 *   ┌Add resource───────────────────────────────────────┐
 *   │ File:   [/home/me/art/icon.png          ] Browse... │
 *   │ Target: [All targets                          v]    │
 *   │                               [ OK ] [Cancel]       │
 *   └─────────────────────────────────────────────────────┘
 *
 * Target (IDEResourceTargetList) says which folder takes it: All targets
 * the resources' own (res/), a platform its folder (res-snes/), a target
 * its own (res-pal/); the panel puts it there, in the folder chosen in it
 * (res/enemy1: res-snes/enemy1). Browse... chooses the file (Images, All
 * files). OK needs a file.
 *
 * Ownership: the caller owns the dialog. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_ADD_RESOURCE_DIALOG_H
#define IDE_WORKSPACE_ADD_RESOURCE_DIALOG_H

#include "ide/workspace/IDEResourceTargetList.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UITextInput.h"

class IDEAddResourceDialog : public UIDialog {
public:
    /* For `project`, whose active target is `active`; `suffix` the folder's chosen in the
     * panel ("" res/, "snes" res-snes/...). */
    IDEAddResourceDialog(const IDEProject &project, int active, const char *suffix);

    UITextInput           *fileField() const { return _file; }
    IDEResourceTargetList *selector() const { return _targets; }
    /* The folder suffix chosen: "", a platform's short name or a target's name. */
    void                   suffix(UIString *out) const;

    virtual bool onNotify(const UINotification &n);

protected:
    virtual bool canEnd(UICommandId result);

private:
    UITextInput           *_file;
    IDEResourceTargetList *_targets;
};

#endif /* IDE_WORKSPACE_ADD_RESOURCE_DIALOG_H */
