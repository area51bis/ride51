#include "ide/lang/IDEFileIndex.h"

#include <stdlib.h>
#include <string.h>

IDEFileIndex::IDEFileIndex()
{
    core_arena_init(&_strings, 0);
    core_array_init(&_defs, sizeof(IDEDefinition));
    core_array_init(&_sorted, sizeof(Key));
}

IDEFileIndex::~IDEFileIndex()
{
    core_array_fini(&_defs);
    core_array_fini(&_sorted);
    core_arena_fini(&_strings);
}

void IDEFileIndex::clear()
{
    core_array_clear(&_defs);
    core_array_clear(&_sorted);
    core_arena_reset(&_strings);
}

const char *IDEFileIndex::keep(CoreStr text)
{
    return text.len > 0 ? core_arena_strndup(&_strings, text.ptr, text.len) : "";
}

int IDEFileIndex::add(const IDEDefinition &d)
{
    core_array_append(&_defs, &d);
    return (int)_defs.count - 1;
}

/* By name, then in the order of the file. */
int IDEFileIndex::compare(const void *a, const void *b)
{
    const Key *x = (const Key *)a, *y = (const Key *)b;
    int c = core_str_cmp(core_str_make(x->name, x->length), core_str_make(y->name, y->length));
    if (c != 0) {
        return c;
    }
    return x->def < y->def ? -1 : x->def > y->def ? 1 : 0;
}

void IDEFileIndex::seal()
{
    size_t i;
    core_array_resize(&_sorted, _defs.count);
    for (i = 0; i < _defs.count; i++) {
        const IDEDefinition *d = CORE_ARRAY_AT(&_defs, IDEDefinition, i);
        Key                 *k = CORE_ARRAY_AT(&_sorted, Key, i);
        k->name = d->name;
        k->length = d->nameLength;
        k->def = (int)i;
    }
    qsort(_sorted.data, _sorted.count, sizeof(Key), compare);
}

int IDEFileIndex::named(CoreStr name, int *first) const
{
    Key    key;
    size_t lo = 0, hi = _sorted.count, end;

    CORE_ASSERT(_sorted.count == _defs.count);
    key.name = name.ptr;
    key.length = (uint32_t)name.len;
    key.def = -1;   /* before every definition of that name */
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (compare(CORE_ARRAY_AT(&_sorted, Key, mid), &key) < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (end = lo; end < _sorted.count; end++) {
        const Key *k = CORE_ARRAY_AT(&_sorted, Key, end);
        if (!core_str_eq(core_str_make(k->name, k->length), name)) {
            break;
        }
    }
    *first = (int)lo;
    return (int)(end - lo);
}

void IDEFileIndex::swap(IDEFileIndex &other)
{
    UIString  path(_path);
    CoreArena strings = _strings;
    CoreArray defs = _defs, sorted = _sorted;

    _path.set(other._path.cStr());
    _strings = other._strings;
    _defs = other._defs;
    _sorted = other._sorted;
    other._path.set(path.cStr());
    other._strings = strings;
    other._defs = defs;
    other._sorted = sorted;
}

/* A definition and where it is, to sort by place. */
struct Placed {
    int line, column, def;
};

static int comparePlaces(const void *a, const void *b)
{
    const Placed *x = (const Placed *)a, *y = (const Placed *)b;
    if (x->line != y->line) {
        return x->line < y->line ? -1 : 1;
    }
    if (x->column != y->column) {
        return x->column < y->column ? -1 : 1;
    }
    return x->def < y->def ? -1 : x->def > y->def ? 1 : 0;
}

void IDEFileIndex::inFileOrder(CoreArray *out) const
{
    CoreArray placed;
    core_array_init(&placed, sizeof(Placed));
    core_array_resize(&placed, _defs.count);
    for (size_t i = 0; i < _defs.count; i++) {
        Placed *p = CORE_ARRAY_AT(&placed, Placed, i);
        p->line = at((int)i).line;
        p->column = at((int)i).column;
        p->def = (int)i;
    }
    if (placed.count > 1) {
        qsort(placed.data, placed.count, sizeof(Placed), comparePlaces);
    }
    core_array_clear(out);
    for (size_t i = 0; i < placed.count; i++) {
        core_array_append(out, &CORE_ARRAY_AT(&placed, Placed, i)->def);
    }
    core_array_fini(&placed);
}
