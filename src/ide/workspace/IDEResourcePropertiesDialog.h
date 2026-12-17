/*
 * ide/workspace/IDEResourcePropertiesDialog.h - The properties of a
 * resource (D-143, D-156; the Project panel's Properties...), as Visual
 * Studio's property pages of a file:
 *
 *   ┌ship.png properties────────────────────────────────────────┐
 *   │ Target: [All targets                                v]     │
 *   │ Name      [               ]  default  Reset   ┌──────┐     │
 *   │ Piece     [16            v]  Images   Reset   │ ship │     │
 *   │ ...                                           └──────┘     │
 *   │                                           [ OK ] [Cancel]  │
 *   └────────────────────────────────────────────────────────────┘
 *
 * The Target list (IDEResourceTargetList): All targets (the properties
 * every target takes), each platform of the project's targets ("SNES":
 * its targets'), then each target ("pal: SNES (active)"); below, its
 * kind's pages (IDEResourcePages) over its kind's properties. The picture,
 * right of the properties, is the file's (an image's) as the target chosen
 * makes it (D-144: its colors, as wide as its pixel), what it breaks of
 * the machine's rules under it; as it is where no target converts it.
 * Everything is done on a copy of the project: the caller makes it the
 * project after OK; Cancel leaves it as it was.
 *
 * Ownership: the caller owns the dialog; it owns its copy of the project.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_RESOURCE_PROPERTIES_DIALOG_H
#define IDE_WORKSPACE_RESOURCE_PROPERTIES_DIALOG_H

#include "ide/build/IDEResourcePreview.h"
#include "ide/workspace/IDEResourcePages.h"
#include "ide/workspace/IDEResourceTargetList.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIImageBox.h"
#include "ui/widgets/UIStaticText.h"

class IDEResourcePropertiesDialog : public UIDialog, private IDESettingsPageListener {
public:
    /* Edits the properties of the resource `file` (as the project names it: "res/ship.png"),
     * whose file is `path` (absolute), in a copy of `project`, whose active target is
     * `active`; its picture (an image's) shown as the target chosen makes it by `previewer`
     * (NULL: as it is). */
    IDEResourcePropertiesDialog(const IDEProject &project, const char *file, const char *path,
                                int active, IDEResourcePreviewer *previewer = NULL);
    virtual ~IDEResourcePropertiesDialog();

    IDEProject       &edited() { return _project; }
    /* Chooses, as the user would, item `index` of the Target list (0: All targets, then
     * the platforms, then the targets). */
    void              select(int index);
    /* For tests: the page shown, the list and the picture. */
    IDESettingsPage  *page() const;
    IDEResourceTargetList *selector() const { return _selector; }
    const UIImageBox *picture() const { return _picture; }
    const UIStaticText *told() const { return _told; }

    virtual bool onNotify(const UINotification &n);

private:
    IDEProject        _project;
    IDEResourceTargetList *_selector;
    IDEResourcePages *_pages;
    UIImageBox       *_picture;
    IDEResourcePreviewer *_previewer;
    UIString          _file;       /* as the project names it */
    bool              _image;
    UITooltipImage    _original;   /* the file's picture as it is */
    UIStaticText     *_told;       /* what its preview told */

    void show();
    void preview();
    virtual void settingChanged(IDESettingsPage &page);

    IDEResourcePropertiesDialog(const IDEResourcePropertiesDialog &);
    IDEResourcePropertiesDialog &operator=(const IDEResourcePropertiesDialog &);
};

#endif /* IDE_WORKSPACE_RESOURCE_PROPERTIES_DIALOG_H */
