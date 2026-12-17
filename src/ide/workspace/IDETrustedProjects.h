/*
 * ide/workspace/IDETrustedProjects.h - The projects the user trusts (D-114,
 * IntelliJ's trusted projects): their folders, absolute.
 *
 * A project trusted runs what it brings: its builds and Z51's external
 * commands (D-102). A folder is trusted when it is one of the list or is
 * inside one, or inside RIDE51's own examples (setExamples). The list is the
 * IDE's own state, in a file of its configuration (setFile:
 * config/ride51/trusted.json, {"format": 1, "trusted": [...]}), read when
 * the file is set and written whenever a folder is added.
 *
 * Limits: a folder is never taken off the list by the IDE (the file is
 * edited by hand).
 * Ownership: owns its list. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_TRUSTED_PROJECTS_H
#define IDE_WORKSPACE_TRUSTED_PROJECTS_H

#include "ide/workspace/IDEStoredList.h"

class IDETrustedProjects {
public:
    IDETrustedProjects() : _dirs("trusted", 0) {}

    /* Where the list is kept (absolute; "": nowhere), read now. */
    void setFile(const char *path) { _dirs.setFile(path); }
    /* RIDE51's examples folder (absolute; "": none), trusted with all it holds. */
    void setExamples(const char *dir) { _examples.set(dir); }
    /* Whether the project in folder `dir` (absolute) is trusted. */
    bool trusts(const char *dir) const;
    /* `dir` (a project's, absolute) becomes trusted: listed, unless it already is, and
     * written. */
    void add(const char *dir);
    int  count() const { return _dirs.items().count(); }

private:
    UIString      _examples;
    IDEStoredList _dirs;

    IDETrustedProjects(const IDETrustedProjects &);
    IDETrustedProjects &operator=(const IDETrustedProjects &);
};

#endif /* IDE_WORKSPACE_TRUSTED_PROJECTS_H */
