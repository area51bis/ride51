/*
 * core/regex.h - Our own regular expressions (04 §2): find and replace in
 * the editor, and find in files.
 *
 * Syntax: literal characters; '.' (any character); classes "[a-z_]",
 * "[^0-9]"; escapes \d \D \w \W \s \S (also inside classes), \b \B (word
 * boundaries), \t \n \r, and '\' before any other punctuation for itself;
 * anchors '^' and '$' (start and end of the text searched: the editor
 * searches a line at a time); groups "( )" (captured, at most 9) and
 * "(?: )"; alternation '|'; quantifiers * + ? {n} {n,} {n,m}, lazy with a
 * '?' after them. Word characters are letters, digits, '_' and every
 * non-ASCII character, as in the editor.
 *
 * Matching runs on UTF-8 by code point with a Pike machine: time is linear
 * in the text times the size of the program, never exponential, and the
 * match is the leftmost one, alternatives and quantifiers preferring as
 * in Perl. Case-insensitive matching folds ASCII and Latin-1 letters.
 *
 * Limits: no backreferences, lookarounds or Unicode classes; a program of
 * at most CORE_REGEX_MAX_PROGRAM instructions (big counted repeats fail to
 * compile with LIMIT_EXCEEDED).
 *
 * Ownership: the caller destroys what it compiles. Thread-safety: a
 * compiled expression keeps its scratch memory, so one search at a time
 * per object (each worker compiles its own).
 */
#ifndef CORE_REGEX_H
#define CORE_REGEX_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

enum {
    CORE_REGEX_MAX_GROUPS = 10,        /* group 0 (the whole match) and 1..9 */
    CORE_REGEX_MAX_PROGRAM = 4096
};

/* Flags. */
enum {
    CORE_REGEX_IGNORE_CASE = 1 << 0
};

typedef struct CoreRegex CoreRegex;

/* Where a match and its groups are: byte offsets, -1 for a group that
 * took no part. */
typedef struct CoreRegexMatch {
    long start[CORE_REGEX_MAX_GROUPS];
    long end[CORE_REGEX_MAX_GROUPS];
} CoreRegexMatch;

/* NULL with PARSE_ERROR (the offset in the message) or LIMIT_EXCEEDED. */
CoreRegex *core_regex_compile(const char *pattern, size_t len, unsigned flags, CoreError *err);
void       core_regex_destroy(CoreRegex *re);
/* Number of capturing groups (not counting group 0). */
int        core_regex_groups(const CoreRegex *re);

/* The leftmost match in `text` that starts at or after byte `from`;
 * anchors and \b see the whole text. */
bool core_regex_search(CoreRegex *re, const char *text, size_t len, size_t from,
                       CoreRegexMatch *match);

CORE_EXTERN_C_END

#endif /* CORE_REGEX_H */
