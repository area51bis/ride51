/*
 * ide/debug/IDEValueFormats.h - How the debugger shows each value (08 §5):
 * View as (a format by the value's expression: "p.x" in hexadecimal) and
 * View as Array (a pointer's expression and how many elements it points
 * at), of one view (IDEValueView: Variables, Watches...). And the value a
 * command acts on (a row of Variables, Watches, Evaluate's result, the
 * editor's tooltip, or a register of the CPU panel: IDEValueRef).
 *
 * Each view has its own: the same expression shows in hexadecimal in
 * Watches and in decimal in Variables. A value's parts take their parent's
 * format unless they have one. They are the project's (kept with its
 * watches, IDEWorkspaceState).
 * Ownership: owns its texts. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_VALUE_FORMATS_H
#define IDE_DEBUG_VALUE_FORMATS_H

#include "core/json.h"
#include "ide/debug/IDEVariables.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

/* Where a value shows: each has its own formats. */
enum IDEValueView {
    IDE_VIEW_VARIABLES,
    IDE_VIEW_WATCHES,
    IDE_VIEW_EVALUATE,
    IDE_VIEW_TOOLTIP,
    IDE_VIEW_REGISTERS,
    IDE_VIEW_COUNT
};

class IDEValueFormats;

/* The value a command acts on, as where it shows describes it. */
struct IDEValueRef {
    UIString   expression;   /* C's ("p.x", "*p", "$hl"); empty: none (set, watch, format) */
    UIString   name;         /* as shown: "x", "[2]", "HL" */
    UIString   value;        /* as shown */
    UIString   edit;         /* what Set value starts from: the value, read back as it is */
    bool       settable;     /* Set value can write it */
    bool       formats;      /* View as changes how it shows */
    bool       inMemory;     /* its bytes are at `at` */
    RdpAddress at;
    bool       isAddress;    /* it is an address (a pointer, a word): `target` */
    RdpAddress target;
    bool       pointer;      /* a pointer to an object (View as Array) */
    IDEValueFormats *view;   /* the formats of where it shows; NULL: none */

    IDEValueRef() { clear(); }
    void clear();
};

class IDEValueFormats {
public:
    enum { MAX_ARRAY = 100 };   /* View as Array's elements at most */

    /* The format given to `expression`, or DEFAULT. */
    IDEValueFormat of(const char *expression) const;
    void           set(const char *expression, IDEValueFormat format);
    /* `expression`'s own, or `inherited` (its parent's) without one. */
    IDEValueFormat resolve(const char *expression, IDEValueFormat inherited) const;

    /* View as Array: how many elements the pointer `expression` points at; 0: none. */
    unsigned arrayOf(const char *expression) const;
    void     setArray(const char *expression, unsigned count);

    /* The project's: {"formats": {"p.x": "hex"}, "arrays": {"p": 10}} (v NULL: none). */
    void clear();
    void read(const CoreJsonValue *v);
    void write(CoreJsonWriter *w) const;

    /* A format's name in the files ("hex"), and back (false: none of that name). */
    static const char *name(IDEValueFormat format);
    static bool        named(const char *name, IDEValueFormat *out);

private:
    UIStringList _formatKeys, _formatValues;   /* expression, name(format) */
    UIStringList _arrayKeys, _arrayValues;     /* expression, count */
};

#endif /* IDE_DEBUG_VALUE_FORMATS_H */
