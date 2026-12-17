/*
 * ui/text/UICodeAssist.h - What the code editor asks of a language service
 * besides colors (04 §2, §3, D-047): the candidates that may complete the
 * word at the cursor, the documentation of a name, the signature of the
 * call being typed, and going to the declaration of a name. The IDE
 * implements it (an editor page and its analysis); the ui knows no
 * language.
 *
 * Positions are those of the editor's text (line, byte column).
 * Thread-safety: UI thread only.
 */
#ifndef UI_TEXT_CODE_ASSIST_H
#define UI_TEXT_CODE_ASSIST_H

#include "ui/UIString.h"
#include "ui/UITooltipContent.h"
#include "ui/text/UICompletions.h"
#include "ui/text/UITextBuffer.h"
#include "ui/text/UITextLexer.h"

class UIWidget;

class UICodeAssist {
public:
    virtual ~UICodeAssist();
    /* The candidates for the word that ends at `at` (none: nothing to
     * offer there, such as in a comment). */
    virtual void complete(UITextPos at, UICompletions *out) = 0;
    /* The documentation of the name at `at` (its declaration as code, its
     * documentation, where it is); false when there is none. */
    virtual bool describe(UITextPos at, UITooltipContent *out) = 0;
    /* The documentation of the name at byte `column` of `text`, a row an
     * #include puts in after line `line` (D-121), lexed as `tokens`
     * (`count`): the names as that line sees them. Default: none. */
    virtual bool describeInserted(int line, CoreStr text, const UIToken *tokens, int count,
                                  int column, UITooltipContent *out);
    /* The signature of the call whose arguments hold `at`, as code with
     * the parameter at `at` emphasized; its '(' at byte `*open` of the
     * line. False outside a call of something known. */
    virtual bool signature(UITextPos at, UITooltipContent *out, int *open) = 0;
    /* Goes to the declaration of the name at `at` (Ctrl+click). */
    virtual void goToDeclaration(UITextPos at) = 0;
    /* Whether the name at `at` has a declaration to go to (the pointer is
     * a hand there while Ctrl is held). */
    virtual bool hasDeclaration(UITextPos at) = 0;
    /* While the program is debugged and stopped, the value of `expression` (the name or
     * chain of members under the pointer, or the selection) as the debugger shows it, a
     * widget to inspect it (the caller owns it): the tooltip shows it above the
     * documentation, and the pointer can go into it. Default: none. */
    virtual UIWidget *valueView(const char *expression);
};

#endif /* UI_TEXT_CODE_ASSIST_H */
