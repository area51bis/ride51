/*
 * ide/lang/IDEAssist.h - Completion, documentation and declarations of
 * names (04 §3, D-047), for any analysis answered from indexes
 * (IDEIndexedAnalysis: C and C++'s IDECAnalysis, Z51's IDEZ51Analysis):
 * its own index and those of the files it brings in.
 *
 * What a name refers to where it stands: after '.', "->" or "::", a
 * member of the type of what comes before (a chain such as
 * "game.player->sprite.x", with calls and subscripts between, followed
 * through the types of variables, members and the results of functions,
 * typedefs and base classes; "this" is the method's class); otherwise
 * the nearest parameter or local in scope, a member of the method's
 * class, then the file's own declarations, then those of its includes.
 *
 * Signatures (parameter info): the call whose '(' is open before the
 * cursor on its line, a function or a macro with parameters; the
 * parameter is the one after as many ',' as come before the cursor at
 * that depth (the last when it ends in "...").
 *
 * Completion offers what may stand there: the members of that type, or
 * the locals in scope, the class's members, the file's and its includes'
 * declarations (not the members of types) and the language's keywords,
 * in that rank. Accepting a function inserts "name()", the cursor inside
 * when it takes parameters (unless a '(' follows already).
 *
 * Limits: those of the analysis (no preprocessing, no overloads or
 * templates); a chain is read on the line of the cursor only, without
 * casts; pointers and arrays are not told apart ('.' and "->" offer the
 * same members).
 *
 * Ownership: refers to the analysis; a short-lived object per question.
 * Thread-safety: reads only.
 */
#ifndef IDE_LANG_ASSIST_H
#define IDE_LANG_ASSIST_H

#include "ide/lang/IDECAnalysis.h"

class IDEAssist {
public:
    explicit IDEAssist(const IDEIndexedAnalysis &analysis) : _a(analysis) {}

    void complete(const IDEAssistPoint &at, UICompletions *out) const;
    void declarationsAt(const IDEAssistPoint &at, CoreArray *out) const;
    bool describeAt(const IDEAssistPoint &at, UITooltipContent *out) const;
    bool signatureAt(const IDEAssistPoint &at, UITooltipContent *out, int *open) const;
    /* The call whose arguments hold `at`: its name, the ',' before `at` at its depth, its '('
     * at byte `*open`; false: none. */
    bool callAt(const IDEAssistPoint &at, CoreStr *name, int *commas, int *open) const;
    /* Bytes [*begin, *end) of `label` that hold parameter `index` of the parameters `params`
     * ("(int x, int y)") it contains ("..." holds the rest); false: no such one. */
    static bool parameterRange(const char *label, const char *params, int index, int *begin,
                               int *end);

    /* What documents `refs[0]` (the declaration shown), with the first
     * documentation found among `count` declarations of it. */
    static void describe(const IDESymbolRef *refs, int count, UITooltipContent *out);

private:
    struct Link;

    const IDEIndexedAnalysis &_a;

    int                 indexCount() const { return 1 + _a.includedCount(); }
    const IDEFileIndex &indexAt(int i) const { return i == 0 ? _a.index() : _a.included(i - 1); }
    /* What starts a name besides a name's characters (the lexer's identifierStart). */
    const char         *starts() const { return _a.lexer().spec().identifierStart; }

    bool typeOf(CoreStr typeName, IDESymbolRef *out, int depth) const;
    void members(const IDESymbolRef &type, CoreStr name, CoreArray *out, int depth) const;
    void named(CoreStr name, int line, int column, CoreArray *out) const;
    bool memberContext(const IDEAssistPoint &at, int token, IDESymbolRef *type,
                       bool *found) const;
    bool chainType(const IDEAssistPoint &at, const Link *links, int count,
                   IDESymbolRef *type) const;
    bool methodClass(int line, IDESymbolRef *type) const;
    void addCandidate(const IDESymbolRef &ref, const IDEAssistPoint &at, int rank,
                      UICompletions *out) const;
    void addKeywords(UICompletions *out) const;
};

#endif /* IDE_LANG_ASSIST_H */
