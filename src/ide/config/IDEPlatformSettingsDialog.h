/*
 * ide/config/IDEPlatformSettingsDialog.h - Each platform's own settings
 * (D-072, Tools ▸ Platform settings...): the layer below every project
 * of the platform (05 §3, IDEPlatformGlobals), and what a loose file is
 * built and run with: its toolchain, how it is built, the platform's
 * own, the tools' options, how it runs (the emulator's machine).
 *
 *   Platform: [MS-DOS                v]
 *   ┌Tools┬Build┬Platform┬Tool options┬Run┐
 *   │ Toolchain          [Open Watcom C/C++ v]  default        Reset
 *   ...
 *   What the setting chosen does
 *                                                  [ OK ] [Cancel]
 *
 * Each value is set here or the built-in default (Reset). OK writes the
 * platforms changed (config/ride51/platforms/<id>.json); Cancel leaves
 * them as they were.
 * Ownership: as every UIDialog; it owns its copies of the layers.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_CONFIG_PLATFORM_SETTINGS_DIALOG_H
#define IDE_CONFIG_PLATFORM_SETTINGS_DIALOG_H

#include "ide/config/IDEPlatformGlobals.h"
#include "ide/config/IDESettingsPage.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIStaticText.h"
#include "ui/widgets/UITabControl.h"

class IDEPlatformSettingsDialog : public UIDialog, private IDESettingsPageListener {
public:
    enum { MAX_PLATFORMS = 8 };

    /* Edits copies of `globals`' layers, starting on `platform`'s. */
    IDEPlatformSettingsDialog(IDEPlatformGlobals *globals, const char *platform);
    virtual ~IDEPlatformSettingsDialog();

    UIComboBox      *platforms() const { return _platforms; }
    /* The page of `category` of the platform chosen. */
    IDESettingsPage *page(IDESettingCategory category) const
    {
        return _pages[_shown][category];
    }
    IDESettingsLayer &edited(int platform) { return _layers[platform]; }
    /* Shows every platform's page of `category` (Run ▸ Edit configurations: the Run page). */
    void             showPage(IDESettingCategory category);
    /* The tab shown (an IDESettingCategory). */
    int              shownPage() const { return _tabs[_shown]->current(); }
    /* Chooses platform `index` (IDEToolchains' order), as the user would. */
    void             selectPlatform(int index);
    /* Writes the platforms changed; false (told) if one could not be. */
    bool             save();

    virtual bool onNotify(const UINotification &n);

protected:
    virtual bool canEnd(UICommandId result);

private:
    IDEPlatformGlobals *_globals;
    IDESettingsLayer    _layers[MAX_PLATFORMS];
    IDEResolvedConfig   _defaults;
    UIComboBox         *_platforms;
    int                 _count;   /* platforms */
    UITabControl       *_tabs[MAX_PLATFORMS];   /* each platform's pages, one shown */
    IDESettingsPage    *_pages[MAX_PLATFORMS][IDE_BUILD_CATEGORY_COUNT];
    UIString            _before[MAX_PLATFORMS];   /* each layer as JSON when it opened */
    UIStaticText       *_description;
    int                 _shown;   /* the platform the pages are of */
    const char         *_origins[IDE_ORIGIN_COUNT];

    void showPlatform();
    static void layerText(const IDESettingsLayer &layer, UIString *out);
    virtual void settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                const char *problem);
    virtual void settingLeft(IDESettingsPage &page);
};

#endif /* IDE_CONFIG_PLATFORM_SETTINGS_DIALOG_H */
