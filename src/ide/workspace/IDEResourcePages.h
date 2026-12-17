/*
 * ide/workspace/IDEResourcePages.h - The property pages of a resource or of
 * a kind of them (D-143, D-156), for whose they are (every target's, a
 * platform's, a target's): Resource Properties and Project settings ▸
 * Resources show them under their Target list.
 *
 * A page each platform (its Resource category's rows), the one of what is
 * chosen shown, only the rows of the kind (IDEProjectResources::kindHas;
 * the set's, First tile, on the Images kind's only). Each value shows
 * where it comes from: "default", the kind's ("Images", "Images (gb)",
 * "Images (pal)") under a file's, or whose of its own ("all", "gb",
 * "pal"); Reset takes it back.
 *
 * Ownership: its parent owns it; it edits the project it is given, which
 * must outlive it. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_RESOURCE_PAGES_H
#define IDE_WORKSPACE_RESOURCE_PAGES_H

#include "ide/config/IDESettingsPage.h"
#include "ide/workspace/IDEProject.h"
#include "ui/widgets/UIGrid.h"

class IDEResourcePages : public UIGrid {
public:
    /* The pages of `project`'s file `file` (as the project names it; "" none: the kind's
     * own), of kind `kind`. */
    IDEResourcePages(IDEProject *project, IDEResourceKind kind, const char *file);
    virtual ~IDEResourcePages();

    /* Shows the page of target `target`'s platform editing the layer of `scope` (`name`: the
     * platform's short name or the target's), laid out. */
    void             show(IDEResourceScope scope, int target, const char *name);
    /* The page shown (NULL before show()). */
    IDESettingsPage *page() const;
    /* Told of every change on any page. */
    void             setListener(IDESettingsPageListener *listener);

private:
    IDEProject        *_project;
    IDEResourceKind    _kind;
    UIString           _file;
    IDESettingsPage  **_pages;      /* by platform (IDEToolchains') */
    int                _platforms;
    int                _shown;      /* the platform whose page shows, or -1 */
    IDEResolvedConfig  _inherited;  /* what the layer edited is over */
    UIStringList       _originNames;   /* by IDE_RESOURCE_ORIGIN_* */
    const char        *_origins[IDE_RESOURCE_ORIGIN_COUNT];

    IDEResourcePages(const IDEResourcePages &);
    IDEResourcePages &operator=(const IDEResourcePages &);
};

#endif /* IDE_WORKSPACE_RESOURCE_PAGES_H */
