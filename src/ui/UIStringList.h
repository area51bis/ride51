/*
 * ui/UIStringList.h - An owned list of UI strings (list box items, combo
 * box choices).
 *
 * Ownership: the list owns copies of the strings added to it.
 * Thread-safety: none (UI thread).
 */
#ifndef UI_STRING_LIST_H
#define UI_STRING_LIST_H

#include "core/array.h"
#include "ui/UIString.h"

class UIStringList {
public:
    UIStringList();
    ~UIStringList();

    int  add(const char *utf8);   /* returns its index */
    /* Puts `utf8` at `index` (0..count), those from there on one later. */
    void insert(int index, const char *utf8);
    void set(int index, const char *utf8);
    void removeAt(int index);
    /* `utf8` made the first item (moved there if it is in the list), the list cut to `max`
     * items: a list of the most recent first. False if it was the first already. */
    bool putFirst(const char *utf8, int max);
    void clear();
    /* Replaces the contents with a copy of `other`. */
    void assign(const UIStringList &other);

    int             count() const { return (int)_items.count; }
    const UIString &at(int index) const { return **CORE_ARRAY_AT(&_items, UIString *, index); }

    /* The first item after `after` (wrapping around; -1 = from the start)
     * whose first character folds to `key` (UIHotkeyLabel::fold), or -1. */
    int findByInitial(uint32_t key, int after) const;

    /* The same search over any `count` texts, text i being text(i, user):
     * the one rule for every list that jumps to an item by its first letter. */
    typedef const UIString &(*TextAt)(int index, const void *user);
    static int findByInitial(int count, TextAt text, const void *user, uint32_t key, int after);
    /* Index of an item equal to `utf8`, or -1. */
    int find(const char *utf8) const;

private:
    CoreArray _items;   /* UIString* */

    UIStringList(const UIStringList &);
    UIStringList &operator=(const UIStringList &);
};

#endif /* UI_STRING_LIST_H */
