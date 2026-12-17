/*
 * ide/workspace/IDEStoredList.h - A list of texts that is the IDE's own state, kept in a file of
 * its configuration ({"format": 1, "<key>": [...]}): IDERecentProjects', IDETrustedProjects'.
 *
 * Read when the file is set (repeats and what is no text left out, at most `max` kept), written
 * by save. A place that cannot be written keeps none: the user's state, not worth an error.
 *
 * Ownership: owns its list. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_STORED_LIST_H
#define IDE_WORKSPACE_STORED_LIST_H

#include "core/json.h"
#include "ui/UIStringList.h"

class IDEStoredList {
public:
    /* `key`: a literal; `max`: the most kept (0: any number). */
    IDEStoredList(const char *key, int max) : _key(key), _max(max) {}

    /* Where the list is kept (absolute; "": nowhere), read now. */
    void                setFile(const char *path);
    void                save() const;
    UIStringList       &items() { return _items; }
    const UIStringList &items() const { return _items; }

private:
    UIString     _path;
    const char  *_key;
    int          _max;
    UIStringList _items;

    static void writeMembers(CoreJsonWriter *w, void *user);

    IDEStoredList(const IDEStoredList &);
    IDEStoredList &operator=(const IDEStoredList &);
};

#endif /* IDE_WORKSPACE_STORED_LIST_H */
