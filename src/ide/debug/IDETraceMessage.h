/*
 * ide/debug/IDETraceMessage.h - A breakpoint's message (08 §4; Visual
 * Studio's "Show a message in the Output Window", VS Code's Log Message):
 * text with expressions in braces, "x = {x}, hp = {player.hp}", said in
 * the Run panel each time the breakpoint is met.
 *
 * A tracepoint (the program goes on: Continue code execution) has its
 * message compiled into a trace (rdp_cond.h) that the emulator captures
 * each time, without stopping, and shown from what it captured (show);
 * a breakpoint that stops shows it from the program stopped (evaluate).
 * An expression that cannot be evaluated shows why in its place
 * ("<'x' is not known there>"); a '{' without its '}' is text.
 * Ownership: owns its texts and trace. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_TRACE_MESSAGE_H
#define IDE_DEBUG_TRACE_MESSAGE_H

#include "ide/debug/IDEExpression.h"
#include "ui/UIStringList.h"

class IDETraceMessage {
public:
    enum { MAX_EXPRESSIONS = 32 };

    IDETraceMessage();
    ~IDETraceMessage();

    /* The message's text, its expressions found (the trace forgotten). */
    void set(const char *text);
    bool empty() const { return _texts.count() == 0; }

    /* Its trace, for code in scope `scope` (-1: globals and registers) of the CPU `d`
     * describes, memory in space `space`; false (with why: which expression and why). */
    bool compile(const IDEVariables &vars, const RdpDescription *d, int scope, unsigned space,
                 UIString *why);
    void clearTrace();
    /* The trace compiled (rdp_cond.h), empty: none. */
    const uint8_t *trace() const { return CORE_ARRAY_DATA(&_trace, const uint8_t); }
    size_t         traceSize() const { return _trace.count; }

    /* The message from what the trace captured (`data`: its captures, `size` bytes). */
    void show(const IDEFrames &frames, const uint8_t *data, size_t size, UIString *out) const;
    /* The message in frame `frame` of the program stopped. */
    void evaluate(const IDEFrames &frames, int frame, UIString *out) const;

private:
    UIStringList _texts;        /* the text before each expression, and after the last */
    UIStringList _expressions;
    CoreArray    _captures;     /* IDECapture, one per expression (compiled) */
    CoreArray    _trace;        /* uint8_t */

    IDETraceMessage(const IDETraceMessage &);
    IDETraceMessage &operator=(const IDETraceMessage &);
};

#endif /* IDE_DEBUG_TRACE_MESSAGE_H */
