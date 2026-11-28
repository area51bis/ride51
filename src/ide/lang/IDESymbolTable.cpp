#include "ide/lang/IDESymbolTable.h"

#include <stdlib.h>
#include <string.h>

IDESymbolTable::IDESymbolTable() : _sealed(true)
{
    core_arena_init(&_names, 0);
    core_array_init(&_entries, sizeof(Entry));
}

IDESymbolTable::~IDESymbolTable()
{
    core_array_fini(&_entries);
    core_arena_fini(&_names);
}

void IDESymbolTable::clear()
{
    core_array_clear(&_entries);
    core_arena_fini(&_names);
    core_arena_init(&_names, 0);
    _sealed = true;
}

void IDESymbolTable::add(CoreStr name, UITokenKind kind)
{
    Entry *e;
    if (name.len == 0) {
        return;
    }
    e = (Entry *)core_array_push(&_entries);
    e->name = core_arena_strndup(&_names, name.ptr, name.len);
    e->length = (uint32_t)name.len;
    e->order = (uint32_t)_entries.count;
    e->kind = kind;
    _sealed = false;
}

void IDESymbolTable::addAll(const IDESymbolTable &other)
{
    size_t i;
    for (i = 0; i < other._entries.count; i++) {
        const Entry *e = CORE_ARRAY_AT(&other._entries, Entry, i);
        add(core_str_make(e->name, e->length), e->kind);
    }
}

/* By name, then by the order they came in. */
int IDESymbolTable::compare(const void *a, const void *b)
{
    const Entry *x = (const Entry *)a, *y = (const Entry *)b;
    int c = core_str_cmp(core_str_make(x->name, x->length), core_str_make(y->name, y->length));
    if (c != 0) {
        return c;
    }
    return x->order < y->order ? -1 : x->order > y->order ? 1 : 0;
}

void IDESymbolTable::seal()
{
    if (!_sealed) {
        qsort(_entries.data, _entries.count, sizeof(Entry), compare);
        _sealed = true;
    }
}

bool IDESymbolTable::find(CoreStr name, UITokenKind *kind) const
{
    Entry  key;
    size_t lo = 0, hi = _entries.count;

    CORE_ASSERT(_sealed);
    key.name = name.ptr;
    key.length = (uint32_t)name.len;
    key.order = 0;   /* before every entry of that name: the first one is found */
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (compare(CORE_ARRAY_AT(&_entries, Entry, mid), &key) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < _entries.count) {
        const Entry *e = CORE_ARRAY_AT(&_entries, Entry, lo);
        if (e->length == name.len && memcmp(e->name, name.ptr, name.len) == 0) {
            *kind = e->kind;
            return true;
        }
    }
    return false;
}
