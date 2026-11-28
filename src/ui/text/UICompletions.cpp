#include "ui/text/UICompletions.h"

#include <stdlib.h>
#include <string.h>

UICompletions::UICompletions() : _start(0)
{
    core_arena_init(&_strings, 0);
    core_array_init(&_items, sizeof(UICompletion));
}

UICompletions::~UICompletions()
{
    core_array_fini(&_items);
    core_arena_fini(&_strings);
}

void UICompletions::clear()
{
    core_array_clear(&_items);
    core_arena_reset(&_strings);
    _start = 0;
}

const char *UICompletions::keep(CoreStr text)
{
    return text.len > 0 ? core_arena_strndup(&_strings, text.ptr, text.len) : "";
}

void UICompletions::add(CoreStr label, CoreStr tail, CoreStr detail, CoreStr insert, int caret,
                        UITokenKind kind, int rank)
{
    UICompletion *c;
    if (label.len == 0) {
        return;
    }
    c = (UICompletion *)core_array_push(&_items);
    c->label = keep(label);
    c->labelLength = (uint32_t)label.len;
    c->tail = keep(tail);
    c->detail = keep(detail);
    c->insert = insert.len > 0 ? keep(insert) : c->label;
    c->caret = caret >= 0 ? caret : (int)strlen(c->insert);
    c->kind = kind;
    c->rank = rank;
    c->order = (int)_items.count;
}

/* By name, then by rank, then in the order added. */
int UICompletions::compare(const void *a, const void *b)
{
    const UICompletion *x = (const UICompletion *)a, *y = (const UICompletion *)b;
    int c = core_str_cmp(core_str_make(x->label, x->labelLength),
                         core_str_make(y->label, y->labelLength));
    if (c != 0) {
        return c;
    }
    if (x->rank != y->rank) {
        return x->rank < y->rank ? -1 : 1;
    }
    return x->order < y->order ? -1 : x->order > y->order ? 1 : 0;
}

void UICompletions::finish()
{
    size_t        i, kept = 0;
    UICompletion *items = CORE_ARRAY_DATA(&_items, UICompletion);

    qsort(items, _items.count, sizeof(UICompletion), compare);
    for (i = 0; i < _items.count; i++) {
        if (kept > 0 && items[kept - 1].labelLength == items[i].labelLength &&
            memcmp(items[kept - 1].label, items[i].label, items[i].labelLength) == 0) {
            continue;
        }
        items[kept++] = items[i];
    }
    core_array_resize(&_items, kept);
}
