/*
 * ide/debug/IDEFrames.h - Where the stopped program is: its call stack and
 * where each variable is in each frame (08 §1, §5).
 *
 * update() reads the target's registers and unwinds the stack from where
 * the program stopped, frame by frame, with the program's functions
 * (IDEVariables): each function's unwinding rows say, at the frame's code
 * address, where the return address is (from the frame register or from
 * the stack pointer) and where the caller's frame register was saved; a
 * far return address is offset then segment. Code the program has no
 * functions for (the C library) and functions without rows are left by
 * looking up the stack for the first return address into the program's
 * functions (the frame register taken as the caller's). A caller's stack
 * pointer is where its callee's return address ends, so a caller unwound
 * from the stack pointer (no frame register: GCC's -fomit-frame-pointer)
 * is gone through too. Stopped at a return instruction (the target says
 * an instruction's flow) of a function with a frame, the frame is already
 * taken down: the return address is at the stack pointer and the frame
 * base is the caller's, whatever the rows say (a function of several
 * returns: sccz80's each after l_debug_pop_frame). Unwinding stops
 * at code of no function (the C runtime that called main), at a return
 * address that cannot be read, or after MAX_FRAMES.
 *
 * A frame's scope (its function or the block inside it) is the one of
 * its code address; for a caller, the address before the return address
 * (the call), so a call that ends a block is in that block.
 *
 * place() says where a variable's value is in a frame: memory (globals,
 * statics, locals in the frame), bytes (from a register, in the frame
 * where the program stopped), or nowhere and why ("optimized out", "not
 * set up yet" in a prologue).
 *
 * Platform-neutral: registers by name in the target's description (a
 * register, or a field of one: BP is EBP's low half); the stack pointer is
 * the description's first stack pointer (SS:SP); stack slots as wide as
 * the function says (2, 4).
 * Ownership: owns its frames and the registers read. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_FRAMES_H
#define IDE_DEBUG_FRAMES_H

#include "ide/debug/IDEDebugSession.h"

struct IDEFrame {
    RdpAddress pc;         /* where it runs (for a caller, the return address) */
    RdpAddress lookup;     /* the address of its line and scope (a caller's: its call) */
    int        function;   /* scope of its function, or -1 */
    int        scope;      /* its innermost scope, or -1 */
    uint64_t   base;       /* the frame register's value in it */
    bool       hasBase;    /* its frame is set up (variables in the frame can be read) */
    uint64_t   sp;         /* the stack pointer's value in it (a caller's: past the return
                            * address its callee's row found; 0: unknown) */
};

enum IDEPlaceAt {
    IDE_PLACE_MEMORY,      /* at `at` */
    IDE_PLACE_BYTES,       /* `bytes` hold it */
    IDE_PLACE_NONE         /* `note` says why */
};

struct IDEValuePlace {
    IDEPlaceAt  kind;
    RdpAddress  at;
    uint8_t     bytes[16];
    unsigned    size;
    const char *note;
};

class IDEFrames {
public:
    enum { MAX_FRAMES = 64, MAX_REGISTERS = 64, SCAN_SLOTS = 64 };

    IDEFrames();
    ~IDEFrames();

    /* Nothing (not stopped). */
    void clear();
    /* The registers and the call stack where `session` stopped. */
    void update(IDEDebugSession &session);

    int             count() const { return (int)_frames.count; }
    const IDEFrame &frame(int i) const;
    /* The frame's name: its function's ("main"), else its symbol's ("abs_+4h"), else its
     * address. */
    void            name(int i, UIString *out) const;

    const RdpValue *registers() const { return _registers; }
    unsigned        registerCount() const { return _registerCount; }
    /* A register (or field) named `name` (any case) where the program stopped. */
    bool            registerValue(const char *name, uint64_t *out) const;
    /* The value of registers named in a list, the first the lowest bits ("c,b": zsdcc's
     * variables in registers); one name alone as registerValue. */
    bool            registersValue(const char *names, uint64_t *out) const;
    /* Which register and bits [bit, bit + width) the register or field `name` is. */
    bool            registerSlot(const char *name, unsigned *reg, unsigned *bit,
                                 unsigned *width) const;
    IDEDebugSession *session() const { return _session; }

    /* Where `v` is in frame `frame`. */
    void place(const IDEVariable &v, int frame, IDEValuePlace *out) const;
    /* What a pointer of type `pointer` with value `bytes` points at; false for null. */
    bool pointee(const IDEType &pointer, const uint8_t *bytes, RdpAddress *out) const;

private:
    IDEDebugSession *_session;
    CoreArray        _frames;   /* IDEFrame */
    RdpValue         _registers[MAX_REGISTERS];
    unsigned         _registerCount;
    bool             _atReturn;   /* stopped at a return of a function with a frame */

    /* `size` bytes at `at` as a number, in the target's order (big()). */
    bool read(const RdpAddress &at, unsigned size, uint64_t *out) const;
    bool big() const;   /* the program's values big-endian (IDEVariables) */
    bool stackPointer(RdpAddress *out) const;
    bool caller(const IDEFrame &f, IDEFrame *out) const;
    bool scan(const IDEFrame &f, IDEFrame *out) const;
    bool returnInto(const RdpAddress &slot, unsigned size, bool far, const IDEFrame &f,
                    IDEFrame *out) const;
    void locate(IDEFrame *f, bool caller) const;

    IDEFrames(const IDEFrames &);
    IDEFrames &operator=(const IDEFrames &);
};

#endif /* IDE_DEBUG_FRAMES_H */
