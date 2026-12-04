#include "ide/debug/IDEValueCommands.h"

#include "ide/debug/IDEValuePanel.h"
#include "ui/UIClipboard.h"
#include "ui/UIScreen.h"
#include "ui/widgets/UIInputDialog.h"
#include "ui/widgets/UIPopupMenu.h"

#include <stdio.h>
#include <stdlib.h>

/* Every command: id, label, action (NULL: View as `format`) and when it can run. */
struct IDEValueCommands::Command {
    const char    *id;
    const char    *label;
    IDEValueFormat format;
    void (IDEValueCommands::*run)();
    bool (IDEValueCommands::*enabled)() const;
};

#define VIEW_AS(name, label, format) \
    { "run.viewAs." name, label, format, NULL, &IDEValueCommands::canFormat }

const IDEValueCommands::Command IDEValueCommands::COMMANDS[] = {
    VIEW_AS("default", "&Default", IDE_FORMAT_DEFAULT),
    VIEW_AS("signed", "&Signed decimal", IDE_FORMAT_SIGNED),
    VIEW_AS("unsigned", "&Unsigned decimal", IDE_FORMAT_UNSIGNED),
    VIEW_AS("hex", "&Hexadecimal", IDE_FORMAT_HEX),
    VIEW_AS("binary", "&Binary", IDE_FORMAT_BINARY),
    VIEW_AS("char", "&Character", IDE_FORMAT_CHAR),
    VIEW_AS("bcd", "BC&D", IDE_FORMAT_BCD),
    { "run.viewAsArray", "View as &Array...", IDE_FORMAT_DEFAULT,
      &IDEValueCommands::runViewAsArray, &IDEValueCommands::isPointer },
    { "run.showInMemory", "Show in &Memory View", IDE_FORMAT_DEFAULT,
      &IDEValueCommands::runShowInMemory, &IDEValueCommands::inMemory },
    { "run.followInMemory", "&Follow in Memory", IDE_FORMAT_DEFAULT,
      &IDEValueCommands::runFollowInMemory, &IDEValueCommands::isAddress },
    { "run.followInDisassembly", "Follow in D&isassembly", IDE_FORMAT_DEFAULT,
      &IDEValueCommands::runFollowInDisassembly, &IDEValueCommands::isAddress },
    { "run.jumpToSource", "&Jump to Source", IDE_FORMAT_DEFAULT,
      &IDEValueCommands::runJumpToSource, &IDEValueCommands::hasSource },
    { "run.copyValue", "&Copy Value", IDE_FORMAT_DEFAULT, &IDEValueCommands::runCopyValue,
      &IDEValueCommands::hasValue },
    { "run.copyName", "Copy &Name", IDE_FORMAT_DEFAULT, &IDEValueCommands::runCopyName,
      &IDEValueCommands::hasValue },
    { "run.copyAddress", "Copy Addre&ss", IDE_FORMAT_DEFAULT, &IDEValueCommands::runCopyAddress,
      &IDEValueCommands::inMemory },
    { "run.expandAll", "E&xpand All", IDE_FORMAT_DEFAULT, &IDEValueCommands::runExpandAll,
      &IDEValueCommands::inPanel },
    { "run.collapseAll", "C&ollapse All", IDE_FORMAT_DEFAULT,
      &IDEValueCommands::runCollapseAll, &IDEValueCommands::inPanel },
};

/* The places an item of the menu is in (bit IDEValueMenuPlace). */
enum {
    PANEL = 1 << IDE_VALUE_IN_PANEL,
    WATCHES = 1 << IDE_VALUE_IN_WATCHES,
    TOOLTIP = 1 << IDE_VALUE_IN_TOOLTIP,
    REGISTERS = 1 << IDE_VALUE_IN_REGISTERS,
    VALUES = PANEL | WATCHES | TOOLTIP,
    PANELS = PANEL | WATCHES,
    EVERYWHERE = VALUES | REGISTERS
};

/* The context menu: commands (NULL: a separator; "": the View as submenu) and where. */
static const struct {
    const char *command;
    unsigned    places;
} MENU[] = {
    { "run.newWatch", WATCHES }, { "run.editWatch", WATCHES }, { "run.removeWatch", WATCHES },
    { NULL, WATCHES },
    { "run.setValue", EVERYWHERE }, { "run.addToWatches", EVERYWHERE },
    { "run.breakOnChange", VALUES }, { NULL, EVERYWHERE },
    { "", EVERYWHERE }, { "run.viewAsArray", VALUES }, { NULL, EVERYWHERE },
    { "run.showInMemory", VALUES }, { "run.followInMemory", EVERYWHERE },
    { "run.followInDisassembly", EVERYWHERE }, { "run.jumpToSource", EVERYWHERE },
    { NULL, EVERYWHERE },
    { "run.copyValue", EVERYWHERE }, { "run.copyName", EVERYWHERE },
    { "run.copyAddress", VALUES }, { NULL, PANELS },
    { "run.expandAll", PANELS }, { "run.collapseAll", PANELS },
};

static const char *const VIEW_AS_ITEMS[] = {
    "run.viewAs.default", "run.viewAs.signed", "run.viewAs.unsigned", "run.viewAs.hex",
    "run.viewAs.binary", "run.viewAs.char", "run.viewAs.bcd",
};

/* A value's context menu: the value it was opened for is the commands' until it goes (after
 * the command chosen ran: the menu session ends later). */
class IDEValueCommands::Menu : public UIMenu {
public:
    explicit Menu(IDEValueCommands *owner) : UIMenu(""), _owner(owner) {}
    virtual ~Menu() { _owner->menuEnded(); }

private:
    IDEValueCommands *_owner;
};

IDEValueCommands::IDEValueCommands(UICommandTable &commands, const IDEDebugSession *session,
                                   Host *host, UIWidget *dialogsOver)
    : _session(session), _host(host), _dialogsOver(dialogsOver), _menuOpen(false),
      _menuPanel(NULL)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label, UIShortcut(), this);
    }
}

const IDEValueCommands::Command *IDEValueCommands::find(UICommandId id)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDEValueCommands::current(IDEValueRef *out, IDEValuePanel **panel) const
{
    IDEValuePanel *none = NULL;
    if (panel == NULL) {
        panel = &none;
    }
    if (_menuOpen) {
        *out = _menuValue;
        *panel = _menuPanel;
        return true;
    }
    return _session->state() == IDE_DEBUG_STOPPED && _host->focusedValue(out, panel);
}

bool IDEValueCommands::openValueMenu(UIWidget *owner, int x, int y, IDEValueMenuPlace place,
                                     const IDEValueRef &value, IDEValuePanel *panel)
{
    Menu   *menu = new Menu(this);
    UIMenu *viewAs = NULL;
    bool    separator = false;
    for (size_t i = 0; i < CORE_ARRAY_COUNT(MENU); i++) {
        if ((MENU[i].places & (1u << place)) == 0) {
            continue;
        }
        if (MENU[i].command == NULL) {   /* once, between items */
            separator = menu->count() > 0;
            continue;
        }
        if (separator) {
            menu->addSeparator();
            separator = false;
        }
        if (MENU[i].command[0] != '\0') {
            menu->addCommand(MENU[i].command);
            continue;
        }
        viewAs = new UIMenu("&View as");
        for (size_t k = 0; k < CORE_ARRAY_COUNT(VIEW_AS_ITEMS); k++) {
            viewAs->addCommand(VIEW_AS_ITEMS[k]);
        }
        menu->addSubmenu(viewAs);
    }
    _menuValue = value;
    _menuPanel = place == IDE_VALUE_IN_TOOLTIP ? NULL : panel;   /* a tooltip goes */
    _menuOpen = true;
    if (!UIPopupMenu::show(owner, menu, UIPoint(x, y))) {   /* deleted: menuEnded() */
        return false;
    }
    return true;
}

/* ---- Conditions ------------------------------------------------------------------ */

bool IDEValueCommands::canFormat() const
{
    IDEValueRef v;
    return current(&v) && v.formats && v.view != NULL && !v.expression.empty();
}

bool IDEValueCommands::isFormat(IDEValueFormat format) const
{
    IDEValueRef v;
    return current(&v) && v.view != NULL && v.view->of(v.expression.cStr()) == format;
}

bool IDEValueCommands::inMemory() const
{
    IDEValueRef v;
    return current(&v) && v.inMemory;
}

bool IDEValueCommands::isAddress() const
{
    IDEValueRef v;
    return current(&v) && v.isAddress;
}

bool IDEValueCommands::isPointer() const
{
    IDEValueRef v;
    return current(&v) && v.pointer && v.view != NULL && !v.expression.empty();
}

bool IDEValueCommands::hasSource() const
{
    IDEValueRef v;
    return current(&v) && v.isAddress && _host->hasSourceAt(v.target);
}

bool IDEValueCommands::inPanel() const
{
    IDEValueRef    v;
    IDEValuePanel *panel = NULL;
    return current(&v, &panel) && panel != NULL;
}

bool IDEValueCommands::hasValue() const
{
    IDEValueRef v;
    return current(&v);
}

bool IDEValueCommands::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c != NULL && (this->*c->enabled)();
}

bool IDEValueCommands::commandChecked(UICommandId id)
{
    const Command *c = find(id);
    if (c != NULL && c->run == NULL) {
        return canFormat() && isFormat(c->format);
    }
    return false;
}

void IDEValueCommands::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    if (c == NULL || !(this->*c->enabled)()) {
        return;
    }
    if (c->run == NULL) {
        runViewAs(c->format);
    } else {
        (this->*c->run)();
    }
}

/* ---- Actions --------------------------------------------------------------------- */

void IDEValueCommands::runViewAs(IDEValueFormat format)
{
    IDEValueRef v;
    current(&v);
    v.view->set(v.expression.cStr(), format);
    _host->formatsChanged();
}

/* A count of elements, 1 to MAX_ARRAY; empty or 0: none (the pointer shown as before). */
class IDEArrayCountDialog : public UIInputDialog {
public:
    IDEArrayCountDialog(const char *label, const char *now)
        : UIInputDialog("View as Array", label, now, 8, 8), _count(0)
    {
    }
    unsigned count() const { return _count; }

protected:
    virtual bool accept(const char *text)
    {
        char         *end;
        unsigned long n = text[0] != '\0' ? strtoul(text, &end, 10) : 0;
        if (text[0] != '\0' && (*end != '\0' || n > IDEValueFormats::MAX_ARRAY)) {
            return false;
        }
        _count = (unsigned)n;
        return true;
    }

private:
    unsigned _count;
};

void IDEValueCommands::runViewAsArray()
{
    IDEValueRef v;
    char        label[300], now[16];
    current(&v);
    unsigned count = v.view->arrayOf(v.expression.cStr());
    snprintf(label, sizeof(label), "&Elements %s points at (1 to %d; none: 0):",
             v.expression.cStr(), (int)IDEValueFormats::MAX_ARRAY);
    snprintf(now, sizeof(now), "%u", count > 0 ? count : 10u);
    IDEArrayCountDialog ask(label, now);
    if (ask.exec(_dialogsOver) != UI_COMMAND_OK) {
        return;
    }
    v.view->setArray(v.expression.cStr(), ask.count());
    _host->formatsChanged();
}

void IDEValueCommands::runShowInMemory()
{
    IDEValueRef v;
    current(&v);
    _host->leaving();
    _host->showInMemory(v.at);
}

void IDEValueCommands::runFollowInMemory()
{
    IDEValueRef v;
    current(&v);
    _host->leaving();
    _host->showInMemory(v.target);
}

void IDEValueCommands::runFollowInDisassembly()
{
    IDEValueRef v;
    current(&v);
    _host->leaving();
    _host->showInDisassembly(v.target);
}

void IDEValueCommands::runJumpToSource()
{
    IDEValueRef v;
    current(&v);
    _host->leaving();
    _host->goToSourceAt(v.target);
}

void IDEValueCommands::copy(const UIString &text)
{
    UIScreen *screen = _dialogsOver->screen();
    if (screen != NULL && screen->clipboard() != NULL) {
        screen->clipboard()->setText(text.cStr(), text.length());
    }
}

void IDEValueCommands::runCopyValue()
{
    IDEValueRef v;
    current(&v);
    copy(v.value);
}

void IDEValueCommands::runCopyName()
{
    IDEValueRef v;
    current(&v);
    copy(v.expression.empty() ? v.name : v.expression);
}

void IDEValueCommands::runCopyAddress()
{
    IDEValueRef v;
    UIString    text;
    current(&v);
    ideFormatAddress(_session->description(), v.at, &text);
    copy(text);
}

void IDEValueCommands::runExpandAll()
{
    IDEValueRef    v;
    IDEValuePanel *panel = NULL;
    current(&v, &panel);
    panel->expandAll(panel->currentRow());
}

void IDEValueCommands::runCollapseAll()
{
    IDEValueRef    v;
    IDEValuePanel *panel = NULL;
    current(&v, &panel);
    panel->collapseAll();
}

/* ---- Kept ------------------------------------------------------------------------ */

/* The views' names in the project's state, by IDEValueView. */
static const char *const VIEW_NAMES[IDE_VIEW_COUNT] = {
    "variables", "watches", "evaluate", "tooltip", "registers",
};

void IDEValueCommands::readFormats(const CoreJsonValue *v)
{
    for (int i = 0; i < IDE_VIEW_COUNT; i++) {
        _formats[i].read(v != NULL ? core_json_object_get(v, VIEW_NAMES[i]) : NULL);
    }
}

void IDEValueCommands::writeFormats(CoreJsonWriter *w) const
{
    core_json_write_begin_object(w);
    for (int i = 0; i < IDE_VIEW_COUNT; i++) {
        core_json_write_key(w, core_str_from_cstr(VIEW_NAMES[i]));
        _formats[i].write(w);
    }
    core_json_write_end_object(w);
}
