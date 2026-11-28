/*
 * ui/text/UITextHistory.cpp - Undo and redo as text records (see the header).
 */
#include "ui/text/UITextHistory.h"

#include <string.h>

struct UITextHistory::Record {
    UITextPos start;
    UITextPos oldEnd;          /* end of the removed text */
    UITextPos newEnd;          /* end of the inserted text */
    size_t    removedFirst;    /* in _text */
    size_t    removedLength;
    size_t    insertedFirst;
    size_t    insertedLength;
};

struct UITextHistory::Group {
    size_t firstRecord;
    size_t recordCount;
    Kind   kind;
    size_t beforeFirst;   /* in _selections */
    size_t beforeCount;
    size_t afterFirst;    /* in _selections; the last group's are the last ones */
    size_t afterCount;
};

static const size_t NO_SAVE = (size_t)-1;

UITextHistory::UITextHistory()
    : _current(0), _saved(0), _merge(false), _open(false), _started(false), _kind(OTHER)
{
    core_array_init(&_groups, sizeof(Group));
    core_array_init(&_records, sizeof(Record));
    core_array_init(&_selections, sizeof(UITextSelection));
    core_array_init(&_pending, sizeof(UITextSelection));
    core_strbuf_init(&_text);
}

UITextHistory::~UITextHistory()
{
    core_array_fini(&_groups);
    core_array_fini(&_records);
    core_array_fini(&_selections);
    core_array_fini(&_pending);
    core_strbuf_fini(&_text);
}

void UITextHistory::clear(bool saved)
{
    CORE_ASSERT(!_open);
    core_array_clear(&_groups);
    core_array_clear(&_records);
    core_array_clear(&_selections);
    core_strbuf_clear(&_text);
    _current = 0;
    _saved = saved ? 0 : NO_SAVE;
    _merge = false;
}

UITextHistory::Group *UITextHistory::lastGroup() const
{
    return _groups.count ? CORE_ARRAY_AT(&_groups, Group, _groups.count - 1) : 0;
}

static void copySelections(CoreArray *to, const UITextSelection *selections, int count)
{
    if (count > 0) {
        memcpy(core_array_push_n(to, (size_t)count), selections,
               (size_t)count * sizeof(UITextSelection));
    }
}

void UITextHistory::beginGroup(Kind kind, const UITextSelection *selections, int count)
{
    CORE_ASSERT(!_open);
    _open = true;
    _started = false;
    _kind = kind;
    core_array_clear(&_pending);
    copySelections(&_pending, selections, count);
}

/* True if the open group continues the last one as a burst: same kind,
 * nothing redoable, and the cursors where the last group left them. */
bool UITextHistory::joinsLast() const
{
    const Group *group = lastGroup();

    if (!_merge || _kind == OTHER || !group || group->kind != _kind ||
        _current != _groups.count || group->afterCount != _pending.count) {
        return false;
    }
    return _pending.count == 0 ||
           memcmp(CORE_ARRAY_AT(&_selections, UITextSelection, group->afterFirst),
                  _pending.data, _pending.count * sizeof(UITextSelection)) == 0;
}

/* Forgets the groups that could be redone. */
void UITextHistory::dropRedo()
{
    const Group *first;

    if (_current == _groups.count) {
        return;
    }
    first = CORE_ARRAY_AT(&_groups, Group, _current);
    if (first->recordCount > 0) {
        core_strbuf_truncate(
            &_text, CORE_ARRAY_AT(&_records, Record, first->firstRecord)->removedFirst);
    }
    core_array_resize(&_records, first->firstRecord);
    core_array_resize(&_selections, first->beforeFirst);
    core_array_resize(&_groups, _current);
    if (_saved != NO_SAVE && _saved > _current) {
        _saved = NO_SAVE;
    }
}

/* Opens a group for the first change of beginGroup, or joins the last. */
void UITextHistory::startGroup()
{
    Group *group;

    _started = true;
    if (joinsLast()) {
        return;
    }
    dropRedo();
    group = (Group *)core_array_push(&_groups);
    group->firstRecord = _records.count;
    group->recordCount = 0;
    group->kind = _kind;
    group->beforeFirst = _selections.count;
    group->beforeCount = _pending.count;
    copySelections(&_selections, CORE_ARRAY_DATA(&_pending, UITextSelection),
                   (int)_pending.count);
    group->afterFirst = _selections.count;
    group->afterCount = 0;
    _current = _groups.count;
}

UITextPos UITextHistory::replace(UITextBuffer &buffer, UITextPos from, UITextPos to,
                                 const char *text, size_t length)
{
    Record record;

    CORE_ASSERT(_open);
    if (from == to && length == 0) {
        return to;
    }
    if (!_started) {
        startGroup();
    }
    record.start = from;
    record.oldEnd = to;
    record.removedFirst = core_strbuf_view(&_text).len;
    buffer.appendText(&_text, from, to);
    record.removedLength = core_strbuf_view(&_text).len - record.removedFirst;
    record.insertedFirst = core_strbuf_view(&_text).len;
    record.insertedLength = length;
    core_strbuf_append(&_text, text, length);
    record.newEnd = buffer.replace(from, to, text, length);
    core_array_append(&_records, &record);
    lastGroup()->recordCount++;
    return record.newEnd;
}

void UITextHistory::endGroup(const UITextSelection *selections, int count)
{
    Group *group = lastGroup();

    CORE_ASSERT(_open);
    _open = false;
    if (!_started) {
        return;
    }
    /* The selections after are the last of _selections (a group that
     * joins replaces them). */
    core_array_resize(&_selections, group->afterFirst);
    copySelections(&_selections, selections, count);
    group->afterCount = (size_t)count;
    _merge = true;
}

void UITextHistory::giveSelections(const Group &group, bool after, CoreArray *out) const
{
    size_t first = after ? group.afterFirst : group.beforeFirst;
    size_t count = after ? group.afterCount : group.beforeCount;

    if (out) {
        core_array_clear(out);
        copySelections(out, CORE_ARRAY_DATA(&_selections, UITextSelection) + first, (int)count);
    }
}

bool UITextHistory::undo(UITextBuffer &buffer, CoreArray *selections)
{
    const char  *text = core_strbuf_view(&_text).ptr;
    const Group *group;
    size_t       i;

    CORE_ASSERT(!_open);
    if (!canUndo()) {
        return false;
    }
    group = CORE_ARRAY_AT(&_groups, Group, _current - 1);
    for (i = group->recordCount; i-- > 0;) {
        const Record *r = CORE_ARRAY_AT(&_records, Record, group->firstRecord + i);
        UITextPos     end = buffer.replace(r->start, r->newEnd, text + r->removedFirst,
                                           r->removedLength);
        CORE_ASSERT(end == r->oldEnd);
        CORE_UNUSED(end);
    }
    _current--;
    _merge = false;
    giveSelections(*group, false, selections);
    return true;
}

bool UITextHistory::redo(UITextBuffer &buffer, CoreArray *selections)
{
    const char  *text = core_strbuf_view(&_text).ptr;
    const Group *group;
    size_t       i;

    CORE_ASSERT(!_open);
    if (!canRedo()) {
        return false;
    }
    group = CORE_ARRAY_AT(&_groups, Group, _current);
    for (i = 0; i < group->recordCount; ++i) {
        const Record *r = CORE_ARRAY_AT(&_records, Record, group->firstRecord + i);
        UITextPos     end = buffer.replace(r->start, r->oldEnd, text + r->insertedFirst,
                                           r->insertedLength);
        CORE_ASSERT(end == r->newEnd);
        CORE_UNUSED(end);
    }
    _current++;
    _merge = false;
    giveSelections(*group, true, selections);
    return true;
}

void UITextHistory::markSaved()
{
    _saved = _current;
    _merge = false;
}
