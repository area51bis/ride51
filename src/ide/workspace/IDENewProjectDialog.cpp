#include "ide/workspace/IDENewProjectDialog.h"

#include "core/path.h"
#include "ide/build/IDEToolchains.h"
#include "plat/fs.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"

#include <string.h>

/* The Browse button's command, handled here. */
#define CMD_BROWSE "project.new.browse"

enum { FIELD_CHARS = 40, NAME_CHARS = 32, PATH_MAX_CHARS = 1024, WHERE_CHARS = 60 };

IDENewProjectDialog::IDENewProjectDialog(const char *location)
    : UIDialog("New project"), _name(new UITextInput(NAME_CHARS)),
      _location(new UITextInput(PATH_MAX_CHARS)), _platforms(new UIComboBox()),
      _toolchains(new UIComboBox()), _starter(new UICheckBox("&Start with a first source",
                                                             UI_CHECK_ON)),
      _where(new UIStaticText("")), _platformCount(0), _toolchainCount(0)
{
    UIGrid *grid = new UIGrid();
    UIBox  *at = new UIBox(UI_HORIZONTAL);
    int     i;

    _name->setTextSize(FIELD_CHARS, 1);
    _location->setTextSize(FIELD_CHARS, 1);
    _location->setText(location);
    at->add(_location, 1);
    at->add(new UIButton("&Browse...", CMD_BROWSE));
    for (i = 0; i < IDEToolchains::platformCount() && _platformCount < MAX_CHOICES; i++) {
        const char *id = IDEToolchains::platformId(i);
        if (IDEWorkspace::hasToolchains(id)) {
            _platformIds[_platformCount++] = id;
            _platforms->addItem(IDEToolchains::platformName(id));
        }
    }
    _platforms->setSelected(0);
    _where->setTextSize(WHERE_CHARS, 2);
    grid->addRow(new UILabel("&Name:", _name), _name);
    grid->addRow(new UILabel("&Location:", _location), at);
    grid->addRow(new UILabel("&Platform:", _platforms), _platforms);
    grid->addRow(new UILabel("&Toolchain:", _toolchains), _toolchains);
    grid->add(_starter, grid->rowCount(), 1);
    grid->setColumnStretch(1, 1);
    add(grid);
    add(_where);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    setInitialFocus(_name);
    fillToolchains();
}

IDENewProjectDialog::~IDENewProjectDialog() {}

void IDENewProjectDialog::fillToolchains()
{
    const IDEToolchain *list[MAX_CHOICES];
    int                 p = _platforms->selected(), i;

    _toolchains->clearItems();
    _toolchainCount = p >= 0 ? IDEToolchains::platformToolchains(_platformIds[p], list,
                                                                 MAX_CHOICES)
                             : 0;
    for (i = 0; i < _toolchainCount; i++) {
        _toolchainIds[i] = list[i]->id;
        _toolchains->addItem(list[i]->name);
    }
    _toolchains->setSelected(_toolchainCount > 0 ? 0 : -1);
    showWhere();
}

/* "Creates <location>/<name> with src/main.c". */
void IDENewProjectDialog::showWhere()
{
    IDENewProjectSpec s;
    CoreStrBuf        text;
    const char       *first;

    spec(&s);
    first = s.toolchain.empty() ? NULL
                                : IDEWorkspace::starterFile(s.platform.cStr(), s.toolchain.cStr());
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, "Creates ");
    core_strbuf_append_cstr(&text, s.location.cStr());
    core_path_append(&text, core_str_from_cstr(s.name.empty() ? "<name>" : s.name.cStr()));
    if (s.starter && first) {
        core_strbuf_append_fmt(&text, " with %s", first);
    }
    _starter->setEnabled(first != NULL);
    _where->setText(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
}

void IDENewProjectDialog::spec(IDENewProjectSpec *out) const
{
    int p = _platforms->selected(), t = _toolchains->selected();
    CoreStrBuf location;
    out->name = _name->text();
    core_strbuf_init(&location);
    core_strbuf_append_cstr(&location, _location->text().cStr());
    core_path_normalize(&location);
    out->location.set(core_strbuf_cstr(&location));
    core_strbuf_fini(&location);
    out->platform.set(p >= 0 ? _platformIds[p] : "");
    out->toolchain.set(t >= 0 ? _toolchainIds[t] : "");
    out->starter = _starter->checked() && t >= 0 &&
                   IDEWorkspace::starterFile(_platformIds[p], _toolchainIds[t]) != NULL;
}

bool IDENewProjectDialog::chooseFolder(const char *start, UIString *folder)
{
    UIFileDialog dialog(UIFileDialog::MODE_FOLDER, "Location of the project");
    if (start[0]) {
        dialog.setDirectory(start);
    }
    if (dialog.exec(this) != UI_COMMAND_OK) {
        return false;
    }
    *folder = dialog.path();
    return true;
}

void IDENewProjectDialog::tell(const char *text)
{
    UIMessageBox::show(this, "New project", text, UI_MESSAGE_OK);
}

bool IDENewProjectDialog::onNotify(const UINotification &n)
{
    UIString folder;
    if (n.source == _platforms && n.kind == UI_NOTIFY_CHANGED) {
        fillToolchains();
        return true;
    }
    if (n.kind == UI_NOTIFY_CHANGED &&
        (n.source == _name || n.source == _location || n.source == _toolchains ||
         n.source == _starter)) {
        showWhere();
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(CMD_BROWSE)) {
        if (chooseFolder(_location->text().cStr(), &folder)) {
            _location->setText(folder.cStr());
            showWhere();
        }
        return true;
    }
    return UIDialog::onNotify(n);
}

bool IDENewProjectDialog::canEnd(UICommandId result)
{
    IDENewProjectSpec s;
    CoreError         why;
    PlatFileInfo      info;

    if (result != UI_COMMAND_OK) {
        return true;
    }
    spec(&s);
    core_error_clear(&why);
    if (!IDEProject::validName(s.name.cStr(), &why)) {
        tell(why.message);
        return false;
    }
    if (!core_path_is_absolute(core_str_from_cstr(s.location.cStr())) ||
        plat_file_info(s.location.cStr(), &info, NULL) != CORE_STATUS_OK || !info.is_dir) {
        tell("The location must be the full path of a directory that exists");
        return false;
    }
    if (s.toolchain.empty()) {
        tell("The platform has no toolchain yet");
        return false;
    }
    return true;
}
