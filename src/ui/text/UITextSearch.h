/*
 * ui/text/UITextSearch.h - Finding text in a UITextBuffer (04 §2): the
 * pattern of a find bar (plain text, whole words, case, or a regular
 * expression of core/regex), its matches line by line, the next and
 * previous match from a position, how many there are, and the text that
 * replaces a match ($0..$9 for the groups of a regular expression, $$ for
 * '$').
 *
 * Plain text is searched as an escaped regular expression, so every mode
 * runs on the same engine; a pattern that starts with a plain ASCII
 * character is looked for with memchr first. Matches never span lines and
 * empty matches are skipped (a pattern such as "x*" finds the runs of x).
 *
 * Ownership: owns its compiled expression; does not keep the buffer.
 * Thread-safety: none.
 */
#ifndef UI_TEXT_TEXT_SEARCH_H
#define UI_TEXT_TEXT_SEARCH_H

#include "core/regex.h"
#include "ui/text/UITextHistory.h"

struct UITextSearchOptions {
    bool matchCase;
    bool wholeWords;
    bool regex;
};

class UITextSearch {
public:
    UITextSearch();
    ~UITextSearch();

    /* Sets what to find. An empty pattern finds nothing. On a bad regular
     * expression returns false (the reason in `err`) and finds nothing. */
    bool setPattern(const char *pattern, size_t length, const UITextSearchOptions &options,
                    CoreError *err);
    bool active() const { return _re != NULL; }
    const UITextSearchOptions &options() const { return _options; }

    /* The matches of one line, as byte column pairs [start, end) appended
     * to `out` (int); returns how many. */
    int  matchesInLine(CoreStr line, CoreArray *out);
    /* The first match starting at or after `from`; with `wrap`, from the
     * start of the text when there is none after. */
    bool findNext(const UITextBuffer &buffer, UITextPos from, bool wrap, UITextSelection *match);
    /* The last match ending at or before `before` (wrapping from the end). */
    bool findPrevious(const UITextBuffer &buffer, UITextPos before, bool wrap,
                      UITextSelection *match);
    /* How many matches the text has, and (if `at` is not NULL) the index
     * from 1 of the one that starts at `*at` (0 when none does). */
    int  count(const UITextBuffer &buffer, const UITextPos *at, int *index);

    /* Appends the text that replaces the match `match` of `line` (found by
     * this search) to `out`. */
    void replacement(CoreStr line, int start, int end, const char *with, size_t withLength,
                     CoreStrBuf *out);

private:
    CoreRegex          *_re;
    UITextSearchOptions _options;
    CoreArray           _cols;   /* int: scratch for line matches */

    UITextSearch(const UITextSearch &);
    UITextSearch &operator=(const UITextSearch &);

    /* The first non-empty match of `line` at or after byte `from`. */
    bool firstIn(CoreStr line, int from, CoreRegexMatch *m);
};

#endif /* UI_TEXT_TEXT_SEARCH_H */
