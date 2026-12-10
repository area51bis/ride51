/*
 * ide/debug/IDEBreakpoints.h - The debugger's breakpoints (08 §4): what
 * the user set, kept across sessions and with the project, and where each
 * is in the program being debugged.
 *
 * Kinds:
 *   line       on a line of a source (the line of the text as it is now:
 *              edits move it, textChanged)
 *   address    on an instruction (set in Disassembly; kept as its symbol
 *              and offset, "main_+12h", to be found again in the next build)
 *   data       on memory: what an expression names ("counter", "&buf[2]",
 *              "1234:0010"), read, written or both, `length` bytes (0: the
 *              size of what it names)
 *   port       on I/O ports [number, number + length), IN, OUT or both
 *   interrupt  on vectors [number, number + length)
 * Each may have a condition (an expression: it stops only where it holds,
 * evaluated by the emulator: IDEExpression::compile) and a hit rule (stop
 * at the Nth hit, from the Nth on, at every Nth: RdpHitMode), and a
 * message said in the Run panel when it is met (IDETraceMessage: "x =
 * {x}"). Suspend (IntelliJ's, on by default) stops the program there; one
 * without it does not stop: the emulator counts its hits, captures its
 * message's values and goes on (a tracepoint, Visual Studio's word).
 * Disabled ones stay in the list and are not given to the emulator.
 *
 * place() puts them in the program debugged: a line by the line it was
 * when the program was built (IDESourceEdits), on its first code or the
 * first line with code after it (and then the line is that one); an
 * address by its symbol; data by evaluating its expression where the
 * program stands (frames: a local's address while its function runs);
 * their conditions compiled where they are (a line's in its function:
 * its locals). One that cannot be placed says why (problem).
 *
 * write() and read() are its JSON, the debugger's part of the project's
 * .ride51/workspace.json (or of its own file for loose sources): lines by
 * their source's path relative to `base`:
 *   [{"file": "src/rec.c", "line": 7, "condition": "n == 0"},
 *    {"file": "src/rec.c", "line": 9, "message": "n = {n}", "suspend": false},
 *    {"symbol": "main_+12h", "enabled": false},
 *    {"data": "counter", "length": 2, "access": "write", "hitMode": "multiple", "hitCount": 3},
 *    {"port": 96, "access": "read"}, {"interrupt": 33, "condition": "ah == 0x4C"}]
 * Ownership: owns its breakpoints. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_BREAKPOINTS_H
#define IDE_DEBUG_BREAKPOINTS_H

#include "core/json.h"
#include "ide/debug/IDEFrames.h"
#include "ide/debug/IDESourceEdits.h"
#include "ide/debug/IDESymbols.h"
#include "ide/debug/IDETraceMessage.h"
#include "rdp/rdp_client.h"

enum IDEBreakpointKind {
    IDE_BREAK_LINE,
    IDE_BREAK_ADDRESS,
    IDE_BREAK_DATA,
    IDE_BREAK_PORT,
    IDE_BREAK_INTERRUPT
};

struct IDEBreakpoint {
    uint32_t          id;
    IDEBreakpointKind kind;
    UIString          file;        /* LINE: the source (absolute) */
    int               line;        /* LINE: from 1, of the text as it is now */
    RdpAddress        at;          /* placed: where; ADDRESS: where it was set */
    UIString          symbol;      /* ADDRESS: its symbol and offset, or "" */
    UIString          expression;  /* DATA */
    unsigned          number;      /* PORT: the first port; INTERRUPT: the first vector */
    unsigned          length;      /* DATA: bytes (0: its size); PORT, INTERRUPT: how many */
    unsigned          access;      /* DATA, PORT: RDP_ACCESS_* */
    UIString          condition;   /* "" for none */
    UIString          message;     /* said where it is met; "" for none */
    bool              suspend;     /* met, the program stops (IntelliJ's Suspend) */
    RdpHitMode        hitMode;
    uint32_t          hitCount;
    uint32_t          hits;        /* the emulator's count, as of the last stop */
    bool              enabled;
    bool              placed;      /* it has an address in the program debugged */
    UIString          problem;     /* why it is not placed, when there is a reason */
    CoreArray         code;        /* uint8_t: its condition compiled */
    IDETraceMessage   log;         /* its message (placed without Suspend: compiled) */
    unsigned          size;        /* DATA placed: its bytes */

    IDEBreakpoint();
    ~IDEBreakpoint();

private:
    IDEBreakpoint(const IDEBreakpoint &);
    IDEBreakpoint &operator=(const IDEBreakpoint &);
};

class IDEBreakpoints {
public:
    IDEBreakpoints();
    ~IDEBreakpoints();

    int                  count() const { return (int)_list.count; }
    const IDEBreakpoint &at(int i) const;
    IDEBreakpoint       &edit(int i) { return **CORE_ARRAY_AT(&_list, IDEBreakpoint *, (size_t)i); }
    /* By id, by line, by placed address (the code the CPU runs at `cpu`); -1 for none. */
    int                  find(uint32_t id) const;
    int                  findLine(const char *file, int line) const;
    int                  findAddress(const RdpAddress &cpu, const IDESymbols &symbols) const;

    /* Sets one on the line, or clears the one there. */
    void toggleLine(const char *file, int line);
    /* Sets one on the address (`symbol`: its symbol and offset, may be ""), or clears the one
     * of its code (findAddress). */
    void toggleAddress(const RdpAddress &at, const char *symbol, const IDESymbols &symbols);
    /* A new one of `kind` (DATA, PORT, INTERRUPT), its fields to be filled; its index. */
    int  add(IDEBreakpointKind kind);
    void remove(int i);
    void clear();
    void setEnabled(int i, bool enabled);

    /* Places them in the program of `frames`' session (lines as built: `edits`), or in the
     * program last debugged when it is not stopped (frames empty: data breakpoints wait). */
    void place(const IDESymbols &symbols, const IDESourceEdits &edits, const IDEFrames &frames,
               const RdpDescription *description);
    /* The enabled and placed ones, for the emulator `d` describes (RdpBreakpoint: their
     * conditions point into the breakpoints, valid until they change). */
    void collect(CoreArray *out, const RdpDescription *d) const;
    /* `file`'s text changed: its lines' breakpoints move with their lines (one whose line was
     * taken out goes to the line the edit left). */
    void textChanged(const char *file, const UITextChange &change);

    void write(CoreJsonWriter *w, const char *base) const;
    /* Replaces them with those of `list` (a JSON array; NULL: none). */
    void read(const CoreJsonValue *list, const char *base);

    /* "rec.c:7", "main_+12h", "counter", "port 60h", "INT 21h": what it is on. */
    static void where(const IDEBreakpoint &b, const RdpDescription *d, UIString *out);

private:
    CoreArray _list;   /* IDEBreakpoint * */
    uint32_t  _nextId;

    IDEBreakpoint *make(IDEBreakpointKind kind);
    void placeData(IDEBreakpoint *b, const IDEFrames &frames);
    void compile(IDEBreakpoint *b, const IDESymbols &symbols, const RdpDescription *d,
                 unsigned space);

    IDEBreakpoints(const IDEBreakpoints &);
    IDEBreakpoints &operator=(const IDEBreakpoints &);
};

#endif /* IDE_DEBUG_BREAKPOINTS_H */
