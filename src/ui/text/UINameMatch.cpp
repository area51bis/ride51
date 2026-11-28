#include "ui/text/UINameMatch.h"

#include <stdlib.h>
#include <string.h>

/* Beyond these lengths only the plain matches are tried. */
enum { MAX_TYPED = 32, MAX_NAME = 128 };

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool isSmall(char c)
{
    return c >= 'a' && c <= 'z';
}

static bool isCapital(char c)
{
    return c >= 'A' && c <= 'Z';
}

static bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

static bool startsWord(CoreStr name, size_t i)
{
    char c = name.ptr[i], before;
    if (i == 0) {
        return true;
    }
    before = name.ptr[i - 1];
    return (before == '_' && c != '_') || (isCapital(c) && isSmall(before)) ||
           (isDigit(c) && !isDigit(before));
}

/* typed[t..] matches name[n..]: each letter goes on the word it is in
 * (`inWord`) or starts a later word. */
static bool words(CoreStr typed, size_t t, CoreStr name, size_t n, bool inWord)
{
    size_t j;
    if (t == typed.len) {
        return true;
    }
    if (inWord && n < name.len && lower(name.ptr[n]) == lower(typed.ptr[t]) &&
        words(typed, t + 1, name, n + 1, true)) {
        return true;
    }
    for (j = n; j < name.len; j++) {
        if (startsWord(name, j) && lower(name.ptr[j]) == lower(typed.ptr[t]) &&
            words(typed, t + 1, name, j + 1, true)) {
            return true;
        }
    }
    return false;
}

static bool startsAnyCase(CoreStr name, CoreStr typed, size_t at)
{
    size_t i;
    for (i = 0; i < typed.len; i++) {
        if (lower(name.ptr[at + i]) != lower(typed.ptr[i])) {
            return false;
        }
    }
    return true;
}

int UINameMatch::score(CoreStr typed, CoreStr name)
{
    size_t at;
    if (typed.len == 0) {
        return CONTAINS;
    }
    if (typed.len > name.len) {
        return NONE;
    }
    if (core_str_starts_with(name, typed)) {
        return typed.len == name.len ? EXACT : PREFIX;
    }
    if (startsAnyCase(name, typed, 0)) {
        return PREFIX_ANY_CASE;
    }
    if (typed.len <= MAX_TYPED && name.len <= MAX_NAME && words(typed, 0, name, 0, false)) {
        return WORDS;
    }
    for (at = 1; at + typed.len <= name.len; at++) {
        if (startsAnyCase(name, typed, at)) {
            return CONTAINS;
        }
    }
    return NONE;
}

/* A matching item and what orders it. */
struct Match {
    int score;
    int rank;
    int index;
};

static int compareMatches(const void *a, const void *b)
{
    const Match *x = (const Match *)a, *y = (const Match *)b;
    if (x->score != y->score) {
        return x->score > y->score ? -1 : 1;
    }
    if (x->rank != y->rank) {
        return x->rank < y->rank ? -1 : 1;
    }
    return x->index < y->index ? -1 : x->index > y->index ? 1 : 0;
}

void UINameMatch::filter(const UICompletions &items, CoreStr typed, CoreArray *out)
{
    CoreArray matches;
    int       i;

    core_array_init(&matches, sizeof(Match));
    for (i = 0; i < items.count(); i++) {
        const UICompletion &c = items.at(i);
        int s = score(typed, core_str_make(c.label, c.labelLength));
        if (s != NONE) {
            Match *m = (Match *)core_array_push(&matches);
            m->score = s;
            m->rank = c.rank;
            m->index = i;
        }
    }
    qsort(matches.data, matches.count, sizeof(Match), compareMatches);
    core_array_clear(out);
    for (i = 0; i < (int)matches.count; i++) {
        core_array_append(out, &CORE_ARRAY_AT(&matches, Match, (size_t)i)->index);
    }
    core_array_fini(&matches);
}
