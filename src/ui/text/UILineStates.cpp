/*
 * ui/text/UILineStates.cpp - Lexer states per line (see the header).
 */
#include "ui/text/UILineStates.h"
#include "ui/text/UITextNames.h"

#include <string.h>

UITextLexer::~UITextLexer()
{
}

UITextNames::~UITextNames()
{
}

UILineStates::UILineStates() : _known(1)
{
    int zero = 0;
    core_array_init(&_states, sizeof(int));
    core_array_append(&_states, &zero);
}

UILineStates::~UILineStates()
{
    core_array_fini(&_states);
}

void UILineStates::reset(const UITextBuffer &buffer)
{
    core_array_resize(&_states, (size_t)buffer.lineCount());
    *CORE_ARRAY_AT(&_states, int, 0) = 0;
    _known = 1;
}

/* Lines start..start+removed go, start..start+added come; the states up
 * to the first line touched stay. */
void UILineStates::update(const UITextChange &change)
{
    int    removed = change.oldEnd.line - change.start.line;
    int    added = change.newEnd.line - change.start.line;
    int    first = change.start.line;
    size_t old = _states.count;
    int   *s;

    if (added > removed) {
        core_array_resize(&_states, old + (size_t)(added - removed));
    }
    s = CORE_ARRAY_DATA(&_states, int);
    memmove(s + first + 1 + added, s + first + 1 + removed,
            (old - (size_t)(first + 1 + removed)) * sizeof(int));
    _states.count = old + (size_t)added - (size_t)removed;
    _known = CORE_MIN(_known, first + 1);
}

int UILineStates::stateAt(const UITextBuffer &buffer, const UITextLexer &lexer, int line)
{
    int *s = CORE_ARRAY_DATA(&_states, int);

    CORE_ASSERT((int)_states.count == buffer.lineCount());
    for (; _known <= line; _known++) {
        s[_known] = lexer.lexLine(buffer.line(_known - 1), s[_known - 1], NULL);
    }
    return s[line];
}
