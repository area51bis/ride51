/*
 * ui/UICommandId.h - The id of a command: a stable, readable string such
 * as "file.open" or "window.close" (03 §8, D-024).
 *
 * The same text names the command in key-binding files. Ids are compared
 * by their text, so the same id written in two places is the same command.
 * The "ui." prefix is reserved for the ui library's standard commands: the
 * ones that end a dialog and the edit commands that act on the focus.
 *
 * Ownership: an id does not own its text. Use string literals, or texts
 * that outlive every user of the id (a command table keeps its own copies
 * and UICommandTable::add returns an id that refers to them).
 */
#ifndef UI_COMMAND_ID_H
#define UI_COMMAND_ID_H

#include "core/defs.h"

/* Standard commands that end a dialog (UIDialog): buttons carry them and
 * the dialog returns the one that ended it. */
#define UI_COMMAND_OK     "ui.ok"
#define UI_COMMAND_CANCEL "ui.cancel"
#define UI_COMMAND_YES    "ui.yes"
#define UI_COMMAND_NO     "ui.no"

/* Standard edit commands, run by the focused widget (UIFocusCommands). */
#define UI_COMMAND_UNDO       "ui.undo"
#define UI_COMMAND_REDO       "ui.redo"
#define UI_COMMAND_CUT        "ui.cut"
#define UI_COMMAND_COPY       "ui.copy"
#define UI_COMMAND_PASTE      "ui.paste"
#define UI_COMMAND_SELECT_ALL "ui.selectAll"

/* Standard commands of text areas (several lines), run by the one that has the focus
 * (UITextArea, UIFocusCommands; D-072): IntelliJ's line and caret commands. */
#define UI_COMMAND_DUPLICATE        "ui.duplicate"
#define UI_COMMAND_DELETE_LINE      "ui.deleteLine"
#define UI_COMMAND_MOVE_LINE_UP     "ui.moveLineUp"
#define UI_COMMAND_MOVE_LINE_DOWN   "ui.moveLineDown"
#define UI_COMMAND_CARET_ABOVE      "ui.caretAbove"
#define UI_COMMAND_CARET_BELOW      "ui.caretBelow"
#define UI_COMMAND_NEXT_OCCURRENCE  "ui.nextOccurrence"
#define UI_COMMAND_ALL_OCCURRENCES  "ui.allOccurrences"

/* Standard code editor commands, run by the code editor that has the
 * focus (UICodeEditor, UIFocusCommands; D-047). */
#define UI_COMMAND_COMPLETE      "ui.complete"
#define UI_COMMAND_DOCUMENTATION "ui.documentation"
#define UI_COMMAND_PARAMETER_INFO "ui.parameterInfo"
#define UI_COMMAND_EXTEND_SELECTION "ui.extendSelection"
#define UI_COMMAND_SHRINK_SELECTION "ui.shrinkSelection"
/* Code folding (D-119): IntelliJ's Code ▸ Folding. */
#define UI_COMMAND_EXPAND_REGION         "ui.expandRegion"
#define UI_COMMAND_COLLAPSE_REGION       "ui.collapseRegion"
#define UI_COMMAND_EXPAND_ALL_REGIONS    "ui.expandAllRegions"
#define UI_COMMAND_COLLAPSE_ALL_REGIONS  "ui.collapseAllRegions"

/* Standard document commands, run by the document tabs that hold the
 * focus (UIDocumentTabs, UIFocusCommands). */
#define UI_COMMAND_DOCUMENT_CLOSE    "ui.document.close"
#define UI_COMMAND_DOCUMENT_NEXT     "ui.document.next"
#define UI_COMMAND_DOCUMENT_PREVIOUS "ui.document.previous"

class UICommandId {
public:
    UICommandId() : _text(NULL) {}
    UICommandId(const char *text) : _text(text) {}   /* implicit: UICommandId id = "a.b" */

    const char *text() const { return _text ? _text : ""; }
    bool        empty() const { return !_text || !_text[0]; }

    /* Whether this is one of the commands that end a dialog (OK, Cancel,
     * Yes, No; not the edit commands); then `canonical`
     * (may be NULL) gets the same id referring to its literal. */
    bool isStandard(UICommandId *canonical = NULL) const;

private:
    const char *_text;
};

bool operator==(const UICommandId &a, const UICommandId &b);
inline bool operator!=(const UICommandId &a, const UICommandId &b)
{
    return !(a == b);
}

#endif /* UI_COMMAND_ID_H */
