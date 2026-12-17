/*
 * ide/debug/IDEVariables.h - The program's types and variables, for the
 * debugger (08 §5, §6): its globals and each function's parameters and
 * locals, where each lives (memory, a register over a range of code, or
 * the function's frame) and its type; how the function's frame is laid
 * out (for the call stack, IDEFrames); and a value of a type as text.
 *
 * Read by IDESymbols' readers from what the toolchain wrote (z51's
 * --debug JSON, Open Watcom's DWARF); platform-neutral: addresses are the
 * debug protocol's, registers are named as the compiler named them and
 * found in the target's description (a register, or a field of one).
 *
 * Types: integers (signed or not), characters, floating point (IEEE
 * single, double and the 387's extended), fixed point (8.8), bool, enums
 * (their values' names), pointers (flat, near with a segment register,
 * far as segment:offset), arrays, structs and unions (their fields, bit
 * fields too) and void, by index; a type may name itself through a
 * pointer (a list's node). A typedef or a qualified type is a copy of the
 * type it names under its own name.
 *
 * Scopes: a function, and the blocks inside it (each its parent's), with
 * their variables; scopeAt() gives the innermost holding an address. A
 * function says where its frame is (its frame register, the segment
 * register of the frame's addresses) and how its frame is unwound: rows
 * over ranges of its code (IDEUnwind), each saying where the return
 * address and the caller's frame register are.
 *
 * Values are read in the target's order: little-endian (the Z80's, the
 * 6502's, the x86's) or big-endian (the 68000's: setBigEndian); numbers
 * are shown as a C long long holds them.
 * Ownership: owns its tables and texts. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_VARIABLES_H
#define IDE_DEBUG_VARIABLES_H

#include "core/arena.h"
#include "core/array.h"
#include "core/float.h"
#include "core/str.h"
#include "rdp/rdp.h"
#include "ui/UIString.h"

enum IDETypeKind {
    IDE_TYPE_INTEGER,
    IDE_TYPE_FIXED,     /* 8.8: the low byte the fraction */
    IDE_TYPE_BOOL,
    IDE_TYPE_ENUM,
    IDE_TYPE_POINTER,
    IDE_TYPE_ARRAY,
    IDE_TYPE_STRUCT,    /* a union too: its fields at offset 0 */
    IDE_TYPE_CHAR,      /* a number and its character: 65 'A'; arrays of them as strings */
    IDE_TYPE_FLOAT,     /* IEEE single (4), double (8), the 387's extended (10), z88dk's (6) */
    IDE_TYPE_VOID       /* nothing (void, a function): size 0 */
};

/* How a value's numbers are shown (View as, 08 §5): as its type says, or its bits as a number
 * in a base, as characters or as BCD digits. Integers, characters, enums, pointers and fixed
 * point take them (a struct's and an array's numbers too); bools and floating point keep
 * theirs. */
enum IDEValueFormat {
    IDE_FORMAT_DEFAULT,
    IDE_FORMAT_SIGNED,     /* -1 */
    IDE_FORMAT_UNSIGNED,   /* 65535 */
    IDE_FORMAT_HEX,        /* 0FFFFh: as many digits as its size, a 0 before a letter */
    IDE_FORMAT_BINARY,     /* 00101010b */
    IDE_FORMAT_CHAR,       /* 'A', 'AB': its bytes in memory order */
    IDE_FORMAT_BCD,        /* 0042h shown 42: a decimal digit a nibble */
    IDE_FORMAT_COUNT
};

/* The low `bits` (8 to 64) of `raw` as `format` shows a number (DEFAULT: signed or not, as
 * `isSigned`). */
void ideFormatBits(uint64_t raw, unsigned bits, bool isSigned, IDEValueFormat format,
                   CoreStrBuf *out);
/* The same as Set value starts from: a number an expression reads back (BCD: its digits in
 * hexadecimal, 42h). */
void ideEditBits(uint64_t raw, unsigned bits, bool isSigned, IDEValueFormat format,
                 CoreStrBuf *out);

/* The language the names are written in (IDEVariables::typeName). */
enum IDELanguage {
    IDE_LANGUAGE_Z51,   /* *Ship, byte[8] */
    IDE_LANGUAGE_C      /* struct Ship *, char far *, char[8] */
};

struct IDEType {
    IDETypeKind kind;
    const char *name;       /* "byte", "Ship", "struct pt"; "" for none */
    unsigned    size;       /* bytes */
    bool        isSigned;
    int         element;    /* a pointer's and an array's (a type index) */
    unsigned    count;      /* an array's */
    int         first;      /* a struct's fields, an enum's values: [first, first + members) */
    int         members;
    /* A pointer's: its value's offset is in the segment of this register ("ds", "cs"), or
     * NULL (flat); far: the segment is the value's high 16 bits. */
    const char *segment;
    bool        far;
};

struct IDEField {
    const char *name;
    int         type;
    unsigned    offset;
    uint8_t     bitSize;    /* a bit field's bits; 0: the whole type */
    uint8_t     bitOffset;  /* from the least significant bit of the field's bytes */
};

struct IDEEnumValue {
    const char *name;
    int64_t     value;
};

enum IDEPlaceKind {
    IDE_IN_MEMORY,      /* at `at` */
    IDE_IN_REGISTER,    /* `reg`, where it holds it */
    IDE_IN_FRAME        /* at the function's frame base plus `frameOffset` */
};

struct IDEVariable {
    const char  *name;
    int          type;
    IDEPlaceKind where;
    RdpAddress   at;          /* in memory */
    const char  *reg;         /* the register that holds it ("b", "bc", "ixh"), or NULL */
    uint64_t     liveLow;     /* where the register holds it: [liveLow, liveHigh); 0, 0: in */
    uint64_t     liveHigh;    /* all of its function */
    int64_t      frameOffset; /* in the frame */
    /* The frame base it counts from is not the frame register but the pointer saved at
     * `baseAt` from it (a function that realigned its stack, GCC's main: its parameters are
     * where the caller left them, its locals from the frame register). */
    bool         baseIndirect;
    int64_t      baseAt;
    bool         parameter;
    bool         gone;        /* the compiler took it out */
    const char  *source;      /* the source it was declared in (its unit's), or NULL: not
                               * known */
};

/* How to find the caller over [low, high) of a function's code (offsets from its start):
 * the return address is at `returnAt` from the frame base (fromFrame) or from the stack
 * pointer; the caller's frame register is saved at `callerAt` from the same, or (callerAt
 * < 0 and !fromFrame) still in the register. */
struct IDEUnwind {
    uint32_t low, high;
    bool     fromFrame;
    int32_t  returnAt;
    int32_t  callerAt;
};

/* A function or a block: its code [low, high) and its variables (parameters first). */
struct IDEScope {
    const char *name;
    RdpAddress  low;
    uint64_t    high;
    int         first;       /* locals [first, first + count) */
    int         count;
    int         parent;      /* the scope it is inside, or -1: a function */
    /* A function's frame: */
    const char *frameRegister;   /* "bp"; NULL: none */
    bool        frameInMemory;   /* the frame base is the word at frameAt (sccz80's -debug
                                  * chain, __debug_framepointer), not a register */
    RdpAddress  frameAt;
    const char *frameSegment;    /* the register of the frame's segment ("ss"), or NULL */
    unsigned    slot;            /* bytes of a stack slot (2, 4) */
    bool        farReturn;       /* the return address is offset then segment */
    uint32_t    ready;           /* from low: where the frame is set up (the body); 0: at once */
    int         firstUnwind;     /* rows [firstUnwind, firstUnwind + unwinds) */
    int         unwinds;
};

/* Where a program's addresses went when it was loaded: every address (`any`: its space made
 * the base's, its segment and offset the base's added: an image moved whole), or those of
 * one segment with offsets in [low, high) (their space and segment made the base's, their
 * offset moved by `delta`: an extender's objects, each where it was put). */
struct IDERelocation {
    bool       any;
    uint32_t   segment;
    uint64_t   low, high;
    RdpAddress base;
    int64_t    delta;
};

/* `a` moved by the first of `rows` that holds it; *delta gets how far its offset moved. False
 * (nothing moved) when none holds it, or `a` is not the image's (space 0) but already the
 * target's own (a bank's, D-110). */
bool ideRelocate(RdpAddress *a, const IDERelocation *rows, unsigned count, int64_t *delta);

class IDEVariables {
public:
    IDEVariables();
    ~IDEVariables();
    void clear();

    /* ---- Reading (the symbol readers) ---- */
    void        setLanguage(IDELanguage language) { _language = language; }
    void        setBigEndian(bool big) { _big = big; }
    const char *keep(const char *text, size_t length);
    int         addType(const IDEType &type);   /* its index */
    IDEType    &editType(int i);
    /* Members of `type` (by default the type added last) from now on: fields (structs) or
     * values (enums), after its others. */
    void        membersOf(int type) { _membersOf = type; }
    void        addField(const char *name, int type, unsigned offset, unsigned bitSize = 0,
                         unsigned bitOffset = 0);
    void        addValue(const char *name, int64_t value);
    /* `type` becomes a copy of `of` (its kind, size, members) under its own name. */
    void        alias(int type, int of);
    void        addGlobal(const IDEVariable &v);
    /* A function (parent -1) or a block; then addLocal() its variables. Its index. */
    int         addScope(const char *name, const RdpAddress &low, uint64_t high, int parent = -1);
    IDEScope   &editScope(int i);
    void        addLocal(const IDEVariable &v);
    /* A row of the function `scope`'s unwinding. */
    void        addUnwind(int scope, const IDEUnwind &row);
    /* The addresses move as `rows` say (IDESymbols::relocate). */
    void        relocate(const IDERelocation *rows, unsigned count);

    /* ---- What there is ---- */
    IDELanguage         language() const { return _language; }
    int                 typeCount() const { return (int)_types.count; }
    const IDEType      &type(int i) const;
    const IDEField     &field(int i) const;
    const IDEEnumValue &value(int i) const;
    int                 globalCount() const { return (int)_globals.count; }
    const IDEVariable  &global(int i) const;
    int                 scopeCount() const { return (int)_scopes.count; }
    const IDEScope     &scope(int i) const;
    const IDEVariable  &local(int i) const;
    const IDEUnwind    &unwind(int i) const;
    /* The innermost scope whose code holds `at`, or -1. */
    int                 scopeAt(const RdpAddress &at) const;
    /* The function `scope` is in (itself for a function), or -1 for -1. */
    int                 functionOf(int scope) const;
    /* The function named `name`, or -1. */
    int                 functionNamed(const char *name) const;
    /* The unwinding row of `function` at `at`, or NULL. */
    const IDEUnwind    *unwindAt(int function, const RdpAddress &at) const;
    /* Whether values are big-endian (the 68000's). */
    bool                bigEndian() const { return _big; }
    /* Whether `v`'s register holds it at `at` (always without a range). */
    static bool         inRegister(const IDEVariable &v, const RdpAddress &at);
    /* A field's bytes from its struct's (`size` of them): a bit field's bits as a number
     * of its type's size. False when they are not all there. */
    bool                fieldBytes(const IDEField &f, const uint8_t *bytes, size_t size,
                                   uint8_t *out) const;

    /* A value of `type` from its bytes (`size` of them: fewer, "?"), as the debugger shows it:
     * 5, -3, 1.5, true, ghost, 8000h (null for 0), 65 'A', "text", {x: 1, y: 2}, [1, 2, 3];
     * at most `chars` characters (an ellipsis then). Its numbers as `as` shows them. */
    void format(int type, const uint8_t *bytes, size_t size, size_t chars, UIString *out,
                IDEValueFormat as = IDE_FORMAT_DEFAULT) const;
    /* What Set value starts from for a value of `type` (format's arguments): its number as
     * `as` shows it (ideEditBits; a character's and a near pointer's a plain number), else
     * as format shows it (an enum's name, a real). */
    void editText(int type, const uint8_t *bytes, size_t size, IDEValueFormat as,
                  UIString *out) const;
    /* Whether `as` changes how a value of `type` shows (its numbers, or its parts'). */
    bool takesFormat(int type) const;
    /* The type's name as the language writes it: byte, *Ship, byte[8]; char far *. */
    void typeName(int type, UIString *out) const;

private:
    CoreArena   _texts;
    CoreArray   _types;     /* IDEType */
    CoreArray   _fields;    /* IDEField */
    CoreArray   _values;    /* IDEEnumValue */
    CoreArray   _globals;   /* IDEVariable */
    CoreArray   _scopes;    /* IDEScope */
    CoreArray   _locals;    /* IDEVariable */
    CoreArray   _unwinds;   /* IDEUnwind */
    int         _membersOf;
    int         _lastScope;
    IDELanguage _language;
    bool        _big;

    void formatInto(int type, const uint8_t *bytes, size_t size, int depth, IDEValueFormat as,
                    CoreStrBuf *out) const;

    IDEVariables(const IDEVariables &);
    IDEVariables &operator=(const IDEVariables &);
};



/* The 387's extended format (10 bytes) of `v` (exact: a double fits in it). */
void   ideEncodeExtended(double v, uint8_t *bytes);
/* The format of a floating-point value of `size` bytes (4, 8, 10, 6); false for none. */
bool   ideFloatKind(unsigned size, CoreFloatKind *out);
/* A floating-point value of `size` bytes (4, 8, 10) as the shortest text that reads back as
 * it, exactly (core_float_format: every digit of the 387's 64-bit mantissa it needs): 1.5,
 * -0.1, 100, 1e+30, 3.1415926535897932385, inf, nan. */
void ideFormatFloat(const uint8_t *bytes, unsigned size, CoreStrBuf *out);

/* `n` bytes (at most 8 count) as a number, big-endian or little-endian. */
uint64_t ideBytesNumber(const uint8_t *bytes, unsigned n, bool big);
/* `v` as `n` bytes (zeros past 8), big-endian or little-endian. */
void     ideNumberBytes(uint64_t v, unsigned n, bool big, uint8_t *bytes);
/* `n` bytes in little-endian order (reversed when `big`): a real for the host's formats. */
void     ideLittleBytes(const uint8_t *bytes, unsigned n, bool big, uint8_t *out);

/* A 64-bit number in decimal (C++98 has no long long to print one with). */
void ideAppendNumber(uint64_t magnitude, bool negative, CoreStrBuf *out);

/* `count` characters (to the first NUL) as C writes a string: "a\tb". */
void ideFormatString(unsigned count, const uint8_t *bytes, UIString *out);

#endif /* IDE_DEBUG_VARIABLES_H */
