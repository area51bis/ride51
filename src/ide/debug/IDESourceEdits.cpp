#include "ide/debug/IDESourceEdits.h"

IDESourceEdits::IDESourceEdits()
{
    core_array_init(&_edits, sizeof(Edit));
}

IDESourceEdits::~IDESourceEdits()
{
    core_array_fini(&_edits);
}

void IDESourceEdits::clear()
{
    core_array_clear(&_edits);
    _files.clear();
}

void IDESourceEdits::edited(const char *path, const UITextChange &change)
{
    Edit e;
    if (change.oldEnd.line == change.start.line && change.newEnd.line == change.start.line) {
        return;   /* inside a line: no line moves */
    }
    e.file = _files.find(path);
    if (e.file < 0) {
        e.file = _files.add(path);
    }
    e.change = change;
    core_array_append(&_edits, &e);
}

int IDESourceEdits::moved(const UITextChange &c, int line)
{
    int removed = c.oldEnd.line - c.start.line, added = c.newEnd.line - c.start.line;
    bool insertedBefore = c.start.column == 0 && c.oldEnd == c.start && added > 0;
    if (line > c.oldEnd.line || (line == c.start.line && insertedBefore)) {
        return line + added - removed;
    }
    if (line > c.start.line) {
        return -1;   /* taken out */
    }
    return line;
}

int IDESourceEdits::current(const char *path, int line) const
{
    int file = _files.find(path);
    for (size_t i = 0; file >= 0 && line >= 0 && i < _edits.count; i++) {
        const Edit *e = CORE_ARRAY_AT(&_edits, Edit, i);
        if (e->file == file) {
            line = moved(e->change, line);
        }
    }
    return line;
}

int IDESourceEdits::built(const char *path, int line) const
{
    int file = _files.find(path);
    for (size_t i = _edits.count; file >= 0 && i > 0; i--) {
        const Edit         *e = CORE_ARRAY_AT(&_edits, Edit, i - 1);
        const UITextChange &c = e->change;
        if (e->file != file) {
            continue;
        }
        int removed = c.oldEnd.line - c.start.line, added = c.newEnd.line - c.start.line;
        bool insertedBefore = c.start.column == 0 && c.oldEnd == c.start && added > 0;
        if (line > c.newEnd.line || (insertedBefore && line >= c.newEnd.line)) {
            line = line - added + removed;
        } else if (line > c.start.line || insertedBefore) {
            line = c.start.line;   /* a line made since: the one it came of (or comes before) */
        }
    }
    return line;
}
