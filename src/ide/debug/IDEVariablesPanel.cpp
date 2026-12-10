#include "ide/debug/IDEVariablesPanel.h"

static const char GLOBALS[] = "globals";   /* the Globals group's path */

IDEVariablesPanel::IDEVariablesPanel()
{
    expandAtFirst(GLOBALS);
}

/* Whether the program has globals of its own to show. */
static bool ownGlobals(const IDEDebugSession &session)
{
    const IDEVariables &v = session.symbols().variables();
    for (int i = 0; i < v.globalCount(); i++) {
        if (session.ownGlobal(v.global(i))) {
            return true;
        }
    }
    return false;
}

bool IDEVariablesPanel::hasVariables(const IDEDebugSession &session) const
{
    return ownGlobals(session) ||
           session.symbols().variables().scopeAt(session.symbols().own(session.position())) >= 0;
}

void IDEVariablesPanel::addRoots()
{
    const IDEVariables &vars = session()->symbols().variables();
    /* the function's variables, then each block's inside it to the innermost */
    int chain[32], depth = 0;
    for (int s = frames()->frame(frame()).scope; s >= 0 && depth < 32;
         s = vars.scope(s).parent) {
        chain[depth++] = s;
    }
    for (int k = depth - 1; k >= 0; k--) {
        const IDEScope &scope = vars.scope(chain[k]);
        for (int i = 0; i < scope.count; i++) {
            addVariable(-1, "", vars.local(scope.first + i));
        }
    }
    if (ownGlobals(*session())) {
        addGroup("Globals", GLOBALS);
    }
}

void IDEVariablesPanel::addGroupParts(int group)
{
    const IDEVariables &vars = session()->symbols().variables();
    for (int i = 0; i < vars.globalCount(); i++) {
        if (session()->ownGlobal(vars.global(i))) {   /* a library's are left out */
            addVariable(group, "globals.", vars.global(i));
        }
    }
}
