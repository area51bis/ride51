/*
 * ui/text/UITextHistory.h - Undo and redo for a UITextBuffer (04 §1, D-040).
 *
 * Every change goes through the history, which makes it on the buffer and
 * keeps the text it removed and the text it inserted. Undo puts the
 * removed text back; redo the inserted text.
 *
 * Changes are made in groups, the unit the user undoes at once:
 * beginGroup(kind, selections before), any number of replace() calls (one
 * per cursor when there are several, or many for a command such as
 * "replace all"), and endGroup(selections after). Undo gives back the
 * selections before the group, redo the ones after it, so the editor
 * restores every cursor.
 *
 * Bursts: a group of kind TYPING, DELETING_BACK or DELETING_FORWARD joins
 * the previous group when that one is of the same kind and the selections
 * did not change in between (the new group's selections before are the
 * last group's selections after), so typing a word, or deleting one
 * character after another, is undone at once, with any number of cursors.
 * breakMerge() ends a burst on purpose (the editor does it when a word
 * ends, for instance); undo, redo and markSaved end it too. OTHER groups
 * never join.
 *
 * Modified state: markSaved() remembers where the text was saved;
 * isModified() tells whether it is elsewhere now (undoing back to the
 * save point makes it unmodified again). A new change after an undo drops
 * the groups that could be redone, and the save point with them if it
 * was among them.
 *
 * Limits: no limit on the number of groups (each keeps the text it
 * removed and inserted). The history must be cleared when the buffer's
 * text is changed without it (setText).
 *
 * Ownership: does not own the buffer. Thread-safety: none.
 */
#ifndef UI_TEXT_TEXT_HISTORY_H
#define UI_TEXT_TEXT_HISTORY_H

#include "ui/text/UITextBuffer.h"

/* A cursor and the other end of its selection (equal: no selection). */
struct UITextSelection {
    UITextPos anchor;
    UITextPos cursor;
};

class UITextHistory {
public:
    enum Kind { OTHER, TYPING, DELETING_BACK, DELETING_FORWARD };

    UITextHistory();
    ~UITextHistory();

    void beginGroup(Kind kind, const UITextSelection *selections, int count);
    /* Makes the change on `buffer` and records it (inside a group);
     * returns where the new text ends. */
    UITextPos replace(UITextBuffer &buffer, UITextPos from, UITextPos to, const char *text,
                      size_t length);
    void endGroup(const UITextSelection *selections, int count);

    void breakMerge() { _merge = false; }

    bool canUndo() const { return _current > 0; }
    bool canRedo() const { return _current < _groups.count; }
    /* Undoes the last group, if any, and puts the selections before it in
     * `selections` (an array of UITextSelection, cleared first; may be
     * NULL). */
    bool undo(UITextBuffer &buffer, CoreArray *selections);
    /* Redoes the next group, if any, and gives the selections after it. */
    bool redo(UITextBuffer &buffer, CoreArray *selections);

    void markSaved();
    bool isModified() const { return _saved != _current; }

    /* Forgets everything; the current text counts as saved if `saved`. */
    void clear(bool saved);

    size_t groupCount() const { return _groups.count; }
    /* Groups applied (groupCount() less those that can be redone). */
    size_t current() const { return _current; }

private:
    struct Record;
    struct Group;

    CoreArray  _groups;       /* Group */
    CoreArray  _records;      /* Record */
    CoreArray  _selections;   /* UITextSelection, of every group */
    CoreArray  _pending;      /* UITextSelection: before the open group */
    CoreStrBuf _text;         /* removed and inserted text of every record */
    size_t     _current;      /* groups applied */
    size_t     _saved;        /* groups applied at the save point (NO_SAVE: dropped) */
    bool       _merge;        /* the next group may join the last one */
    bool       _open;         /* inside beginGroup/endGroup */
    bool       _started;      /* the open group has its first change */
    Kind       _kind;         /* of the open group */

    UITextHistory(const UITextHistory &);
    UITextHistory &operator=(const UITextHistory &);

    bool   joinsLast() const;
    void   startGroup();
    void   dropRedo();
    void   giveSelections(const Group &group, bool after, CoreArray *out) const;
    Group *lastGroup() const;
};

#endif /* UI_TEXT_TEXT_HISTORY_H */
