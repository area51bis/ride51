/*
 * ide/config/IDESettingsPage.h - The settings of one category as a page
 * of a dialog, generated from the schema (05 §2, §3; D-055).
 *
 * One row per setting of the category that applies to the platform:
 *
 *   Optimization       [Speed                  v]  project     Reset
 *
 * its label, a control for its type (a drop-down list for a choice, a
 * check box for true or false, a field for a string or a whole number,
 * and a field of items separated by ';' for a list), where its value
 * comes from and
 * Reset. The page edits one layer (setLayer): a value the layer gives
 * shows "set here"; otherwise the control shows the value inherited from
 * the layers below and its origin by the names the caller gives
 * ("default", "platform", "project", "debug"; the editor's: "default",
 * "IDE", "IDE language"...). Changing a control sets
 * the value in the layer, even when it is the inherited one (an explicit
 * override); Reset removes it from the layer and the inherited value
 * shows again. A value the layer gives that is not valid shows "not
 * valid" and the control shows the inherited value until it is changed;
 * a number typed that is not one, or out of its range, is kept as typed
 * and shows "not valid" too.
 *
 * The description of the setting whose row has the focus, and why its
 * value is not valid, are told to a listener (the dialog shows them).
 * A page whose layer may not give its settings (a run configuration's
 * takes run.* only) shows the values and is disabled.
 *
 * Ownership: owns its controls; not the layer or the inherited settings.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_CONFIG_SETTINGS_PAGE_H
#define IDE_CONFIG_SETTINGS_PAGE_H

#include "ide/config/IDESettings.h"
#include "ui/widgets/UIGrid.h"

class IDESettingsPage;

class IDESettingsPageListener {
public:
    virtual ~IDESettingsPageListener();
    /* The row of `info` took the focus; `problem`: why the layer's value
     * is not valid ("" if it is). */
    virtual void settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                const char *problem) = 0;
    /* The focus left the page's rows (to another row, settingFocused follows): what
     * described the setting goes. */
    virtual void settingLeft(IDESettingsPage &page) = 0;
};

class IDESettingsPage : public UIGrid {
public:
    /* The settings of `category` that apply to `platform` ("" for the editor's). */
    IDESettingsPage(IDESettingCategory category, const char *platform);
    virtual ~IDESettingsPage();

    IDESettingCategory category() const { return _category; }
    int                count() const { return _count; }
    const IDESettingInfo &setting(int row) const;
    /* The row of `key`, or -1. */
    int                find(const char *key) const;

    void setListener(IDESettingsPageListener *listener) { _listener = listener; }
    /* What a dialog says of the setting focused: its description, or why the layer's value
     * is not valid. */
    static void describe(const IDESettingInfo &info, const char *problem, UIString *out);
    /* Edits `layer` (NULL: none; the page is then disabled, as it is when
     * `editable` is false) over `inherited`, the resolution of the layers
     * below; `origins` names each origin `inherited` may give (not copied). */
    void setLayer(IDESettingsLayer *layer, bool editable, const IDEResolvedConfig *inherited,
                  const char *const *origins);

    /* For tests and the dialog: a row's control, origin text and Reset. */
    UIWidget       *control(int row) const;
    const UIString &originText(int row) const;
    UIWidget       *resetButton(int row) const;
    /* The value the row shows, as the layer would take it (JSON text). */
    void            shownValue(int row, CoreStrBuf *out) const;
    /* Changes row `row` as the user would: a choice's index, a flag, a
     * text (lists: items separated by ';'; numbers: digits). */
    void            choose(int row, int index);
    void            check(int row, bool flag);
    void            type(int row, const char *text);
    void            reset(int row);

    virtual bool onNotify(const UINotification &n);

    /* A list as its field shows it: items separated by "; ". And back:
     * the items between ';', blanks around them dropped, empty ones left
     * out. */
    static void joinList(const UIStringList &items, CoreStrBuf *out);
    static void splitList(const char *text, UIStringList *out);
    /* A whole number as its field shows it (blanks around it allowed); false if it is not. */
    static bool readNumber(const char *text, long *out);

private:
    class Cell;
    struct Row;

    IDESettingCategory       _category;
    UIString                 _platform;
    Row                     *_rows;
    int                      _count;
    IDESettingsLayer        *_layer;
    const IDEResolvedConfig *_inherited;
    const char *const       *_origins;
    IDESettingsPageListener *_listener;

    void addSetting(const IDESettingInfo &info);
    void show(int row);
    void changed(int row);
    void focused(int row);
    void left();
    int  rowOf(const UIWidget *w) const;
    bool layerValue(int row, const CoreJsonValue **value, CoreError *why) const;

    IDESettingsPage(const IDESettingsPage &);
    IDESettingsPage &operator=(const IDESettingsPage &);
};

#endif /* IDE_CONFIG_SETTINGS_PAGE_H */
