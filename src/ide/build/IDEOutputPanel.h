/*
 * ide/build/IDEOutputPanel.h - The Output panel (D-044): what a build
 * printed, line by line as it came, each line in the colour of its
 * severity (theme roles DIAG_ERROR, DIAG_WARNING, DIAG_NOTE; plain lines
 * in the editor's).
 *
 * The text is read-only: it can be scrolled, selected and copied. While
 * the cursor is on the last line the view follows what is added. Enter or
 * a double-click on a line that belongs to a diagnostic (the diagnostic's
 * own line or one of its notes) asks the navigator to show it. A row
 * above it has Clear All (IntelliJ's console's), as the Run panel's.
 *
 * Limits: the output of the last build only; no search inside it yet.
 * Ownership: the panel owns its view. Thread-safety: UI thread only.
 */
#ifndef IDE_BUILD_OUTPUT_PANEL_H
#define IDE_BUILD_OUTPUT_PANEL_H

#include "ide/build/IDEDiagnosticNavigator.h"
#include "ide/build/IDEDiagnostics.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UICodeEditor.h"

/* The text of the panel. */
class IDEOutputView : public UICodeEditor {
public:
    IDEOutputView();
    virtual ~IDEOutputView();

    void clear();
    /* Adds a line; `diagnostic`: the index of the diagnostic it belongs
     * to, or -1. */
    void addLine(CoreStr text, IDESeverity severity, int diagnostic);
    /* Lines added since the last clear(). */
    int         count() const { return (int)_lines.count; }
    IDESeverity severityAt(int line) const;
    int         diagnosticAt(int line) const;
    /* Puts the cursor on `line` and shows it. */
    void        showLine(int line);

    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);

protected:
    virtual void lineStyle(int line, UITextLineView &v, bool *showSelection) const;

private:
    struct Line;
    CoreArray _lines;   /* Line, one per line added */
};

/* The command of a text panel's Clear All button: not in the command table, the panel it is
 * in (Output, Find, Run) clears its text when its button notifies it. */
extern const char IDE_CLEAR_ALL[];
/* A text panel's content: `view` below a row with Clear All. */
UIWidget *ideConsoleContent(UIWidget *view);

class IDEOutputPanel : public UIDockPanel {
public:
    /* The panel `id`, `label` (the build's: "output", "&Output"; Find in files' results
     * are another, whose lines are its hits). */
    explicit IDEOutputPanel(IDEDiagnosticNavigator *navigator, const char *id = "output",
                            const char *label = "&Output");

    IDEOutputView *view() const { return _view; }

    virtual bool onNotify(const UINotification &n);

private:
    IDEOutputView          *_view;
    IDEDiagnosticNavigator *_navigator;
};

#endif /* IDE_BUILD_OUTPUT_PANEL_H */
