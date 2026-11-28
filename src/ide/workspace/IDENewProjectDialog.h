/*
 * ide/workspace/IDENewProjectDialog.h - New project (D-055, Project ▸ New
 * project...).
 *
 *   Name:       [cosmic                         ]
 *   Location:   [/home/user/Documents           ] [Browse...]
 *   Platform:   [MS-DOS                        v]
 *   Toolchain:  [Open Watcom C/C++             v]
 *   [X] Start with a first source (src/main.c)
 *   Creates /home/user/Documents/cosmic
 *                                               [ OK ] [Cancel]
 *
 * The platforms offered are those with a toolchain; the toolchains, the
 * platform's. The first source is checked by default (the user,
 * 2026-11-23) and names the file the toolchain starts with. OK checks
 * the name (as a configuration's: IDEProject::validName) and that the
 * location is a directory; IDEWorkspace::create makes the project.
 * Browse... chooses the location in the file chooser (chooseFolder(),
 * virtual so tests answer it).
 *
 * Ownership: the caller owns the dialog. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_NEW_PROJECT_DIALOG_H
#define IDE_WORKSPACE_NEW_PROJECT_DIALOG_H

#include "ide/workspace/IDEWorkspace.h"
#include "ui/widgets/UICheckBox.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIStaticText.h"
#include "ui/widgets/UITextInput.h"

class IDENewProjectDialog : public UIDialog {
public:
    enum { MAX_CHOICES = 16 };

    /* `location`: where the project's directory goes at first. */
    explicit IDENewProjectDialog(const char *location);
    virtual ~IDENewProjectDialog();

    /* What the dialog says to make. */
    void spec(IDENewProjectSpec *out) const;

    UITextInput *nameField() const { return _name; }
    UITextInput *locationField() const { return _location; }
    UIComboBox  *platforms() const { return _platforms; }
    UIComboBox  *toolchains() const { return _toolchains; }
    UICheckBox  *starter() const { return _starter; }
    const UIString &whereText() const { return _where->text(); }

    virtual bool onNotify(const UINotification &n);

protected:
    /* A folder chosen in the file chooser; false if cancelled. */
    virtual bool chooseFolder(const char *start, UIString *folder);
    virtual void tell(const char *text);
    virtual bool canEnd(UICommandId result);

private:
    UITextInput  *_name;
    UITextInput  *_location;
    UIComboBox   *_platforms;
    UIComboBox   *_toolchains;
    UICheckBox   *_starter;
    UIStaticText *_where;
    const char   *_platformIds[MAX_CHOICES];
    const char   *_toolchainIds[MAX_CHOICES];
    int           _platformCount, _toolchainCount;

    void fillToolchains();
    void showWhere();
};

#endif /* IDE_WORKSPACE_NEW_PROJECT_DIALOG_H */
