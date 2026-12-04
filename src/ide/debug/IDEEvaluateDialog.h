/*
 * ide/debug/IDEEvaluateDialog.h - Borland's Evaluate/Modify (08 §6): an
 * expression evaluated in the frame chosen of the call stack, its result,
 * and a new value for what it names.
 *
 *   Expression: [origin            ]
 *   Result:     > origin = {Point} {x: 1, y: 2}
 *                   x = {int} 1
 *   New value:  [                   ]
 *                [Evaluate] [Modify] [Watch] [Close]
 *
 * Evaluate (Enter) shows the result as Watches shows a value (a tree: a
 * struct's fields, an array's elements open as in Variables); Modify sets
 * the new value (an expression too) and evaluates again; Watch adds the
 * expression to the Watches panel and closes. The result's values show as
 * `formats` say (View as, IDEValueFormats).
 * Ownership: owns its controls; borrows the frames (read again after
 * Modify) and the formats. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_EVALUATE_DIALOG_H
#define IDE_DEBUG_EVALUATE_DIALOG_H

#include "ide/debug/IDEWatchesPanel.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UITextInput.h"

#define IDE_COMMAND_EVALUATE "ide.evaluate.evaluate"
#define IDE_COMMAND_MODIFY   "ide.evaluate.modify"
#define IDE_COMMAND_WATCH    "ide.evaluate.watch"

class IDEEvaluateDialog : public UIDialog {
public:
    IDEEvaluateDialog(IDEFrames &frames, int frame, const char *expression,
                      IDEValueFormats *formats = NULL);

    UITextInput  *expression() const { return _expression; }
    UITextInput  *newValue() const { return _newValue; }
    IDEWatchesPanel *result() const { return _result; }
    /* The result's first row: "counter = {int} 12", or why it has none. */
    UIString      resultText() const;
    /* Evaluates the expression into Result; false (Result says why) when it cannot. */
    bool evaluate();
    /* Sets the new value; false (Result says why) when it cannot. */
    bool modify();

    virtual bool onNotify(const UINotification &n);

private:
    IDEFrames       *_frames;
    int              _frame;
    UITextInput     *_expression;
    IDEWatchesPanel *_result;
    UITextInput     *_newValue;
};

#endif /* IDE_DEBUG_EVALUATE_DIALOG_H */
