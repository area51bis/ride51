/*
 * ide/debug/IDECpuPanel.h - The debugger's CPU panel (08 §1): the
 * registers, the flags and what the pointer registers point at, as a
 * modern debugger shows them, in the theme's look.
 *
 * It knows no platform; everything comes from the target's description
 * (D-050):
 * - a header with the CPU and the view (real mode's AX..., the 386's
 *   EAX...); the target says which view fits now, Enter on it (or V)
 *   shows the next;
 * - the registers of the view grouped by kind (general, stack, pointer,
 *   segments, flags, control), with their parts on the same row (AX with
 *   AH and AL); what changed since the stop before in the changed color,
 *   with the value it had ("was 0000");
 * - the flags one by one, set ones bright, clear ones dim (changed ones
 *   in the changed color);
 * - floating-point registers (the 387's ST0-ST7, ST(i) from the top of its
 *   stack) one a row, as numbers ("empty" for those its tag word, FTW with
 *   TOP in FSW, says are);
 * - each pointer the target names (CS:IP, SS:SP, DS:SI...): its address
 *   and symbol, and for code the source line and the instruction, for a
 *   stack its first words (with the symbols of return addresses), for
 *   data its first bytes and characters.
 * A register's value shows as View as says (IDEValueFormats, by its
 * expression: "$hl"; hexadecimal by default); its context menu is the
 * debugger's value menu (IDEValueMenus): a register or a part, or a
 * pointer (CS:IP), is a value (valueAtCursor).
 * Enter or a double click on a register or a part edits its value in its
 * place (editAtCursor, UIInlineEdit; Visual Studio's Registers window):
 * a number or an expression the debugger evaluates (the listener: 2Ah,
 * 101010b, $sp - 2), that fits; a floating-point one a number read exactly
 * into its format (1.5, -2e10, inf, nan). On a flag, toggles it (a wider
 * one is edited); on a pointer, shows it in the Memory panel (through the
 * listener).
 *
 * Ownership: owns its view. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_CPU_PANEL_H
#define IDE_DEBUG_CPU_PANEL_H

#include "ide/debug/IDEDebugPanels.h"

/* A register or a part of one, as the CPU panel's view shows it. */
struct IDECpuPanelShown {
    const char *name;
    unsigned    reg, bit, width;
};

class IDECpuPanel : public UIDockPanel, private IDEDebugViewMenu, private UIInlineEdit::Listener {
public:
    enum { MAX_REGISTERS = 64, STACK_WORDS = 4, DATA_BYTES = 8 };

    /* What the panel's actions need from the debugger. */
    class Listener {
    public:
        virtual ~Listener() {}
        /* A register was written: everything that depends on it shows again. */
        virtual void registersWritten() = 0;
        virtual void showInMemory(const RdpAddress &at) = 0;
        /* The whole number `text` gives (the debugger's expressions); false (with why). */
        virtual bool number(const char *text, int64_t *out, UIString *why) = 0;
    };

    IDECpuPanel();
    virtual ~IDECpuPanel();

    IDEDebugView *view() const { return _view; }
    void          setListener(Listener *listener) { _listener = listener; }

    /* Shows the session's registers (when stopped) or its state. */
    void update(IDEDebugSession &session);

    /* The view shown: an index in the description's views (0 without). */
    int  viewIndex() const { return _shownView; }
    void nextView();

    /* What Enter does on the cursor's place; false if nothing is there. */
    bool actOnCursor();
    /* Edits the value at the cursor in its place (Set value): a register's, a part's, a wider
     * flag's; false where there is none. */
    bool editAtCursor();
    /* The register, part or pointer at the cursor as a value; false: none there. */
    bool valueAtCursor(IDEValueRef *out) const;
    /* The expression of register `name` ("$hl"). */
    static void registerExpression(const char *name, UIString *out);
    /* How the registers show (not owned; NULL: in hex); who opens their menu (not owned). */
    void setFormats(IDEValueFormats *formats) { _formats = formats; }
    void setMenus(IDEValueMenus *menus) { _menus = menus; }

    virtual bool onNotify(const UINotification &n);

private:
    enum ItemKind { ITEM_VIEW, ITEM_FIELD, ITEM_FLAG, ITEM_POINTER, ITEM_FLOAT };

    typedef IDECpuPanelShown Shown;

    struct Item {
        int      line, from, to;
        ItemKind kind;
        int      index;   /* in _shown, the flags or the pointers */
    };

    class Row;

    IDEDebugView    *_view;
    Listener        *_listener;
    IDEValueFormats       *_formats;
    IDEValueMenus         *_menus;
    IDEDebugSession *_session;     /* the last updated */
    RdpValue         _now[MAX_REGISTERS], _before[MAX_REGISTERS];
    unsigned         _count, _beforeCount;
    unsigned         _stopSeen;
    int              _chosenView;  /* -1: the one the target says fits */
    int              _shownView;
    CoreArray        _shown;       /* Shown, of the view shown */
    CoreArray        _items;       /* Item */
    CoreArray        _later;       /* Row *: rows to show after the registers */
    ItemKind         _editKind;    /* what editAtCursor edits */
    int              _editIndex;

    void     render();
    void     collect(const RdpDescription *d);
    int      defaultView(const RdpDescription *d) const;
    void     emit(Row &row);
    void     emitLater(Row *row);
    void     registers(const RdpDescription *d);
    void     flags(const RdpDescription *d);
    void     floats(const RdpDescription *d);
    bool     empty(const RdpDescription *d, unsigned index) const;
    void     pointers(const RdpDescription *d);
    void     pointer(const RdpDescription *d, unsigned index);
    bool     pointerAddress(const RdpDescription *d, unsigned index, RdpAddress *out) const;
    bool     pointerRegister(const RdpDescription *d, unsigned index, UIString *expression) const;
    void     pointerText(const RdpDescription *d, unsigned index, const RdpAddress &at,
                         UIString *out) const;
    bool     isPart(unsigned index) const;
    bool     changed(unsigned reg, unsigned bit, unsigned width) const;
    bool     changedBytes(unsigned reg) const;
    uint64_t value(const RdpValue *values, unsigned reg, unsigned bit, unsigned width) const;
    bool     write(unsigned reg, unsigned bit, unsigned width, uint64_t v);
    bool     store(unsigned reg, const RdpValue &next);
    /* The new value of what is being edited (_editKind, _editIndex). */
    virtual void inlineEdited(const char *text);
    bool     setField(unsigned reg, unsigned bit, unsigned width, const char *text);
    bool     setFloat(unsigned reg, const char *text);
    const Item *itemAtCursor() const;
    /* Register or part `s` of `values` as its format shows it. */
    void     fieldText(const Shown &s, const RdpValue *values, char *out, size_t size) const;
    void editText(const Shown &s, const RdpValue *values, UIString *out) const;
    virtual bool viewMenu(IDEDebugView *view, int x, int y);

    IDECpuPanel(const IDECpuPanel &);
    IDECpuPanel &operator=(const IDECpuPanel &);
};

#endif /* IDE_DEBUG_CPU_PANEL_H */
