/*
 * ide/config/IDESettingsDialog.h - The IDE's own settings (D-072;
 * IntelliJ's File ▸ Settings), one page each:
 *   - Appearance: the style (Retro, Modern), the theme, which View held
 *     before, the zoom (IntelliJ's: everything drawn 1 to 4 times as
 *     large, or the desktop's, UIApplication::setZoom), the font of the
 *     modern style, "System" (the built-in one) or a monospaced font of the
 *     system, and that one's size (D-077; the retro style draws only the
 *     built-in font, so they are off with it);
 *   - Keymap: the keymap (IDEKeymap's presets) and every command with its
 *     key; Change... asks for a key (pressed, as IntelliJ's Keyboard
 *     Shortcut dialog: the one it was given and what had it), Remove
 *     leaves the command without one, Reset goes back to the keymap's;
 *   - Editor: how the editor shows and edits (the Editor category's
 *     settings: line numbers, whitespaces, guides, the matched brace,
 *     auto-indent);
 *   - Code Style: the IDE's code style, of every language or of one
 *     (IDECodeStylePage), which projects may override.
 *
 *   ┌ Settings ─────────────────────────────────────────────┐
 *   │ Appearance │ Keymap │ Editor │ Code Style │            │
 *   │ Keymap: [IntelliJ IDEA             v]                  │
 *   │ ┌───────────────────────────────────────────────────┐  │
 *   │ │Build                               Ctrl+F9        │  │
 *   │ │Run                                 Shift+F10      │  │
 *   │ └───────────────────────────────────────────────────┘  │
 *   │ [Change...] [Remove] [Reset]                           │
 *   │                                           [OK][Cancel] │
 *
 * The keys show in the command table as they are chosen (the table is
 * the one the IDE runs with); the caller keeps the keymap it had and
 * applies it again on Cancel. The appearance is given back (appearance()):
 * it changes once the dialog is closed. The editor's
 * layers are edited in place: the caller keeps a copy and puts it back on
 * Cancel. Below the pages, the description of the editor's setting
 * focused, or why its value is not valid.
 * Ownership: as every UIDialog. Thread-safety: UI thread only.
 */
#ifndef IDE_CONFIG_SETTINGS_DIALOG_H
#define IDE_CONFIG_SETTINGS_DIALOG_H

#include "ide/config/IDECodeStylePage.h"
#include "ide/config/IDEKeymap.h"
#include "ui/UIApplication.h"
#include "ui/UIThemeRegistry.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIListBox.h"
#include "ui/widgets/UIStaticText.h"

class IDESettingsDialog : public UIDialog, private IDESettingsPageListener {
public:
    enum { LABEL_CHARS = 44, KEY_CHARS = 22 };

    /* `keymap` is edited in place and applied to `table` at once; so is
     * `editor`, the IDE's editor settings. Appearance starts at `appearance`;
     * `fonts` are the monospaced families installed. */
    IDESettingsDialog(UICommandTable *table, IDEKeymap *keymap, IDEEditorLayers *editor,
                      const UIThemeRegistry &themes, const UIAppearance &appearance,
                      const UIStringList &fonts);

    /* What Appearance chose. */
    UIAppearance appearance() const;
    UIComboBox  *fontBox() const { return _fontBox; }
    UIComboBox  *fontSizeBox() const { return _fontSizeBox; }
    UIComboBox  *styleBox() const { return _styles; }
    UIListBox  *commandList() const { return _list; }
    UIComboBox *presets() const { return _presets; }
    IDESettingsPage  *editorPage() const { return _editorPage; }
    IDECodeStylePage *codeStylePage() const { return _codeStyle; }
    const UIString   &description() const { return _description->text(); }
    /* The command of a row of the list. */
    UICommandId commandAt(int row) const;
    /* Gives the chosen command `shortcut` (as Change... does with the key pressed). */
    void        setShortcut(int row, UIShortcut shortcut);

    virtual bool onNotify(const UINotification &n);

protected:
    /* Asks for a key (virtual so tests answer); false: cancelled. */
    virtual bool askKey(const char *command, UIShortcut *out);

private:
    UICommandTable        *_table;
    IDEKeymap             *_keymap;
    const UIThemeRegistry &_themes;
    UIComboBox            *_styles;
    UIComboBox            *_themeBox;
    UIComboBox            *_zoomBox;
    UIComboBox            *_fontBox;
    UIComboBox            *_fontSizeBox;
    UIComboBox            *_presets;
    UIListBox             *_list;
    UIStringList           _ids;   /* the command of each row */
    IDEEditorLayers       *_editor;
    IDEResolvedConfig      _defaults;   /* what the Editor page's values are over */
    IDESettingsPage       *_editorPage;
    IDECodeStylePage      *_codeStyle;
    UIStaticText          *_description;

    UIWidget *appearancePage(const UIAppearance &appearance, const UIStringList &fonts);
    /* The font's rows enabled as the style and the font say. */
    void      enableFont();
    UIWidget *keymapPage();
    void      fillList();
    virtual void settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                const char *problem);
    virtual void settingLeft(IDESettingsPage &page);
};

#endif /* IDE_CONFIG_SETTINGS_DIALOG_H */
