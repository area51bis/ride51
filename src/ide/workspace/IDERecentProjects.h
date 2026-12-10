/*
 * ide/workspace/IDERecentProjects.h - The projects opened last, the most
 * recent first (IntelliJ's and Visual Studio's File ▸ Recent projects):
 * their ride51.json, absolute.
 *
 * A project goes first each time it opens (add, IDEProjectManager's);
 * MAX_PROJECTS are kept. The list is the IDE's own state, in a file of its
 * configuration (setFile: config/ride51/projects.json, {"format": 1,
 * "recent": [...]}), read when the file is set and written whenever the
 * list changes. A project gone from the disk stays listed (it may come
 * back, a removable disk); the menus leave it out (exists).
 *
 * Ownership: owns its list. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_RECENT_PROJECTS_H
#define IDE_WORKSPACE_RECENT_PROJECTS_H

#include "core/json.h"
#include "ui/UIStringList.h"

class IDERecentProjects {
public:
    enum { MAX_PROJECTS = 10 };

    IDERecentProjects() {}

    /* Where the list is kept (absolute; "": nowhere), read now. */
    void            setFile(const char *path);
    int             count() const { return _files.count(); }
    const UIString &at(int index) const { return _files.at(index); }
    /* `file` (a project's, absolute) becomes the most recent; written when the list changed. */
    void            add(const char *file);
    /* Whether project file `index` is on the disk. */
    bool            exists(int index) const;

private:
    UIString     _path;
    UIStringList _files;

    void        write() const;
    static void writeMembers(CoreJsonWriter *w, void *user);

    IDERecentProjects(const IDERecentProjects &);
    IDERecentProjects &operator=(const IDERecentProjects &);
};

#endif /* IDE_WORKSPACE_RECENT_PROJECTS_H */
