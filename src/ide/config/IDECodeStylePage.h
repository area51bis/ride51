/*
 * ide/config/IDECodeStylePage.h - The Code Style page (04 §2; IntelliJ's
 * Editor ▸ Code Style): the code style of every language, or of the one
 * chosen, of the IDE (Settings) or of a project (Project settings).
 *
 *   Language: [Global                        v]
 *   Use tab character   [ ]                    default         Reset
 *   Tab size            [4                  ]  IDE             Reset
 *   ...
 *
 * The rows are the Code Style category's (IDESettingsPage), editing the
 * layer of the language chosen ("Global": the one every language
 * inherits) over what that layer inherits (IDEEditorLayers::resolve): a
 * project's general layer over the IDE's and, for a language, the IDE's
 * layer of that language too.
 *
 * Ownership: owns its controls; not the layers. Thread-safety: UI thread
 * only.
 */
#ifndef IDE_CONFIG_CODE_STYLE_PAGE_H
#define IDE_CONFIG_CODE_STYLE_PAGE_H

#include "ide/config/IDEEditorLayers.h"
#include "ide/config/IDESettingsPage.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIComboBox.h"

class IDECodeStylePage : public UIBox {
public:
    /* `listener` hears of the setting focused (not owned; may be NULL). */
    explicit IDECodeStylePage(IDESettingsPageListener *listener);
    virtual ~IDECodeStylePage();

    /* Edits `edited` (not owned): the IDE's when `ide` is NULL, otherwise a
     * project's over the IDE's `ide`. */
    void setLayers(IDEEditorLayers *edited, const IDEEditorLayers *ide);

    UIComboBox      *languages() const { return _languages; }
    IDESettingsPage *page() const { return _page; }
    /* Chooses, as the user would, Global (0) or IDELanguages::at(index - 1). */
    void             selectLanguage(int index);
    /* The id of the language chosen, or NULL for Global. */
    const char      *language() const;

    virtual bool onNotify(const UINotification &n);

private:
    UIComboBox            *_languages;
    IDESettingsPage       *_page;
    IDEEditorLayers       *_edited;
    const IDEEditorLayers *_ide;
    IDEResolvedConfig      _inherited;

    void show();

    IDECodeStylePage(const IDECodeStylePage &);
    IDECodeStylePage &operator=(const IDECodeStylePage &);
};

#endif /* IDE_CONFIG_CODE_STYLE_PAGE_H */
