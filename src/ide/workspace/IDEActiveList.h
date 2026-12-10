/*
 * ide/workspace/IDEActiveList.h - A drop-down list of the open project's
 * entries of one of its lists (build configurations, targets, run
 * configurations, D-072), the active one chosen, as Visual Studio's
 * Configuration and Platform lists and IntelliJ's run configurations show
 * them: the Project panel's row has the first two, the toolbar the third.
 *
 * Choosing an entry makes it the active one (IDEWorkspace::setActive, the
 * same as Project ▸ Build configuration, Target and Run configuration).
 * The entries are read again when a project opens or closes, its file
 * changes or another entry becomes the active one; without a project the
 * list is empty and disabled. It is named in its tooltip and does not take
 * the focus (a bar's, a panel's row: the focus stays where it was).
 *
 * Ownership: as every widget; not the workspace, which must outlive it or
 * be let go first (detach). Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_ACTIVE_LIST_H
#define IDE_WORKSPACE_ACTIVE_LIST_H

#include "ide/workspace/IDEWorkspace.h"
#include "ui/widgets/UIComboBox.h"

class IDEActiveList : public UIComboBox, private IDEWorkspaceListener {
public:
    IDEActiveList(IDEWorkspace *workspace, IDEProjectList list);
    virtual ~IDEActiveList();
    /* Stops listening to the workspace (it goes before the list). */
    void detach();

    /* The user's choice: the entry becomes the active one. */
    virtual void dropDownChosen(int index);

private:
    IDEWorkspace  *_workspace;
    IDEProjectList _list;

    void fill();
    virtual void workspaceChanged(IDEWorkspace &workspace, unsigned what);

    IDEActiveList(const IDEActiveList &);
    IDEActiveList &operator=(const IDEActiveList &);
};

#endif /* IDE_WORKSPACE_ACTIVE_LIST_H */
