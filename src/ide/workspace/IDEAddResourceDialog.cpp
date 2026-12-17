#include "ide/workspace/IDEAddResourceDialog.h"

#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UITextButton.h"

enum { FILE_CHARS = 48, FILE_MAX = 1024 };

static const char BROWSE[] = "addResource.browse";

IDEAddResourceDialog::IDEAddResourceDialog(const IDEProject &project, int active,
                                           const char *suffix)
    : UIDialog("Add resource"), _file(new UITextInput(FILE_MAX)),
      _targets(new IDEResourceTargetList(project, active))
{
    UIGrid *grid = new UIGrid();
    _file->setTextSize(FILE_CHARS, 1);
    grid->add(new UILabel("&File:", _file), 0, 0);
    grid->add(_file, 0, 1, 1, 1, UI_ALIGN_FILL);
    grid->add(new UITextButton("&Browse...", BROWSE), 0, 2);
    grid->add(new UILabel("&Target:", _targets), 1, 0);
    grid->add(_targets, 1, 1, 1, 2, UI_ALIGN_FILL);
    grid->setColumnStretch(1, 1);
    _targets->chooseSuffix(suffix);
    add(grid);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
}

void IDEAddResourceDialog::suffix(UIString *out) const
{
    int target;
    _targets->chosen(&target, out);
}

bool IDEAddResourceDialog::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(BROWSE)) {
        UIFileDialog ask(UIFileDialog::MODE_OPEN, "Add resource");
        ask.addFilter("Images", "*.png");
        ask.addFilter("Palettes", "*.gpl;*.pal");
        ask.addFilter("All files", "*");
        if (ask.exec(this) == UI_COMMAND_OK) {
            _file->setText(ask.path().cStr());
        }
        return true;
    }
    return UIDialog::onNotify(n);
}

bool IDEAddResourceDialog::canEnd(UICommandId result)
{
    return result != UI_COMMAND_OK || !_file->text().empty();
}
