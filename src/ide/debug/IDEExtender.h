/*
 * ide/debug/IDEExtender.h - Finding where a DOS extender put its program
 * (DOS/4GW, PMODE/W: an LE executable; DJGPP's go32 stub: a COFF image;
 * IDELinear.h), so its symbols can be moved there (08 §5).
 *
 * The extender loads each object where it finds memory and applies the
 * fixups (DJGPP's stub: the image whole, in DPMI memory it is given);
 * nothing tells the debugger where. So, while the program starts:
 *   1. a MODE breakpoint stops it where a far transfer enters 32-bit code
 *      at bytes that are those of its entry point, the bytes fixups change
 *      masked out (a condition the emulator checks: entryCondition; the
 *      extender's own code, and the interrupts its host reflects, go on):
 *      CS:EIP there, less the entry's offset, is the first object;
 *   2. there the other objects are where they are from it (a COFF image,
 *      loaded whole), or are read from the 32-bit references to them
 *      that the objects found hold, fixups already applied (offsets,
 *      16:32 pointers, calls and jumps relative to their end), and the
 *      symbols move (relocate): an object's addresses in the DWARF (the
 *      link addresses less the first object's) and in the map
 *      (object:offset) to the CS selector (code) or the DS selector (data)
 *      of the entry, as offsets from where each selector starts.
 * An object nothing found refers to is one the program cannot reach (no
 * code of it runs, no data of it is named): its symbols stay unplaced.
 * The user's breakpoints that need no symbols (ports, interrupts) are
 * there while the extender starts; a stop in the extender (one of those,
 * a pause, a step) is shown as it is, and the program is still found when
 * it goes on, then stopped at main.
 * Ownership: owns the program's LE. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_EXTENDER_H
#define IDE_DEBUG_EXTENDER_H

#include "ide/debug/IDEFrames.h"
#include "ide/debug/IDELinear.h"

class IDEExtender {
public:
    enum { MAX_OBJECTS = 64 };
    /* STARTING: not stopped yet; ENTERING: the MODE breakpoint is set; DONE: relocated. */
    enum State { NONE, STARTING, ENTERING, DONE };

    IDEExtender();

    /* The program the session starts: whether it is an extender's. */
    bool  open(const char *program);
    void  reset() { _state = NONE; }
    State state() const { return _state; }
    void  setState(State s) { _state = s; }
    const IDELinearExecutable &le() const { return _le; }

    /* The condition (rdp_cond.h) of the MODE breakpoint: the bytes at CS:EIP (through the
     * descriptor tables: CS starts anywhere, DJGPP's where its memory does) are the entry
     * point's. False if the target cannot say. */
    bool entryCondition(const RdpDescription *d, CoreArray *code) const;
    /* At the entry (the session stopped there): the objects, and the symbols moved to them
     * (`frames`: the stop's registers). */
    bool relocate(IDEDebugSession &s, const IDEFrames &frames, UIString *why);

private:
    IDELinearExecutable _le;
    State               _state;
    uint64_t            _bases[MAX_OBJECTS];
    bool                _found[MAX_OBJECTS];
};

#endif /* IDE_DEBUG_EXTENDER_H */
