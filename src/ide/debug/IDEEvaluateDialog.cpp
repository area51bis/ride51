#include "ide/debug/IDEEvaluateDialog.h"

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"

enum { FIELD_CHARS = 48, FIELD_MAX = 200, RESULT_ROWS = 10 };

/* The result: a tree of a few rows at least, which grows with the dialog. */
class IDEEvaluateResult : public IDEWatchesPanel {
public:
    virtual UISize preferredSize() const
    {
        const UILook *l = look();
        UISize        rows = IDEWatchesPanel::preferredSize();
        return l ? UISize(CORE_MAX(rows.w, FIELD_CHARS * l->charWidth()),
                          CORE_MAX(rows.h, RESULT_ROWS * l->lineHeight()))
                 : rows;
    }
    virtual bool expanding(UIOrientation o) const
    {
        CORE_UNUSED(o);
        return true;
    }
};

IDEEvaluateDialog::IDEEvaluateDialog(IDEFrames &frames, int frame, const char *expression,
                                     IDEValueFormats *formats)
    : UIDialog("Evaluate/Modify"), _frames(&frames), _frame(frame),
      _expression(new UITextInput(FIELD_MAX)), _result(new IDEEvaluateResult()),
      _newValue(new UITextInput(FIELD_MAX))
{
    _result->setFormats(formats);
    UIGrid *form = new UIGrid();
    _expression->setText(expression);
    _expression->setTextSize(FIELD_CHARS, 1);
    _newValue->setTextSize(FIELD_CHARS, 1);
    form->addRow(new UILabel("&Expression:", _expression), _expression);
    form->addRow(new UILabel("Result:", NULL), _result);
    form->setRowStretch(1, 1);
    form->addRow(new UILabel("&New value:", _newValue), _newValue);
    add(form, 1);
    addButton(new UIButton("E&valuate", IDE_COMMAND_EVALUATE))->setDefault(true);
    addButton(new UIButton("&Modify", IDE_COMMAND_MODIFY));
    addButton(new UIButton("&Watch", IDE_COMMAND_WATCH));
    addButton(new UIButton("Close", UI_COMMAND_CANCEL));
    setInitialFocus(_expression);
    if (expression[0] != '\0') {
        evaluate();
    }
}

bool IDEEvaluateDialog::evaluate()
{
    IDEExpression e;
    IDEExprValue  value;
    UIString      why;
    bool          ok = e.parse(_expression->text().cStr(),
                               &_frames->session()->symbols().variables(), &why) &&
             e.evaluate(*_frames, _frame, &value, &why);
    _result->clear();
    _result->add(_expression->text().cStr());   /* shown as a watch: why not, or its tree */
    _result->update(*_frames->session(), *_frames, _frame);
    return ok;
}

UIString IDEEvaluateDialog::resultText() const
{
    const UITreeNode *row = _result->tree()->nodeAt(0);
    return row != NULL ? row->text() : UIString();
}

bool IDEEvaluateDialog::modify()
{
    IDEExpression e;
    UIString      why;
    if (!e.parse(_expression->text().cStr(), &_frames->session()->symbols().variables(), &why) ||
        !e.assign(*_frames, _frame, _newValue->text().cStr(), &why)) {
        UIMessageBox::show(this, "Modify", why.cStr(), UI_MESSAGE_OK);
        return false;
    }
    /* the registers may have changed: the frames read them again for the next */
    _frames->update(*_frames->session());
    return evaluate();
}

bool IDEEvaluateDialog::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && n.command == IDE_COMMAND_EVALUATE) {
        evaluate();
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == IDE_COMMAND_MODIFY) {
        modify();
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == IDE_COMMAND_WATCH) {
        end(n.command);
        return true;
    }
    return UIDialog::onNotify(n);
}
