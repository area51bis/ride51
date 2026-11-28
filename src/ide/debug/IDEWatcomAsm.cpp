/*
 * ide/debug/IDEWatcomAsm.cpp - Open Watcom's lines after inline assembly
 * (see IDEWatcomAsm.h).
 */
#include "ide/debug/IDEWatcomAsm.h"

#include <ctype.h>
#include <string.h>

IDEWatcomAsm::IDEWatcomAsm()
{
    core_array_init(&_extras, sizeof(int));
}

IDEWatcomAsm::~IDEWatcomAsm()
{
    core_array_fini(&_extras);
}

static bool identifierChar(char c)
{
    return isalnum((unsigned char)c) || c == '_';
}

/* Whether the keyword `_asm` or `__asm` starts at `at` (whole). */
static bool asmKeyword(const char *text, size_t size, size_t at)
{
    static const char *const KEYWORDS[] = { "__asm", "_asm" };
    if (at > 0 && identifierChar(text[at - 1])) {
        return false;
    }
    for (size_t k = 0; k < 2; k++) {
        size_t n = strlen(KEYWORDS[k]);
        if (at + n <= size && memcmp(text + at, KEYWORDS[k], n) == 0 &&
            (at + n == size || !identifierChar(text[at + n]))) {
            return true;
        }
    }
    return false;
}

void IDEWatcomAsm::read(const char *text, size_t size)
{
    enum Mode { C, ASM_LINE, ASM_BLOCK };
    Mode   mode = C;
    bool   content = false;   /* the assembler's line so far has something */
    bool   opening = false;   /* after the keyword: a { may still open a block */
    int    line = 1;
    size_t i = 0;
    core_array_clear(&_extras);
    while (i < size) {
        char c = text[i];
        if (c == '\n') {   /* an end of line: twice for an assembler's line with something */
            if (mode != C && content) {
                core_array_append(&_extras, &line);
            }
            content = false;
            if (mode == ASM_LINE && !opening) {
                mode = C;
            }
            line++;
            i++;
            continue;
        }
        if (c == '/' && i + 1 < size && text[i + 1] == '*') {   /* C's comments, anywhere */
            for (i += 2; i + 1 < size && !(text[i] == '*' && text[i + 1] == '/'); i++) {
                if (text[i] == '\n') {
                    line++;
                }
            }
            i += 2;
            continue;
        }
        if (c == '/' && i + 1 < size && text[i + 1] == '/' && mode == C) {
            while (i < size && text[i] != '\n') {
                i++;
            }
            continue;
        }
        if (mode == C) {
            if (c == '"' || c == '\'') {   /* a string or a character: to its end */
                for (i++; i < size && text[i] != c && text[i] != '\n'; i++) {
                    if (text[i] == '\\') {
                        i++;
                    }
                }
                i++;
                continue;
            }
            if (asmKeyword(text, size, i)) {
                i += text[i + 1] == '_' ? 5 : 4;
                mode = ASM_LINE;
                opening = true;
                content = false;
                continue;
            }
            i++;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            i++;
            continue;
        }
        if (opening && c == '{') {   /* a block, maybe on the next line */
            mode = ASM_BLOCK;
            opening = false;
            i++;
            continue;
        }
        opening = false;   /* an instruction after the keyword: one line of it */
        if (c == '}') {   /* the block's end (or the C block's, after one line) */
            mode = C;
            content = false;
            i++;
            continue;
        }
        if (c == ';') {   /* the assembler's comment: to the end of the line */
            content = true;
            while (i < size && text[i] != '\n') {
                i++;
            }
            continue;
        }
        content = true;
        i++;
    }
}

int IDEWatcomAsm::real(int recorded) const
{
    const int *extras = CORE_ARRAY_DATA(&_extras, const int);
    int        n = 0;
    /* the line L with L + (extras before L) = recorded: the extras are in order, so each one
     * below the candidate R - n moves it up by one */
    while (n < (int)_extras.count && extras[n] < recorded - n) {
        n++;
    }
    return recorded - n;
}
