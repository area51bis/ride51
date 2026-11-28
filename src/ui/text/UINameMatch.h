/*
 * ui/text/UINameMatch.h - Whether a name matches what the user typed, and
 * how well (04 §2, D-047): completion and lists of symbols filter their
 * names with it, as IntelliJ does.
 *
 * From best to worst: the same name; a name that starts with it (same
 * case, then any case); a name whose words start with its letters in
 * order ("gv" GAME_VERSION, "sD" setDisplay, "drs" drawSprite: a word
 * starts at the name's start, after '_', at a capital after a small
 * letter, or at a digit); a name that holds it anywhere (any case).
 * Nothing typed matches every name alike.
 *
 * Thread-safety: no state.
 */
#ifndef UI_TEXT_NAME_MATCH_H
#define UI_TEXT_NAME_MATCH_H

#include "ui/text/UICompletions.h"

class UINameMatch {
public:
    enum Score {
        NONE = -1,
        CONTAINS = 1,
        WORDS = 2,
        PREFIX_ANY_CASE = 3,
        PREFIX = 4,
        EXACT = 5
    };

    /* A byte of a name: a letter, a digit, '_', or part of a non-ASCII
     * character. */
    static bool isNameByte(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || (unsigned char)c >= 0x80;
    }

    static int score(CoreStr typed, CoreStr name);
    /* The indexes (int) of the items that match `typed`, best first: by
     * score, then by rank, then in the items' order (sorted by name after
     * UICompletions::finish). */
    static void filter(const UICompletions &items, CoreStr typed, CoreArray *out);
};

#endif /* UI_TEXT_NAME_MATCH_H */
