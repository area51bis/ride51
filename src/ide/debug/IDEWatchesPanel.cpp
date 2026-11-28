#include "ide/debug/IDEWatchesPanel.h"

#include <stdio.h>

IDEWatchesPanel::IDEWatchesPanel() {}

void IDEWatchesPanel::add(const char *expression)
{
    _watches.add(expression);
}

void IDEWatchesPanel::set(int i, const char *expression)
{
    if (i >= 0 && i < count()) {
        _watches.set(i, expression);
    }
}

void IDEWatchesPanel::remove(int i)
{
    if (i >= 0 && i < count()) {
        _watches.removeAt(i);
    }
}

int IDEWatchesPanel::watchAtCursor() const
{
    int i = rootIndexAt(currentRow());
    return i < count() ? i : -1;
}

void IDEWatchesPanel::addRoots()
{
    const IDEVariables &vars = session()->symbols().variables();
    for (int i = 0; i < count(); i++) {
        IDEExpression e;
        IDEExprValue  value;
        UIString      why;
        char          path[32];
        const char   *text = _watches.at(i).cStr();
        bool ok = e.parse(text, &vars, &why) && e.evaluate(*frames(), frame(), &value, &why);
        snprintf(path, sizeof(path), "watch%d", i);   /* by its place: it may be edited */
        addValue(text, path, text, value, ok ? NULL : why.cStr());
    }
}
