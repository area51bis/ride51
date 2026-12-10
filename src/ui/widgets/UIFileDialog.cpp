#include "ui/widgets/UIFileDialog.h"

#include "app/dirs.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"
#include "ui/UIScreen.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIListBox.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPathBar.h"
#include "ui/widgets/UITextInput.h"

#include <string.h>

/* ---- Helpers ------------------------------------------------------------ */

static bool isRoot(const char *dir)
{
    CoreStr d = core_str_from_cstr(dir);
    return core_str_eq(core_path_parent(d), d);
}

static bool isDirectory(const char *path)
{
    PlatFileInfo fi;
    return plat_file_info(path, &fi, NULL) == CORE_STATUS_OK && fi.is_dir;
}

/* ---- Construction ------------------------------------------------------- */

/* The list's size, in characters and lines; the places' width. */
enum { LIST_CHARS = 48, LIST_LINES = 12, PLACE_CHARS = 12 };

UIFileDialog::UIFileDialog(Mode mode, const char *title)
    : UIDialog(title), _mode(mode), _pathBar(new UIPathBar()), _places(new UIListBox()),
      _files(new UIListBox()), _name(new UITextInput()), _types(new UIComboBox()),
      _dirRows(0), _parentRow(false), _showHidden(false), _dirChosen(false),
      _markIcon(UI_ICON_NONE)
{
    CoreStrBuf cwd;
    build();
    addStandardPlaces();
    core_strbuf_init(&cwd);
    if (plat_current_dir(&cwd, NULL) != CORE_STATUS_OK || !go(core_strbuf_cstr(&cwd))) {
        go("/");
    }
    core_strbuf_fini(&cwd);
}

/* The screen's chooser folder, unless the caller chose one. */
void UIFileDialog::onExec()
{
    const UIString &last = screen()->chooserFolder();
    if (!_dirChosen && !last.empty()) {
        go(last.cStr());
    }
}

UIFileDialog::~UIFileDialog()
{
}

/* Where to look; the places and the folder's contents; the name and the
 * type with the buttons beside them (see the header). */
void UIFileDialog::build()
{
    static const char *const OK_LABELS[] = { "&Open", "&Save", "&Select" };   /* by Mode */
    bool folders = _mode == MODE_FOLDER;
    UIGrid *where = new UIGrid(), *form = new UIGrid();
    UIBox *views = new UIBox(UI_HORIZONTAL);
    UIButton *ok = new UIButton(OK_LABELS[_mode], UI_COMMAND_OK);
    UIButton *cancel = new UIButton("Cancel", UI_COMMAND_CANCEL);
    UILabel *typeLabel = new UILabel("Files of &type:", _types);

    where->addRow(new UILabel("Look &in:", _pathBar), _pathBar);
    _places->setFramed(true);
    _places->setTextSize(PLACE_CHARS, 0);
    _files->setFramed(true);
    _files->setTextSize(LIST_CHARS, LIST_LINES);
    views->add(_places, 0);
    views->add(_files);
    form->add(new UILabel(folders ? "&Folder:" : "File &name:", _name), 0, 0);
    form->add(_name, 0, 1);
    form->add(ok, 0, 2, 1, 1, UI_ALIGN_FILL);
    form->add(typeLabel, 1, 0);
    form->add(_types, 1, 1);
    form->add(cancel, 1, 2, 1, 1, UI_ALIGN_FILL);
    typeLabel->setVisible(!folders);
    _types->setVisible(!folders);
    ok->setDefault(true);

    add(where);
    add(views);
    add(form);
    setInitialFocus(_name);
}

void UIFileDialog::addStandardPlaces()
{
    static const struct {
        PlatUserDir dir;
        const char *label;
    } USER[] = {
        { PLAT_USER_DIR_HOME, "Home" },
        { PLAT_USER_DIR_DESKTOP, "Desktop" },
        { PLAT_USER_DIR_DOCUMENTS, "Documents" },
        { PLAT_USER_DIR_DOWNLOADS, "Downloads" },
    };
    CoreStrBuf path;
    size_t i;

    core_strbuf_init(&path);
    for (i = 0; i < CORE_ARRAY_COUNT(USER); i++) {
        if (plat_user_dir(USER[i].dir, &path, NULL) == CORE_STATUS_OK) {
            addPlace(USER[i].label, core_strbuf_cstr(&path));
        }
    }
    if (app_dir(APP_DIR_PROGRAM, NULL, &path, NULL) == CORE_STATUS_OK) {
        addPlace("Program", core_strbuf_cstr(&path));
    }
    plat_roots(addRootPlace, this);
    core_strbuf_fini(&path);
}

/* A root of the file systems: "Root" for "/", a drive by its letter ("C:"). */
void UIFileDialog::addRootPlace(const char *path, void *user)
{
    UIFileDialog *d = static_cast<UIFileDialog *>(user);
    if (strcmp(path, "/") == 0) {
        d->addPlace("Root", path);
    } else {
        UIString label(path, strlen(path) - 1);   /* without its separator */
        d->addPlace(label.cStr(), path);
    }
}

void UIFileDialog::addPlace(const char *label, const char *path)
{
    UIString full;
    UIDirectoryListing::resolve("/", path, &full);
    _places->addItem(label);
    _placePaths.add(full.cStr());
}

void UIFileDialog::addFilter(const char *name, const char *patterns, bool showPatterns)
{
    CoreStrBuf label;
    core_strbuf_init(&label);
    if (showPatterns) {
        core_strbuf_append_fmt(&label, "%s (%s)", name, patterns);
    } else {
        core_strbuf_append(&label, name, strlen(name));
    }
    _types->addItem(core_strbuf_cstr(&label));
    core_strbuf_fini(&label);
    _patterns.add(patterns);
    if (_types->selected() < 0) {
        _types->setSelected(0);
    }
    refresh();
}

void UIFileDialog::setDirectory(const char *dir)
{
    _dirChosen = true;
    if (!go(dir)) {
        UIDirectoryListing::resolve("/", dir, &_dir);   /* shown; error() says why */
        _pathBar->setPath(_dir.cStr());
    }
}

void UIFileDialog::setFileName(const char *name)
{
    _name->setText(name);
}

void UIFileDialog::setShowHidden(bool show)
{
    _showHidden = show;
    refresh();
}

const char *UIFileDialog::patterns() const
{
    int t = _types->selected();
    if (!_custom.empty()) {
        return _custom.cStr();
    }
    return t >= 0 && _mode != MODE_FOLDER ? _patterns.at(t).cStr() : "";
}

/* ---- Navigation --------------------------------------------------------- */

bool UIFileDialog::go(const char *dir)
{
    CoreError err;
    CoreStrBuf line;
    UIString target;
    int i;

    if (!dir[0]) {
        return false;
    }
    UIDirectoryListing::resolve("/", dir, &target);
    core_error_clear(&err);
    if (!_listing.read(target.cStr(), patterns(), _mode == MODE_FOLDER, _showHidden, &err)) {
        _error.set(err.message);
        return false;
    }
    _error.set("");
    _dir = target;
    _files->clear();
    _parentRow = !isRoot(_dir.cStr());
    if (_parentRow) {
        _files->addItem("../", UI_ICON_FOLDER);
    }
    core_strbuf_init(&line);
    for (i = 0; i < _listing.dirs().count(); i++) {
        UIString full;
        UIDirectoryListing::resolve(_dir.cStr(), _listing.dirs().at(i).cStr(), &full);
        core_strbuf_clear(&line);
        core_strbuf_append_fmt(&line, "%s/", _listing.dirs().at(i).cStr());
        _files->addItem(core_strbuf_cstr(&line),
                        marked(full.cStr()) ? _markIcon : UI_ICON_FOLDER);
    }
    core_strbuf_fini(&line);
    _dirRows = _files->count();
    for (i = 0; i < _listing.files().count(); i++) {
        _files->addItem(_listing.files().at(i).cStr(), UI_ICON_FILE);
    }
    _files->setSelected(_files->count() > 0 ? 0 : -1);
    _pathBar->setPath(_dir.cStr());
    _places->setSelected(_placePaths.find(_dir.cStr()));
    if (_mode == MODE_FOLDER) {
        _name->setText("");
    }
    rowChanged();
    return true;
}

void UIFileDialog::navigate(const char *dir)
{
    if (!go(dir)) {
        _places->setSelected(_placePaths.find(_dir.cStr()));   /* where it still is */
        if (running()) {
            UIMessageBox::show(this, "Folder", _error.cStr(), UI_MESSAGE_OK);
        }
    }
}

/* A file's name (a folder's in MODE_FOLDER) goes into the name field. */
void UIFileDialog::rowChanged()
{
    int row = _files->selected();
    const char *name;

    if (row < 0 || (_parentRow && row == 0)) {
        return;
    }
    name = _files->item(row).cStr();
    if (row >= _dirRows) {
        _name->setText(name);
    } else if (_mode == MODE_FOLDER || markedRow(row)) {
        UIString plain(name, strlen(name) - 1);   /* without its '/' */
        _name->setText(plain.cStr());
    }
}

/* Opens the folder of row `row`; going up selects the folder we came from. */
void UIFileDialog::enterRow(int row)
{
    bool up = _parentRow && row == 0;
    UIString target, came;
    CoreStr name = core_path_filename(core_str_from_cstr(_dir.cStr()));
    int i;

    came.set(name.ptr, name.len);
    UIDirectoryListing::resolve(_dir.cStr(), _files->item(row).cStr(), &target);
    navigate(target.cStr());
    if (_dir.equals(target.cStr()) && up) {
        for (i = 0; i < _dirRows; i++) {
            const UIString &item = _files->item(i);
            if (item.length() == came.length() + 1 &&
                strncmp(item.cStr(), came.cStr(), came.length()) == 0) {
                _files->setSelected(i);
                rowChanged();
                break;
            }
        }
    }
}

bool UIFileDialog::onNotify(const UINotification &n)
{
    if (n.source == _files && n.kind == UI_NOTIFY_CHANGED) {
        rowChanged();
        return true;
    }
    if (n.source == _files && n.kind == UI_NOTIFY_ACTIVATED) {
        int row = _files->selected();
        if (markedRow(row)) {
            end(UI_COMMAND_OK);
        } else if (row >= 0 && row < _dirRows) {
            enterRow(row);
        } else if (row >= 0) {
            end(UI_COMMAND_OK);
        }
        return true;
    }
    if (n.source == _places && n.kind == UI_NOTIFY_CHANGED) {
        int place = _places->selected();
        if (place >= 0) {
            navigate(_placePaths.at(place).cStr());
        }
        return true;
    }
    if (n.source == _pathBar && n.kind == UI_NOTIFY_ACTIVATED) {
        UIString target;
        _pathBar->segmentPath(_pathBar->chosen(), &target);
        navigate(target.cStr());
        return true;
    }
    if (n.source == _types && n.kind == UI_NOTIFY_CHANGED) {
        _custom.set("");
        refresh();
        return true;
    }
    return UIDialog::onNotify(n);
}

/* ---- Accepting ---------------------------------------------------------- */

bool UIFileDialog::canEnd(UICommandId result)
{
    if (result != UI_COMMAND_OK) {
        return true;
    }
    if (!accept()) {
        return false;
    }
    if (_mode == MODE_FOLDER) {
        screen()->chooserFolder() = _path;
    } else {
        CoreStr dir = core_path_parent(core_str_make(_path.cStr(), _path.length()));
        screen()->chooserFolder().set(dir.ptr, dir.len);
    }
    return true;
}

static void message(UIWidget *dialog, const char *title, const char *fmt, const char *path)
{
    CoreStrBuf msg;
    core_strbuf_init(&msg);
    core_strbuf_append_fmt(&msg, fmt, path);
    UIMessageBox::show(dialog, title,
                       core_strbuf_cstr(&msg), UI_MESSAGE_OK);
    core_strbuf_fini(&msg);
}

/* What OK does with the name field (see the header). */
bool UIFileDialog::accept()
{
    const char *text = _name->text().cStr();
    PlatFileInfo fi;
    UIString full;
    bool exists;

    if (!text[0]) {
        int row = _files->selected();
        if (_mode == MODE_FOLDER) {
            _path = _dir;
            return true;
        }
        if (row >= 0 && row < _dirRows) {
            enterRow(row);
        }
        return false;
    }
    if (UIDirectoryListing::hasWildcards(text) && _mode != MODE_FOLDER) {
        _custom.set(text);
        refresh();
        return false;
    }
    UIDirectoryListing::resolve(_dir.cStr(), text, &full);
    exists = plat_file_info(full.cStr(), &fi, NULL) == CORE_STATUS_OK;
    if (_mode == MODE_FOLDER) {
        if (!exists || !fi.is_dir) {
            message(this, "Folder", "Folder not found: %s", full.cStr());
            return false;
        }
        _path = full;
        return true;
    }
    if (exists && fi.is_dir && marked(full.cStr())) {
        _path = full;
        return true;
    }
    if (exists && fi.is_dir) {
        if (go(full.cStr())) {
            _name->setText("");
        }
        return false;
    }
    if (_mode == MODE_OPEN && !exists) {
        message(this, "Open", "File not found: %s", full.cStr());
        return false;
    }
    if (_mode == MODE_SAVE) {
        CoreStr parentDir = core_path_parent(core_str_from_cstr(full.cStr()));
        UIString dir(parentDir.ptr, parentDir.len);
        if (!isDirectory(dir.cStr())) {
            message(this, "Save", "Folder not found: %s", dir.cStr());
            return false;
        }
        if (exists) {
            CoreStrBuf msg;
            bool replace;
            core_strbuf_init(&msg);
            core_strbuf_append_fmt(&msg, "%s already exists. Replace it?", full.cStr());
            replace = UIMessageBox::show(this, "Save",
                                         core_strbuf_cstr(&msg),
                                         UI_MESSAGE_YES_NO) == UI_COMMAND_YES;
            core_strbuf_fini(&msg);
            if (!replace) {
                return false;
            }
        }
    }
    _path = full;
    return true;
}

/* ---- Marked folders ------------------------------------------------------ */

void UIFileDialog::markFolders(const char *fileName, UIIcon icon)
{
    _markFile.set(fileName);
    _markIcon = icon;
    refresh();
}

bool UIFileDialog::marked(const char *path) const
{
    CoreStrBuf   inside;
    PlatFileInfo fi;
    bool         is;
    if (_markFile.empty()) {
        return false;
    }
    core_strbuf_init(&inside);
    core_strbuf_append_cstr(&inside, path);
    core_path_append(&inside, core_str_from_cstr(_markFile.cStr()));
    is = plat_file_info(core_strbuf_cstr(&inside), &fi, NULL) == CORE_STATUS_OK && !fi.is_dir;
    core_strbuf_fini(&inside);
    return is;
}

bool UIFileDialog::markedRow(int row) const
{
    return !_markFile.empty() && row >= (_parentRow ? 1 : 0) && row < _dirRows &&
           _files->icon(row) == _markIcon;
}
