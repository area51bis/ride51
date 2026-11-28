#include "ui/dock/UIDockCommands.h"

#include "ui/dock/UIDockArea.h"
#include "ui/dock/UIDockLayoutsDialog.h"
#include "ui/dock/UIDockNameDialog.h"

#include <string.h>

const char UIDockCommands::PANEL_PREFIX[] = "ui.panel.";

struct UIDockCommands::Def {
    const char                *id;
    const char                *label;
    PlatKey                    key;
    uint32_t                   modifiers;
    UIDockCommands::Action     run;
    UIDockCommands::Condition  enabled;   /* NULL = always */
    UIDockCommands::Condition  checked;   /* NULL = never */
    int                        arg;
};

#define SC(name) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_##name)
#define CTRL_SHIFT (PLAT_MOD_CTRL | PLAT_MOD_SHIFT)
#define C UIDockCommands

const UIDockCommands::Def UIDockCommands::DEFS[] = {
    { "ui.dock.modeDocked", "&Dock", PLAT_KEY_NONE, 0, &C::setMode, &C::hasActive, &C::isMode,
      UI_DOCK_MODE_DOCKED },
    { "ui.dock.modeFloat", "&Float", PLAT_KEY_NONE, 0, &C::setMode, &C::hasActive, &C::isMode,
      UI_DOCK_MODE_FLOAT },
    { "ui.dock.modeWindow", "&Window", PLAT_KEY_NONE, 0, &C::setMode, &C::canWindow,
      &C::isMode, UI_DOCK_MODE_WINDOW },
    { "ui.dock.hide", "&Hide", SC(ESCAPE), PLAT_MOD_SHIFT, &C::hide, &C::hasActive, NULL, 0 },
    { "ui.dock.hideAll", "Hide &all panels", SC(F12), CTRL_SHIFT, &C::hideAll, &C::hasPanels,
      &C::allHidden, 0 },
    { "ui.dock.maximize", "&Maximize panel", '\'', CTRL_SHIFT, &C::maximize, &C::hasPanels,
      &C::isMaximized, 0 },
    { "ui.dock.toDocuments", "Go to &documents", SC(ESCAPE), 0, &C::toDocuments,
      &C::hasActive, NULL, 0 },
    { "ui.dock.lastPanel", "&Last panel", SC(F12), 0, &C::lastPanel, &C::hasPanels, NULL, 0 },
    { "ui.dock.next", "&Next panel", SC(F6), PLAT_MOD_CTRL, &C::next, NULL, NULL, 1 },
    { "ui.dock.previous", "&Previous panel", SC(F6), CTRL_SHIFT, &C::next, NULL, NULL, -1 },
    { "ui.dock.menu", "Panel &menu", '-', PLAT_MOD_ALT, &C::menu, &C::hasActive, NULL, 0 },
    { "ui.dock.stretchLeft", "Stretch &left", SC(LEFT), CTRL_SHIFT, &C::stretch, &C::hasActive,
      NULL, UI_DOCK_LEFT },
    { "ui.dock.stretchRight", "Stretch &right", SC(RIGHT), CTRL_SHIFT, &C::stretch,
      &C::hasActive, NULL, UI_DOCK_RIGHT },
    { "ui.dock.stretchUp", "Stretch &up", SC(UP), CTRL_SHIFT, &C::stretch, &C::hasActive, NULL,
      UI_DOCK_TOP },
    { "ui.dock.stretchDown", "Stretch &down", SC(DOWN), CTRL_SHIFT, &C::stretch, &C::hasActive,
      NULL, UI_DOCK_BOTTOM },
    { "ui.dock.storeDefault", "&Store current layout as default", PLAT_KEY_NONE, 0,
      &C::storeDefault, &C::hasPanels, NULL, 0 },
    { "ui.dock.restoreDefault", "&Restore default layout", PLAT_KEY_NONE, 0,
      &C::restoreDefault, &C::hasPanels, NULL, 0 },
    { "ui.dock.saveLayout", "Save layout &as...", PLAT_KEY_NONE, 0, &C::saveLayout,
      &C::hasPanels, NULL, 0 },
    { "ui.dock.layouts", "&Layouts...", PLAT_KEY_NONE, 0, &C::layouts, &C::hasNamed, NULL, 0 },
};

#undef C
#undef CTRL_SHIFT
#undef SC

UIDockCommands::UIDockCommands(UIDockArea *area) : _area(area)
{
}

void UIDockCommands::addCommands(UICommandTable &table)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(DEFS); i++) {
        if (table.exists(DEFS[i].id)) {
            table.setHandler(DEFS[i].id, this);   /* a previous area's */
        } else {
            table.add(DEFS[i].id, DEFS[i].label, UIShortcut(DEFS[i].key, DEFS[i].modifiers),
                      this);
        }
    }
}

static UIMenu *submenu(const char *label, const char *const *ids, size_t count)
{
    UIMenu *menu = new UIMenu(label);
    size_t i;
    for (i = 0; i < count; i++) {
        if (ids[i]) {
            menu->addCommand(ids[i]);
        } else {
            menu->addSeparator();
        }
    }
    return menu;
}

UIMenu *UIDockCommands::panelMenu()
{
    UIMenu *menu = new UIMenu("");
    menu->addCommand("ui.dock.modeDocked");
    menu->addCommand("ui.dock.modeFloat");
    menu->addCommand("ui.dock.modeWindow");
    return menu;
}

UIMenu *UIDockCommands::dockMenu(const char *label, UIMenu *panels)
{
    static const char *const ITEMS[] = { "ui.dock.lastPanel",
                                         "ui.dock.next", "ui.dock.previous",
                                         "ui.dock.toDocuments", NULL, "ui.dock.hide",
                                         "ui.dock.hideAll", "ui.dock.maximize",
                                         "ui.dock.menu" };
    static const char *const LAYOUTS[] = { "ui.dock.storeDefault", "ui.dock.restoreDefault",
                                           NULL, "ui.dock.saveLayout", "ui.dock.layouts" };
    UIMenu *menu = new UIMenu(label);
    size_t i;
    menu->addSubmenu(panels);
    menu->addSeparator();
    for (i = 0; i < CORE_ARRAY_COUNT(ITEMS); i++) {
        if (ITEMS[i]) {
            menu->addCommand(ITEMS[i]);
        } else {
            menu->addSeparator();
        }
    }
    menu->addSubmenu(submenu("La&youts", LAYOUTS, CORE_ARRAY_COUNT(LAYOUTS)));
    return menu;
}

const UIDockCommands::Def *UIDockCommands::find(UICommandId id) const
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(DEFS); i++) {
        if (id == UICommandId(DEFS[i].id)) {
            return &DEFS[i];
        }
    }
    return NULL;
}

UIDockPanel *UIDockCommands::panelOf(UICommandId id) const
{
    size_t n = sizeof PANEL_PREFIX - 1;
    if (id.empty() || strncmp(id.text(), PANEL_PREFIX, n) != 0) {
        return NULL;
    }
    return _area->findPanel(id.text() + n);
}

bool UIDockCommands::commandEnabled(UICommandId id)
{
    const Def *d = find(id);
    if (d) {
        return !d->enabled || (this->*d->enabled)(d->arg);
    }
    return panelOf(id) != NULL;
}

bool UIDockCommands::commandChecked(UICommandId id)
{
    const Def *d = find(id);
    UIDockPanel *p;
    if (d) {
        return d->checked && (this->*d->checked)(d->arg);
    }
    p = panelOf(id);
    return p && !p->hidden();   /* panels show checked while shown */
}

void UIDockCommands::commandExecute(UICommandId id)
{
    const Def *d = find(id);
    UIDockPanel *p;
    if (d) {
        (this->*d->run)(d->arg);
        return;
    }
    p = panelOf(id);
    if (p) {
        _area->togglePanel(p);
    }
}

/* ---- Conditions -------------------------------------------------------- */

bool UIDockCommands::hasActive(int arg)
{
    CORE_UNUSED(arg);
    return _area->activePanel() != NULL;
}

bool UIDockCommands::canWindow(int arg)
{
    CORE_UNUSED(arg);
    return _area->windowHost() && _area->activePanel() != NULL;
}

bool UIDockCommands::hasPanels(int arg)
{
    CORE_UNUSED(arg);
    return _area->panelCount() > 0;
}

bool UIDockCommands::isMode(int mode)
{
    UIDockPanel *p = _area->activePanel();
    return p && p->mode() == (UIDockMode)mode;
}

bool UIDockCommands::allHidden(int arg)
{
    CORE_UNUSED(arg);
    return _area->allHidden();
}

bool UIDockCommands::isMaximized(int arg)
{
    CORE_UNUSED(arg);
    return _area->maximized() != NULL;
}

bool UIDockCommands::hasNamed(int arg)
{
    CORE_UNUSED(arg);
    return _area->namedLayoutCount() > 0;
}

/* ---- Actions ----------------------------------------------------------- */

void UIDockCommands::hide(int arg)
{
    CORE_UNUSED(arg);
    _area->hidePanel(_area->activePanel());
}

void UIDockCommands::hideAll(int arg)
{
    CORE_UNUSED(arg);
    _area->toggleHideAll();
}

void UIDockCommands::maximize(int arg)
{
    CORE_UNUSED(arg);
    _area->toggleMaximized(_area->activeNode());
}

void UIDockCommands::toDocuments(int arg)
{
    CORE_UNUSED(arg);
    _area->focusDocuments();
}

void UIDockCommands::lastPanel(int arg)
{
    UIDockPanel *p = _area->lastPanel() ? _area->lastPanel() : _area->panel(0);
    CORE_UNUSED(arg);
    _area->activatePanel(p);
}

void UIDockCommands::next(int dir)
{
    _area->focusNext(dir > 0);
}

void UIDockCommands::menu(int arg)
{
    UIDockPanel *p = _area->activePanel();
    UIDockGroup *g = p->group();
    CORE_UNUSED(arg);
    _area->openPanelMenu(g, g->menuPoint());
}

void UIDockCommands::setMode(int mode)
{
    _area->setMode(_area->activePanel(), (UIDockMode)mode);
}

void UIDockCommands::stretch(int side)
{
    _area->stretch(_area->activePanel(), (UIDockSide)side);
}

void UIDockCommands::storeDefault(int arg)
{
    CORE_UNUSED(arg);
    _area->storeDefaultLayout();
}

void UIDockCommands::restoreDefault(int arg)
{
    CORE_UNUSED(arg);
    _area->restoreDefaultLayout();
}

void UIDockCommands::saveLayout(int arg)
{
    UIDockNameDialog dialog;
    CORE_UNUSED(arg);
    if (dialog.exec(_area) == UI_COMMAND_OK && !dialog.name().empty()) {
        _area->saveNamedLayout(dialog.name().cStr());
    }
}

void UIDockCommands::layouts(int arg)
{
    UIDockLayoutsDialog dialog(_area);
    CORE_UNUSED(arg);
    dialog.exec(_area);
}
