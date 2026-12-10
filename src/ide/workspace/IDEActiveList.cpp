#include "ide/workspace/IDEActiveList.h"

/* What each list is called (its tooltip), by IDEProjectList. */
static const char *const NAMES[IDE_LIST_COUNT] = { "Build configuration", "Target",
                                                   "Run configuration" };

IDEActiveList::IDEActiveList(IDEWorkspace *workspace, IDEProjectList list)
    : _workspace(workspace), _list(list)
{
    setFocusable(false);
    setTooltip(NAMES[list]);
    setMinimumChars(3);   /* lists that share a narrow row */
    _workspace->addListener(this);
    fill();
}

IDEActiveList::~IDEActiveList()
{
    detach();
}

void IDEActiveList::detach()
{
    if (_workspace != NULL) {
        _workspace->removeListener(this);
        _workspace = NULL;
    }
}

void IDEActiveList::fill()
{
    const IDEProject *project = _workspace->project();
    clearItems();
    for (int i = 0; project != NULL && i < project->count(_list); i++) {
        addItem(project->name(_list, i));
    }
    setSelected(_workspace->active(_list));
    setEnabled(project != NULL);
    if (parent() != NULL) {   /* another width: its room again */
        parent()->layout();
    }
}

void IDEActiveList::dropDownChosen(int index)
{
    UIComboBox::dropDownChosen(index);
    if (_workspace != NULL) {
        _workspace->setActive(_list, selected());
    }
}

void IDEActiveList::workspaceChanged(IDEWorkspace &workspace, unsigned what)
{
    CORE_UNUSED(workspace);
    if (what & (IDE_WORKSPACE_PROJECT | IDE_WORKSPACE_CONTENTS | IDE_WORKSPACE_ACTIVE)) {
        fill();
    }
}
