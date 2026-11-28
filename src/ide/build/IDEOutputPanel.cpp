#include "ide/build/IDEOutputPanel.h"

IDEDiagnosticNavigator::~IDEDiagnosticNavigator() {}

struct IDEOutputView::Line {
    IDESeverity severity;
    int         diagnostic;
};

/* The text role of each severity. */
static const UIRole SEVERITY_ROLES[IDE_SEVERITY_COUNT] = {
    UI_ROLE_EDITOR_FG, UI_ROLE_DIAG_NOTE, UI_ROLE_DIAG_NOTE, UI_ROLE_DIAG_WARNING,
    UI_ROLE_DIAG_ERROR,
};

/* ---- The view ------------------------------------------------------------ */

IDEOutputView::IDEOutputView()
{
    core_array_init(&_lines, sizeof(Line));
    setReadOnly(true);
    setShowLineNumbers(false);
}

IDEOutputView::~IDEOutputView()
{
    core_array_fini(&_lines);
}

void IDEOutputView::clear()
{
    core_array_clear(&_lines);
    setText("");
}

void IDEOutputView::addLine(CoreStr text, IDESeverity severity, int diagnostic)
{
    Line       *l = (Line *)core_array_push(&_lines);
    bool        follow = cursor().line == lineCount() - 1;
    CoreStrBuf  added;

    l->severity = severity;
    l->diagnostic = diagnostic;
    core_strbuf_init(&added);
    if (_lines.count > 1) {
        core_strbuf_append_char(&added, '\n');
    }
    core_strbuf_append_str(&added, text);
    appendText(added.data, added.len);
    core_strbuf_fini(&added);
    if (follow) {
        goTo(lineCount() - 1, 0);
    }
}

IDESeverity IDEOutputView::severityAt(int line) const
{
    return line >= 0 && line < count() ? CORE_ARRAY_AT(&_lines, Line, (size_t)line)->severity
                                       : IDE_SEVERITY_NONE;
}

int IDEOutputView::diagnosticAt(int line) const
{
    return line >= 0 && line < count() ? CORE_ARRAY_AT(&_lines, Line, (size_t)line)->diagnostic
                                       : -1;
}

void IDEOutputView::showLine(int line)
{
    goTo(line, 0);
}

void IDEOutputView::lineStyle(int line, UITextLineView &v, bool *showSelection) const
{
    UICodeEditor::lineStyle(line, v, showSelection);
    v.fg = SEVERITY_ROLES[severityAt(line)];
}

/* Enter chooses the line (a read-only text does not break lines). */
bool IDEOutputView::onKey(const UIKeyEvent &e)
{
    if ((e.scancode == PLAT_SCANCODE_RETURN || e.scancode == PLAT_SCANCODE_KP_ENTER) &&
        !(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT))) {
        notify(UI_NOTIFY_ACTIVATED);
        return true;
    }
    return UICodeEditor::onKey(e);
}

/* A double-click chooses the line (it still selects the word). */
bool IDEOutputView::onMouse(const UIMouseEvent &e)
{
    bool handled = UICodeEditor::onMouse(e);
    if (e.kind == UI_MOUSE_DOWN && e.button == PLAT_MOUSE_LEFT && e.clicks == 2) {
        notify(UI_NOTIFY_ACTIVATED);
        return true;
    }
    return handled;
}

/* ---- The panel ----------------------------------------------------------- */

IDEOutputPanel::IDEOutputPanel(IDEDiagnosticNavigator *navigator, const char *id,
                               const char *label)
    : UIDockPanel(id, label, UI_DOCK_BOTTOM), _view(new IDEOutputView()),
      _navigator(navigator)
{
    setContent(_view);
}

bool IDEOutputPanel::onNotify(const UINotification &n)
{
    int diagnostic;
    if (n.source != _view || n.kind != UI_NOTIFY_ACTIVATED) {
        return UIDockPanel::onNotify(n);
    }
    diagnostic = _view->diagnosticAt(_view->cursor().line);
    if (diagnostic >= 0) {
        _navigator->showDiagnostic(diagnostic);
    }
    return true;
}
