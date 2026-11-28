/*
 * ide/debug/IDESourceEdits.h - How the lines of the program's sources
 * moved since it was built (08 §5): the debugger's line information is of
 * the text that was built, the editor shows the text as it is now.
 *
 * Each edit of a file (a range of its lines replaced by others) is kept in
 * order; current() takes a line of the built text to where it is now,
 * built() back. A line that an edit took out goes to the edit's first
 * line; text inserted at the very start of a line (an Enter at column 0,
 * lines pasted above) moves that line down, as an IDE moves a breakpoint.
 * clear() forgets the edits: a new build is of the text as it is.
 *
 * Lines count from 0. Paths are compared as given (the editor's).
 * Ownership: owns its records. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_SOURCE_EDITS_H
#define IDE_DEBUG_SOURCE_EDITS_H

#include "core/array.h"
#include "ui/UIStringList.h"
#include "ui/text/UITextBuffer.h"

class IDESourceEdits {
public:
    IDESourceEdits();
    ~IDESourceEdits();

    void clear();
    /* `change` was made to `path`'s text. */
    void edited(const char *path, const UITextChange &change);
    /* Where line `line` of `path` as built is now, or -1 when an edit took it out. */
    int  current(const char *path, int line) const;
    /* Which line as built line `line` of `path` is now (one inserted since: the line before). */
    int  built(const char *path, int line) const;

    /* How one change moves line `line` (the rule above). */
    static int moved(const UITextChange &change, int line);

private:
    struct Edit {
        int        file;   /* in _files */
        UITextChange change;
    };
    CoreArray    _edits;   /* Edit, in order */
    UIStringList _files;
};

#endif /* IDE_DEBUG_SOURCE_EDITS_H */
