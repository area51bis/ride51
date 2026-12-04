#include "ide/config/IDESettingsDialog.h"

#include "ui/modern/UIPixelFont.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIStaticText.h"
#include "ui/widgets/UITabControl.h"

#include <stdio.h>
#include <string.h>

/* The Keymap page's buttons' commands, handled here. */
#define CMD_CHANGE "settings.keymap.change"
#define CMD_REMOVE "settings.keymap.remove"
#define CMD_RESET  "settings.keymap.reset"

enum { LIST_LINES = 14, DESCRIPTION_CHARS = 72 };

/* ---- The key asked for ---------------------------------------------------------- */

/* Takes the key pressed (with its modifiers) as it comes, but Enter and Esc alone, which
 * end the dialog, and Tab, which goes on to its buttons. */
class IDEKeyField : public UIStaticText {
public:
    IDEKeyField() : UIStaticText("Press the keys") { setFocusable(true); }
    UIShortcut shortcut;

    virtual bool onKey(const UIKeyEvent &e)
    {
        static const PlatScancode MODIFIERS[] = {
            PLAT_SCANCODE_LCTRL, PLAT_SCANCODE_RCTRL, PLAT_SCANCODE_LSHIFT, PLAT_SCANCODE_RSHIFT,
            PLAT_SCANCODE_LALT, PLAT_SCANCODE_RALT, PLAT_SCANCODE_LGUI, PLAT_SCANCODE_RGUI,
        };
        uint32_t mods = e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT);
        CoreStrBuf text;
        size_t i;
        if (!mods && (e.scancode == PLAT_SCANCODE_RETURN || e.scancode == PLAT_SCANCODE_ESCAPE ||
                      e.scancode == PLAT_SCANCODE_TAB)) {
            return false;
        }
        for (i = 0; i < CORE_ARRAY_COUNT(MODIFIERS); i++) {
            if (e.scancode == MODIFIERS[i]) {
                return true;   /* the key comes with them */
            }
        }
        shortcut = UIShortcut(PLAT_KEY_IS_CHAR(e.key) ? e.key : PLAT_KEY_FROM_SCANCODE(e.scancode),
                              mods);
        core_strbuf_init(&text);
        UICommandTable::formatShortcut(shortcut, &text);
        setText(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
        return true;
    }
};

class IDEKeyDialog : public UIDialog {
public:
    explicit IDEKeyDialog(const char *command) : UIDialog("Keyboard shortcut"),
                                                 _field(new IDEKeyField())
    {
        char what[160];
        snprintf(what, sizeof what, "The key for %s:", command);
        add(new UIStaticText(what));
        _field->setTextSize(IDESettingsDialog::KEY_CHARS + 10, 1);
        add(_field);
        addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
        addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
        setInitialFocus(_field);
    }
    UIShortcut shortcut() const { return _field->shortcut; }

private:
    IDEKeyField *_field;
};

/* ---- The dialog ------------------------------------------------------------------- */

IDESettingsDialog::IDESettingsDialog(UICommandTable *table, IDEKeymap *keymap,
                                     IDEEditorLayers *editor, const UIThemeRegistry &themes,
                                     const UIAppearance &appearance, const UIStringList &fonts)
    : UIDialog("Settings"), _table(table), _keymap(keymap), _themes(themes),
      _styles(new UIComboBox()), _themeBox(new UIComboBox()), _zoomBox(new UIComboBox()),
      _fontBox(new UIComboBox()),
      _fontSizeBox(new UIComboBox()), _presets(new UIComboBox()),
      _list(new UIListBox()), _editor(editor),
      _editorPage(new IDESettingsPage(IDE_CATEGORY_EDITOR, "")),
      _codeStyle(new IDECodeStylePage(this)), _description(new UIStaticText(""))
{
    UITabControl *pages = new UITabControl();
    pages->addTab("&Appearance", appearancePage(appearance, fonts));
    pages->addTab("&Keymap", keymapPage());
    pages->addTab("E&ditor", _editorPage);
    pages->addTab("Code &Style", _codeStyle);
    _editorPage->setListener(this);
    IDEEditorLayers::resolve(NULL, NULL, NULL, IDE_EDITOR_IDE, &_defaults);
    _editorPage->setLayer(&_editor->settings(), true, &_defaults,
                          IDEEditorLayers::originNames());
    _codeStyle->setLayers(_editor, NULL);
    _description->setTextSize(DESCRIPTION_CHARS, 2);
    add(pages, 1);
    add(_description);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
}

UIWidget *IDESettingsDialog::appearancePage(const UIAppearance &appearance,
                                            const UIStringList &fonts)
{
    UIGrid *grid = new UIGrid();
    char    size[8];
    int     i, found;
    _styles->addItem("Retro");
    _styles->addItem("Modern");
    _styles->setSelected(appearance.style);
    for (i = 0; i < _themes.count(); i++) {
        _themeBox->addItem(_themes.name(i));
    }
    _themeBox->setSelected(CORE_MAX(_themes.find(appearance.theme.cStr()), 0));
    grid->addRow(new UILabel("&Style:", _styles), _styles);
    grid->addRow(new UILabel("&Theme:", _themeBox), _themeBox);
    for (i = UIApplication::ZOOM_AUTO; i <= UIApplication::MAX_ZOOM; i++) {
        _zoomBox->addItem(UIApplication::zoomName(i));
    }
    _zoomBox->setSelected(CORE_CLAMP(appearance.zoom, (int)UIApplication::ZOOM_AUTO,
                                     (int)UIApplication::MAX_ZOOM));
    grid->addRow(new UILabel("&Zoom:", _zoomBox), _zoomBox);
    /* The built-in font first; the font chosen stays in the list, also when it is no longer
     * installed. */
    _fontBox->addItem(UIApplication::BUILTIN_FONT);
    for (i = 0; i < fonts.count(); i++) {
        _fontBox->addItem(fonts.at(i).cStr());
    }
    if (!appearance.font.empty() && fonts.find(appearance.font.cStr()) < 0) {
        _fontBox->addItem(appearance.font.cStr());
    }
    found = fonts.find(appearance.font.cStr());
    _fontBox->setSelected(appearance.font.empty() ? 0 : found >= 0 ? 1 + found : 1 + fonts.count());
    for (i = UIPixelFont::MIN_SIZE; i <= UIPixelFont::MAX_SIZE; i++) {
        snprintf(size, sizeof size, "%d", i);
        _fontSizeBox->addItem(size);
    }
    _fontSizeBox->setSelected(CORE_CLAMP(appearance.fontSize, (int)UIPixelFont::MIN_SIZE,
                                         (int)UIPixelFont::MAX_SIZE) - UIPixelFont::MIN_SIZE);
    grid->addRow(new UILabel("&Font:", _fontBox), _fontBox);
    grid->addRow(new UILabel("Si&ze:", _fontSizeBox), _fontSizeBox);
    grid->setColumnStretch(1, 1);
    enableFont();
    return grid;
}

void IDESettingsDialog::enableFont()
{
    bool modern = _styles->selected() == UI_STYLE_MODERN;
    _fontBox->setEnabled(modern);
    _fontSizeBox->setEnabled(modern && _fontBox->selected() > 0);   /* a system font's */
}

UIAppearance IDESettingsDialog::appearance() const
{
    UIAppearance a;
    a.style = (UIStyle)_styles->selected();
    a.theme.set(_themes.id(CORE_MAX(_themeBox->selected(), 0)));
    a.zoom = _zoomBox->selected();
    a.font.set(_fontBox->selected() > 0 ? _fontBox->selectedText() : "");
    a.fontSize = UIPixelFont::MIN_SIZE + CORE_MAX(_fontSizeBox->selected(), 0);
    return a;
}

UIWidget *IDESettingsDialog::keymapPage()
{
    UIBox  *page = new UIBox(UI_VERTICAL);
    UIGrid *top = new UIGrid();
    UIBox  *buttons = new UIBox(UI_HORIZONTAL);
    int     i;
    for (i = 0; i < IDEKeymap::presetCount(); i++) {
        _presets->addItem(IDEKeymap::presetName(i));
    }
    _presets->setSelected(_keymap->preset());
    top->addRow(new UILabel("K&eymap:", _presets), _presets);
    top->setColumnStretch(1, 1);
    _list->setFramed(true);
    _list->setTextSize(LABEL_CHARS + KEY_CHARS + 2, LIST_LINES);
    buttons->add(new UIButton("&Change...", CMD_CHANGE));
    buttons->add(new UIButton("&Remove", CMD_REMOVE));
    buttons->add(new UIButton("R&eset", CMD_RESET));
    page->add(top);
    page->add(_list, 1);
    page->add(buttons);
    fillList();
    return page;
}

void IDESettingsDialog::settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                       const char *problem)
{
    UIString text;
    CORE_UNUSED(page);
    IDESettingsPage::describe(info, problem, &text);
    _description->setText(text.cStr());
}

/* Nothing described once the focus leaves the settings: the note again. */
void IDESettingsDialog::settingLeft(IDESettingsPage &page)
{
    CORE_UNUSED(page);
    _description->setText("");
}

UICommandId IDESettingsDialog::commandAt(int row) const
{
    return row >= 0 && row < _ids.count() ? UICommandId(_ids.at(row).cStr()) : UICommandId();
}

/* Every command with a label, by its label: "Build ......... Ctrl+F9". */
void IDESettingsDialog::fillList()
{
    int selected = _list->selected(), i;
    _list->clear();
    _ids.clear();
    for (i = 0; i < _table->count(); i++) {
        UICommandId     id = _table->idAt(i);
        const UIString &label = _table->label(id).text();
        CoreStrBuf      row;
        size_t          n;
        if (label.empty() || id.isStandard()) {
            continue;
        }
        core_strbuf_init(&row);
        core_strbuf_append_cstr(&row, label.cStr());
        for (n = label.charCount(); n < (size_t)LABEL_CHARS; n++) {
            core_strbuf_append_char(&row, ' ');
        }
        core_strbuf_append_char(&row, ' ');
        UICommandTable::formatShortcut(_table->shortcut(id), &row);
        _list->addItem(core_strbuf_cstr(&row));
        _ids.add(id.text());
        core_strbuf_fini(&row);
    }
    _list->setSelected(selected >= 0 && selected < _list->count() ? selected : 0);
}

void IDESettingsDialog::setShortcut(int row, UIShortcut shortcut)
{
    UICommandId id = commandAt(row);
    CoreStrBuf  keys;
    if (id.empty()) {
        return;
    }
    core_strbuf_init(&keys);
    UICommandTable::formatShortcut(shortcut, &keys);
    _keymap->setKeys(id.text(), core_strbuf_cstr(&keys));
    core_strbuf_fini(&keys);
    _keymap->apply(*_table);
    fillList();
}

bool IDESettingsDialog::askKey(const char *command, UIShortcut *out)
{
    IDEKeyDialog dialog(command);
    if (dialog.exec(this) != UI_COMMAND_OK || dialog.shortcut().empty()) {
        return false;
    }
    *out = dialog.shortcut();
    return true;
}

bool IDESettingsDialog::onNotify(const UINotification &n)
{
    int row = _list->selected();
    UIShortcut shortcut;
    if (n.kind == UI_NOTIFY_CHANGED && (n.source == _styles || n.source == _fontBox)) {
        enableFont();
        return true;
    }
    if (n.kind == UI_NOTIFY_CHANGED && n.source == _presets) {
        _keymap->setPreset(_presets->selected());
        _keymap->apply(*_table);
        fillList();
        return true;
    }
    if (n.kind != UI_NOTIFY_COMMAND && !(n.kind == UI_NOTIFY_ACTIVATED && n.source == _list)) {
        return UIDialog::onNotify(n);
    }
    if (n.kind == UI_NOTIFY_ACTIVATED || n.command == UICommandId(CMD_CHANGE)) {
        if (!commandAt(row).empty() &&
            askKey(_table->label(commandAt(row)).text().cStr(), &shortcut)) {
            setShortcut(row, shortcut);
        }
        return true;
    }
    if (n.command == UICommandId(CMD_REMOVE)) {
        setShortcut(row, UIShortcut());
        return true;
    }
    if (n.command == UICommandId(CMD_RESET)) {
        _keymap->clearChanges();
        _keymap->apply(*_table);
        fillList();
        return true;
    }
    return UIDialog::onNotify(n);
}
