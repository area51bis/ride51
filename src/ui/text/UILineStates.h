/*
 * ui/text/UILineStates.h - The lexer state at the start of every line of
 * a buffer (04 §3), kept in step with the edits: what lets the editor
 * colour any line without lexing the text before it each time.
 *
 * States are computed on demand, in order, up to the line asked for, and
 * stay valid until an edit; an edit invalidates the states after the
 * lines it touched (states before it stay). A line far below costs lexing
 * every line before it once.
 *
 * Ownership: does not own the buffer or the lexer. Thread-safety: none.
 */
#ifndef UI_TEXT_LINE_STATES_H
#define UI_TEXT_LINE_STATES_H

#include "ui/text/UITextBuffer.h"
#include "ui/text/UITextLexer.h"

class UILineStates {
public:
    UILineStates();
    ~UILineStates();

    /* Forgets every state (another lexer, another text). */
    void reset(const UITextBuffer &buffer);
    /* After `change` was made to the buffer. */
    void update(const UITextChange &change);
    /* The state at the start of `line`, lexing the lines before it that
     * are not known yet. */
    int  stateAt(const UITextBuffer &buffer, const UITextLexer &lexer, int line);
    /* Lines whose start state is known (tests, measurements). */
    int  known() const { return _known; }

private:
    CoreArray _states;   /* int per line */
    int       _known;    /* states [0, _known) are valid */

    UILineStates(const UILineStates &);
    UILineStates &operator=(const UILineStates &);
};

#endif /* UI_TEXT_LINE_STATES_H */
