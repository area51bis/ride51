/*
 * ide/debug/IDEValueCommands.h - The commands on a value and its context
 * menu (08 §5): of a row of Variables, Watches or Evaluate's result, of
 * the editor's value tooltip, of a register of the CPU panel.
 *
 *   View as ▸ Default, Signed decimal, Unsigned decimal, Hexadecimal,
 *             Binary, Character, BCD          (run.viewAs.*, CLion's)
 *   View as Array...    a pointer, as that many elements (CLion's)
 *   Show in Memory View where its bytes are (CLion's)
 *   Follow in Memory    the address it holds, in Memory (x64dbg's)
 *   Follow in Disassembly  ... in Disassembly
 *   Jump to Source      the source line of the address it holds
 *   Copy Value, Copy Name, Copy Address       (Visual Studio's)
 *   Expand All, Collapse All                  (a panel's rows)
 *
 * The menu also holds the debugger's commands on a value (Set value, Add
 * to Watches, Break when value changes; Watches' New, Edit and Remove
 * watch). Every command acts on the value whose menu is open, or else on
 * the one with the focus (the Host's: a row of Variables or Watches, a
 * register): the menu's value is kept from when it opens until it is gone
 * (after the command chosen ran), so it also serves a tooltip that closes
 * when the menu opens.
 * A value is an address when it is a pointer, a word or more (an integer,
 * an enum, a number an expression made) or a register of 16 bits or more,
 * that fits the offsets of the space where the program stopped; a byte or
 * a bool is none.
 * View as and View as Array change the formats of the view where the value
 * shows (IDEValueRef::view): each view has its own.
 * Ownership: owns the views' formats; borrows the session and the host.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_VALUE_COMMANDS_H
#define IDE_DEBUG_VALUE_COMMANDS_H

#include "ide/debug/IDEDebugPanels.h"
#include "ide/debug/IDEValueFormats.h"
#include "ui/UICommandTable.h"

class IDEValuePanel;

class IDEValueCommands : public UICommandHandler, public IDEValueMenus {
public:
    /* What the commands need of the debugger. */
    class Host {
    public:
        virtual ~Host() {}
        /* The value with the focus and its panel (NULL: a register); false: none. */
        virtual bool focusedValue(IDEValueRef *out, IDEValuePanel **panel) const = 0;
        virtual void showInMemory(const RdpAddress &at) = 0;
        virtual void showInDisassembly(const RdpAddress &at) = 0;
        /* Whether `at` has a source line; goes there (the editor focused). */
        virtual bool hasSourceAt(const RdpAddress &at) const = 0;
        virtual void goToSourceAt(const RdpAddress &at) = 0;
        /* The formats changed: every value shows again, and they are kept. */
        virtual void formatsChanged() = 0;
        /* A command goes to another place: Evaluate, if open, closes first. */
        virtual void leaving() = 0;
    };

    IDEValueCommands(UICommandTable &commands, const IDEDebugSession *session, Host *host,
                     UIWidget *dialogsOver);

    IDEValueFormats *formats(IDEValueView view) { return &_formats[view]; }
    /* The value the commands act on (the menu's, or the one with the focus) and its panel. */
    bool current(IDEValueRef *out, IDEValuePanel **panel = NULL) const;

    /* The project's: {"variables": IDEValueFormats, "watches": ...} (v NULL: none). */
    void readFormats(const CoreJsonValue *v);
    void writeFormats(CoreJsonWriter *w) const;

    /* IDEValueMenus */
    virtual bool openValueMenu(UIWidget *owner, int x, int y, IDEValueMenuPlace place,
                               const IDEValueRef &value, IDEValuePanel *panel);

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    virtual bool commandChecked(UICommandId id);
    virtual void commandExecute(UICommandId id);

private:
    struct Command;
    class Menu;
    static const Command COMMANDS[];

    const IDEDebugSession *_session;
    Host                  *_host;
    UIWidget              *_dialogsOver;
    IDEValueFormats        _formats[IDE_VIEW_COUNT];
    bool                   _menuOpen;    /* _menuValue is the open menu's */
    IDEValueRef            _menuValue;
    IDEValuePanel         *_menuPanel;

    static const Command *find(UICommandId id);
    void menuEnded() { _menuOpen = false, _menuPanel = NULL; }

    bool canFormat() const;
    bool isFormat(IDEValueFormat format) const;
    void setFormat(IDEValueFormat format);
    bool inMemory() const;
    bool isAddress() const;
    bool isPointer() const;
    bool hasSource() const;
    bool inPanel() const;
    bool hasValue() const;

    void runViewAs(IDEValueFormat format);
    void runViewAsArray();
    void runShowInMemory();
    void runFollowInMemory();
    void runFollowInDisassembly();
    void runJumpToSource();
    void runCopyValue();
    void runCopyName();
    void runCopyAddress();
    void runExpandAll();
    void runCollapseAll();
    void copy(const UIString &text);

    IDEValueCommands(const IDEValueCommands &);
    IDEValueCommands &operator=(const IDEValueCommands &);
};

#endif /* IDE_DEBUG_VALUE_COMMANDS_H */
