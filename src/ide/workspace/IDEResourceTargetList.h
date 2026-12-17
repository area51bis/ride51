/*
 * ide/workspace/IDEResourceTargetList.h - Whose a resource's properties or
 * file are (D-143), as a drop-down list: All targets, each platform of the
 * project's targets ("SNES": its targets'), then each target ("pal: SNES
 * (active)"). Resource Properties, Add resource and Project settings ▸
 * Resources choose with it.
 *
 * Ownership: none kept of the project (read when filled).
 * Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_RESOURCE_TARGET_LIST_H
#define IDE_WORKSPACE_RESOURCE_TARGET_LIST_H

#include "ide/workspace/IDEProject.h"
#include "ui/widgets/UIComboBox.h"

class IDEResourceTargetList : public UIComboBox {
public:
    /* The items of `project`, whose active target is `active`; All targets chosen. */
    IDEResourceTargetList(const IDEProject &project, int active);

    /* Its items again, of `project` as it is now; the item chosen kept where it still is. */
    void             fill(const IDEProject &project, int active);

    /* Whose the item chosen is: its scope, its platform's short name or target's name
     * (`name`, "" for All targets) and the target it shows (`target`: the target, a
     * platform's active one or first, All targets' the active one). */
    IDEResourceScope chosen(int *target, UIString *name) const;
    /* The item whose folder suffix is `suffix` ("" All targets, "snes", "pal"), chosen;
     * false (unchanged) if none. */
    bool             chooseSuffix(const char *suffix);

private:
    UIStringList _platforms;   /* ids, as the list shows them */
    UIStringList _shortNames;
    UIStringList _targets;     /* names */
    UIStringList _targetPlatforms;
    int          _active;
};

#endif /* IDE_WORKSPACE_RESOURCE_TARGET_LIST_H */
