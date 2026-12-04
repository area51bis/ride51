#include "ide/config/IDEPlatformSettingsDialog.h"

#include "ide/build/IDEToolchains.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

enum { DESCRIPTION_CHARS = 72, TEXT_MAX = 1024 };

static const char *const PAGE_LABELS[IDE_BUILD_CATEGORY_COUNT] = {
    "&Tools", "&Build", "&Platform", "Tool &options", "&Run",
};

static const char NOTE[] =
    "What a file outside a project is built and run with, and what every project of the "
    "platform inherits.";

IDEPlatformSettingsDialog::IDEPlatformSettingsDialog(IDEPlatformGlobals *globals,
                                                     const char *platform)
    : UIDialog("Platform settings"), _globals(globals), _platforms(new UIComboBox()),
      _count(0), _description(new UIStaticText(NOTE)), _shown(0)
{
    static const char *const ORIGINS[IDE_ORIGIN_COUNT] = { "default", "platform", "project",
                                                          "configuration", "run" };
    UIBox *top = new UIBox(UI_HORIZONTAL);
    int    p, c;

    memcpy(_origins, ORIGINS, sizeof _origins);
    _count = CORE_MIN(IDEToolchains::platformCount(), (int)MAX_PLATFORMS);
    top->add(new UILabel("Pl&atform:", _platforms));
    top->add(_platforms, 1);
    add(top);
    for (p = 0; p < _count; p++) {
        const char *id = IDEToolchains::platformId(p);
        _platforms->addItem(IDEToolchains::platformName(id));
        _layers[p].assign(_globals->layer(id));
        layerText(_layers[p], &_before[p]);
        _tabs[p] = new UITabControl();
        for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
            _pages[p][c] = new IDESettingsPage((IDESettingCategory)c, id);
            _pages[p][c]->setListener(this);
            _tabs[p]->addTab(PAGE_LABELS[c], _pages[p][c]);
        }
        add(_tabs[p], 1);
        if (strcmp(id, platform) == 0) {
            _shown = p;
        }
    }
    _description->setTextSize(DESCRIPTION_CHARS, 2);
    add(_description);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    _platforms->setSelected(_shown);
    showPlatform();
}

IDEPlatformSettingsDialog::~IDEPlatformSettingsDialog() {}

void IDEPlatformSettingsDialog::layerText(const IDESettingsLayer &layer, UIString *out)
{
    CoreStrBuf     text;
    CoreJsonWriter w;
    core_strbuf_init(&text);
    core_json_writer_init(&w, &text, 0);
    layer.write(&w);
    out->set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
}

/* The chosen platform's pages, over the built-in defaults. */
void IDEPlatformSettingsDialog::showPlatform()
{
    const IDESettingsLayer *layers[IDE_ORIGIN_COUNT] = { NULL, NULL, NULL, NULL, NULL };
    int                     p, c;
    _defaults.resolve(IDEToolchains::platformId(_shown), layers);
    for (p = 0; p < _count; p++) {
        _tabs[p]->setVisible(p == _shown);
    }
    for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
        _pages[_shown][c]->setLayer(&_layers[_shown], true, &_defaults, _origins);
    }
    if (parent()) {
        parent()->layout();
    }
}

void IDEPlatformSettingsDialog::selectPlatform(int index)
{
    _platforms->setSelected(index);
    _shown = CORE_CLAMP(index, 0, _count - 1);
    showPlatform();
}

bool IDEPlatformSettingsDialog::save()
{
    int p;
    for (p = 0; p < _count; p++) {
        UIString  now;
        CoreError err;
        layerText(_layers[p], &now);
        if (now.equals(_before[p].cStr())) {
            continue;   /* not changed: its file stays as it is (or missing) */
        }
        core_error_clear(&err);
        if (!_globals->save(IDEToolchains::platformId(p), _layers[p], &err)) {
            UIMessageBox::show(this, "Platform settings", err.message, UI_MESSAGE_OK);
            return false;
        }
        _before[p] = now;
    }
    return true;
}

void IDEPlatformSettingsDialog::showPage(IDESettingCategory category)
{
    for (int p = 0; p < _count; p++) {
        _tabs[p]->setCurrent(category);
    }
}

bool IDEPlatformSettingsDialog::canEnd(UICommandId result)
{
    return result != UI_COMMAND_OK || save();
}

bool IDEPlatformSettingsDialog::onNotify(const UINotification &n)
{
    if (n.source == _platforms && n.kind == UI_NOTIFY_CHANGED) {
        selectPlatform(_platforms->selected());
        return true;
    }
    return UIDialog::onNotify(n);
}

void IDEPlatformSettingsDialog::settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                               const char *problem)
{
    UIString text;
    CORE_UNUSED(page);
    IDESettingsPage::describe(info, problem, &text);
    _description->setText(text.cStr());
}

/* Nothing described once the focus leaves the settings: the note again. */
void IDEPlatformSettingsDialog::settingLeft(IDESettingsPage &page)
{
    CORE_UNUSED(page);
    _description->setText(NOTE);
}
