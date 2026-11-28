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
 *   AH and AL); what changed since the stop before in the changed colour,
 *   with the value it had ("was 0000");
 * - the flags one by one, set ones bright, clear ones dim (changed ones
 *   in the changed colour);
 * - floating-point registers (the 387's ST0-ST7, ST(i) from the top of its
 *   stack) one a row, as numbers ("empty" for those its tag word, FTW with
 *   TOP in FSW, says are);
 * - each pointer the target names (CS:IP, SS:SP, DS:SI...): its address
 *   and symbol, and for code the source line and the instruction, for a
 *   stack its first words (with the symbols of return addresses), for
 *   data its first bytes and characters.
 * Enter or a double click on a register or a part asks for a new value (a
 * floating-point one as a number: 1.5, -2e10, inf, nan);
 * on a flag, toggles it (a wider one asks); on a pointer, shows it in the
 * Memory panel (through the listener).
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

class IDECpuPanel : public UIDockPanel {
public:
    enum { MAX_REGISTERS = 64, STACK_WORDS = 4, DATA_BYTES = 8 };

    /* What the panel's actions need from the debugger. */
    class Listener {
    public:
        virtual ~Listener() {}
        /* A register was written: everything that depends on it shows again. */
        virtual void registersWritten() = 0;
        virtual void showInMemory(const RdpAddress &at) = 0;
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
    IDEDebugSession *_session;     /* the last updated */
    RdpValue         _now[MAX_REGISTERS], _before[MAX_REGISTERS];
    unsigned         _count, _beforeCount;
    unsigned         _stopSeen;
    int              _chosenView;  /* -1: the one the target says fits */
    int              _shownView;
    CoreArray        _shown;       /* Shown, of the view shown */
    CoreArray        _items;       /* Item */
    CoreArray        _later;       /* Row *: rows to show after the registers */

    void     render();
    void     collect(const RdpDescription *d);
    int      defaultView(const RdpDescription *d) const;
    void     emit(Row &row);
    void     emitLater(Row *row);
    void     registers(const RdpDescription *d);
    void     flags(const RdpDescription *d);
    void     floats(const RdpDescription *d);
    bool     empty(const RdpDescription *d, unsigned index) const;
    bool     editFloat(const char *name, unsigned reg);
    void     pointers(const RdpDescription *d);
    void     pointer(const RdpDescription *d, unsigned index);
    bool     pointerAddress(const RdpDescription *d, unsigned index, RdpAddress *out) const;
    bool     isPart(unsigned index) const;
    bool     changed(unsigned reg, unsigned bit, unsigned width) const;
    bool     changedBytes(unsigned reg) const;
    uint64_t value(const RdpValue *values, unsigned reg, unsigned bit, unsigned width) const;
    bool     write(unsigned reg, unsigned bit, unsigned width, uint64_t v);
    bool     store(unsigned reg, const RdpValue &next);
    bool     edit(const char *name, unsigned reg, unsigned bit, unsigned width);
    const Item *itemAtCursor() const;

    IDECpuPanel(const IDECpuPanel &);
    IDECpuPanel &operator=(const IDECpuPanel &);
};

#endif /* IDE_DEBUG_CPU_PANEL_H */
