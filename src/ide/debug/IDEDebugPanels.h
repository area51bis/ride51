/*
 * ide/debug/IDEDebugPanels.h - The debugger's panels (08 §1): CPU,
 * Disassembly, Memory and Run (Variables: IDEVariablesPanel.h).
 *
 * They know no platform: what they show comes from the debug protocol's
 * description of the target (registers and their widths, flags, address
 * spaces and how wide their segments and offsets are) and from the
 * program's symbols. Each is text in a read-only code editor, each line
 * in a role of the theme: the line where the program stopped
 * (DEBUG_EXEC_*), lines with a breakpoint (DEBUG_BREAK_*), values that
 * changed with the last stop (DEBUG_CHANGED).
 *
 *   CPU          (IDECpuPanel.h) the registers, flags and pointers
 *   Disassembly  from the symbol before where the program stopped (or from
 *                there), with the symbols' names as labels and as
 *                "name+offset" comments; Ctrl+F8 there toggles a
 *                breakpoint (the debugger's command)
 *   Memory       16 lines of 16 bytes and their characters from the
 *                address typed above (segment:offset in hex, an offset in
 *                the segment where the program stopped, or a symbol)
 *   Run          what happens: started, stopped where and why, ended
 *                with which exit code, and the emulator's messages
 *
 * Limits: the Disassembly shows a fixed window of instructions (it
 * follows where the program stops, not scrolling past it); no source
 * lines yet (map files have none).
 * Ownership: each panel owns its widgets. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_DEBUG_PANELS_H
#define IDE_DEBUG_DEBUG_PANELS_H

#include "ide/debug/IDEDebugSession.h"
#include "ide/debug/IDEValueFormats.h"
#include "ui/UITheme.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UICodeEditor.h"
#include "ui/widgets/UIInlineEdit.h"
#include "ui/widgets/UITextInput.h"

class IDEDebugView;

/* Who gives a view's context menu at its cursor, before the editor's (the CPU panel's on a
 * register). */
class IDEDebugViewMenu {
public:
    virtual ~IDEDebugViewMenu() {}
    /* The menu over `view` at (x, y), the cursor already there; false: the editor's. */
    virtual bool viewMenu(IDEDebugView *view, int x, int y) = 0;
};

/* Text a line at a time, each line in a role. */
class IDEDebugView : public UICodeEditor {
public:
    IDEDebugView();
    virtual ~IDEDebugView();

    /* Starts new content; add() its lines; end() shows them (the cursor
     * stays on its line where it can). */
    void begin();
    void add(const char *text, UIRole fg = UI_ROLE_EDITOR_FG, UIRole bg = UI_ROLE_EDITOR_BG);
    /* Columns [from, to) of the line added last in `role`. */
    void color(int from, int to, UIRole role);
    void end();

    int         count() const { return (int)_roles.count; }
    UIString    lineText(int line) const;   /* without its line break */
    /* The text role of column `column` of line `line`: its span's, or the line's. */
    UIRole      roleAt(int line, int column) const;
    /* Lines that are items chosen, not text read (the CPU's registers, the breakpoints): the
     * arrow pointer over them. Default: text (an I-beam). */
    void        setItems(bool items) { _items = items; }
    /* Who gives its context menu first (not owned; NULL: the editor's). */
    void        setMenu(IDEDebugViewMenu *menu) { _menu = menu; }
    /* Edits the text of line `line` from byte `column` in place (UIInlineEdit: a register's
     * value), holding `text`; false when it is not shown. New content, a press and the wheel
     * leave it. */
    bool        editAt(int line, int column, const char *text, UIInlineEdit::Listener *listener);
    /* The input while editing; NULL otherwise. */
    UITextInput *inlineInput() const { return _edit.input(); }

    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual PlatCursor cursorAt(int x, int y) const;
    virtual bool onContextMenu(int x, int y, bool keyboard);

protected:
    virtual void lineStyle(int line, UITextLineView &v, bool *showSelection) const;
    virtual void lineColors(int line, int columns, CoreArray *out);

private:
    struct Line;
    struct Span;
    CoreArray  _roles;   /* Line */
    CoreArray  _spans;   /* Span, in line order */
    CoreStrBuf _text;
    CoreArray  _starts;  /* size_t: where each line starts in _text */
    bool       _items;
    IDEDebugViewMenu *_menu;
    UIInlineEdit      _edit;
};

/* A key of a panel's command: it runs while the panel has the focus, when the command can. */
struct IDEPanelKey {
    PlatKey     key;
    uint32_t    modifiers;
    const char *command;
};

/* A panel's own commands: their keys while it has the focus (the first of a key that can run
 * takes it), and its context menu (each once, in the order of the keys). */
class IDEPanelCommands {
public:
    IDEPanelCommands() : _table(NULL), _keys(NULL), _count(0), _activate(NULL), _activateCount(0) {}
    void set(UICommandTable *table, const IDEPanelKey *keys, int count)
    {
        _table = table, _keys = keys, _count = count;
    }
    /* Runs the command of key `e`, if one can; false when no command is the key's. */
    bool key(const UIKeyEvent &e) const;
    /* The context menu over `widget`; false without commands. */
    bool contextMenu(UIWidget *widget, int x, int y) const;
    /* What a row's activation (Enter, a double click) runs where the panel has nothing of its
     * own to do (a value without parts): the first of `commands` enabled (none: NULL). */
    void setActivate(const char *const *commands, int count)
    {
        _activate = commands, _activateCount = count;
    }
    /* Runs it, if one can; false otherwise. */
    bool activate() const;
    UICommandTable *table() const { return _table; }

private:
    UICommandTable    *_table;
    const IDEPanelKey *_keys;
    int                _count;
    const char *const *_activate;
    int                _activateCount;
};

class IDEValuePanel;

/* Where a value's context menu opens: a value panel's row (Variables, Evaluate's result),
 * a watch's, the editor's tooltip's, a register's (the CPU panel). */
enum IDEValueMenuPlace {
    IDE_VALUE_IN_PANEL,
    IDE_VALUE_IN_WATCHES,
    IDE_VALUE_IN_TOOLTIP,
    IDE_VALUE_IN_REGISTERS
};

/* Who opens a value's context menu: the debugger's value commands act on it. */
class IDEValueMenus {
public:
    virtual ~IDEValueMenus() {}
    /* The menu over `owner` at (x, y) for `value`, of `panel` (NULL: a register's); false when
     * it opens none. */
    virtual bool openValueMenu(UIWidget *owner, int x, int y, IDEValueMenuPlace place,
                               const IDEValueRef &value, IDEValuePanel *panel) = 0;
};

/* "1234:0010" or "0010": as the address's space writes it. */
void ideFormatAddress(const RdpDescription *d, const RdpAddress &a, UIString *out);
/* A register's value in hex, as many digits as `bits` needs. */
void ideFormatHex(const RdpValue &v, unsigned bits, char *out);
/* The low `width` bits set (all of them from 64). */
uint64_t ideWidthMask(unsigned width);
/* Bits [bit, bit + width) of register `reg` of `values` (a register's field: IXH of IX). */
uint64_t ideRegisterBits(const RdpValue *values, unsigned reg, unsigned bit, unsigned width);
/* Which register and bits [bit, bit + width) the register or field `name` (any case) of the
 * description is; false when it has none of that name. */
bool ideRegisterSlot(const RdpDescription *d, const char *name, unsigned *reg, unsigned *bit,
                     unsigned *width);
/* `value` as an address where the program stopped (its space and segment: an offset there);
 * false when it does not fit the space's offsets. */
bool ideAddressFromNumber(const IDEDebugSession &session, uint64_t value, RdpAddress *out);
/* The description's space named `name` ("linear"), or -1. */
int ideSpaceNamed(const RdpDescription *d, const char *name);
/* A hex number of all of `text`'s `n` bytes (optionally ending in 'h'). */
bool ideParseHex(const char *text, size_t n, uint64_t *out);
/* The view (RdpView) the registers `values` (`count`) are in: the first whose flag has its
 * value, or that is always. */
int ideDefaultView(const RdpDescription *d, const RdpValue *values, unsigned count);
/* What a panel shows while nothing can be read. */
const char *ideDebugStateText(const IDEDebugSession &session);

class IDEDisassemblyPanel : public UIDockPanel {
public:
    enum { INSTRUCTIONS = 48 };

    IDEDisassemblyPanel();
    virtual ~IDEDisassemblyPanel();
    IDEDebugView *view() const { return _view; }
    /* Shows the code where the session stopped (or from where showAt() asked, until it stops
     * again); `breakpoints` are marked. */
    void update(IDEDebugSession &session, const RdpBreakpoint *breakpoints, unsigned count);
    /* Shows the code from `at`, its line chosen, until the program stops again (Follow in
     * Disassembly). */
    void showAt(IDEDebugSession &session, const RdpAddress &at,
                const RdpBreakpoint *breakpoints, unsigned count);
    /* The address of the instruction on the cursor's line; false if none. */
    bool addressAtCursor(RdpAddress *out) const;

private:
    IDEDebugView *_view;
    CoreArray     _addresses;   /* RdpAddress per line; space 0xFF: a label */
    RdpAddress    _start;       /* the first instruction shown */
    bool          _shown;
    unsigned      _followedStop;   /* showAt()'s stop: its window kept while it lasts; 0 */
};

class IDEMemoryPanel : public UIDockPanel {
public:
    enum { LINES = 16, BYTES = 16 };

    IDEMemoryPanel();
    UITextInput  *address() const { return _address; }
    IDEDebugView *view() const { return _view; }
    void update(IDEDebugSession &session);

    virtual bool onNotify(const UINotification &n);

private:
    UITextInput     *_address;
    IDEDebugView    *_view;
    IDEDebugSession *_session;   /* the last updated */

    bool parse(IDEDebugSession &session, RdpAddress *out) const;
};

class IDERunPanel : public UIDockPanel {
public:
    enum { MAX_LINES = 10000 };   /* the last ones kept (tracepoints say many) */

    IDERunPanel();
    virtual ~IDERunPanel();
    IDEDebugView *view() const { return _view; }
    void clear();
    void say(const char *text, UIRole role = UI_ROLE_EDITOR_FG);
    /* Many lines at once (shown once). */
    void say(const UIStringList &lines, UIRole role = UI_ROLE_EDITOR_FG);

    virtual bool onNotify(const UINotification &n);

private:
    IDEDebugView *_view;
    UIStringList  _lines;
    CoreArray     _lineRoles;   /* UIRole */

    void add(const char *text, UIRole role);
    void show();
};

#endif /* IDE_DEBUG_DEBUG_PANELS_H */
