/*
 * ide/debug/IDEExpression.h - The debugger's expressions (08 §6): watches,
 * Evaluate/Modify and the values set in Variables and Watches.
 *
 * C's expressions over the stopped program, in a frame of its call stack
 * (IDEFrames):
 *   names       the frame's locals (its innermost block first), the
 *               globals, enum constants, the target's registers (ax, EIP,
 *               $ax when a variable hides one), the symbols' addresses
 *   numbers     42, 0x2A, 2Ah, 'A', 1.5; seg:off (1234:0010) a far address
 *   postfix     a[i], s.f, p->f
 *   unary       - ! ~ * & and casts: (int), (unsigned char far *), (Point *)
 *   binary      * / % + - << >> < <= > >= == != & ^ | && || with C's
 *               precedence and pointer arithmetic
 * The result is a value of the program's types (an object in memory or in
 * a register, or its bytes), a number, a floating-point number, or a
 * pointer; assign() writes a value into what an expression names (memory
 * through the protocol, a register or its part through the session).
 *
 * Parsed into a tree (IDEExprNode); compile() makes of it a program the
 * emulator runs at a breakpoint (rdp_cond.h), its names resolved where the
 * breakpoint is (its scope's locals in the frame, globals, registers):
 * whole numbers, pointers and what they point at; no floating point.
 * Memory is read as values are needed, one request each.
 * Ownership: owns its tree. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_EXPRESSION_H
#define IDE_DEBUG_EXPRESSION_H

#include "ide/debug/IDEFrames.h"

enum IDEExprOp {
    IDE_EXPR_NUMBER, IDE_EXPR_REAL, IDE_EXPR_FAR,      /* constants; FAR: seg:off */
    IDE_EXPR_NAME, IDE_EXPR_REGISTER,                  /* a name; $name */
    IDE_EXPR_FIELD, IDE_EXPR_ARROW, IDE_EXPR_INDEX,
    IDE_EXPR_DEREF, IDE_EXPR_ADDRESS, IDE_EXPR_NEGATE, IDE_EXPR_NOT, IDE_EXPR_COMPLEMENT,
    IDE_EXPR_CAST,
    IDE_EXPR_MUL, IDE_EXPR_DIV, IDE_EXPR_MOD, IDE_EXPR_ADD, IDE_EXPR_SUB,
    IDE_EXPR_SHL, IDE_EXPR_SHR, IDE_EXPR_LT, IDE_EXPR_LE, IDE_EXPR_GT, IDE_EXPR_GE,
    IDE_EXPR_EQ, IDE_EXPR_NE, IDE_EXPR_AND, IDE_EXPR_XOR, IDE_EXPR_OR,
    IDE_EXPR_LOGICAL_AND, IDE_EXPR_LOGICAL_OR
};

struct IDEExprNode {
    IDEExprOp op;
    int       left, right;   /* nodes, or -1 */
    uint64_t  number;        /* NUMBER; FAR's offset */
    uint32_t  segment;       /* FAR */
    double    real;          /* REAL */
    UIString  name;          /* NAME, REGISTER, FIELD, ARROW; CAST: the type's name */
    unsigned  levels;        /* CAST: pointers (0: the type itself) */
    bool      far;           /* CAST: a far pointer */
};

/* A value: an object of the program's types (where it is, or its bytes), or a number, or a
 * pointer the expression made (&x, a cast). */
struct IDEExprValue {
    enum Kind { NONE, OBJECT, NUMBER, REAL, POINTER } kind;
    int        type;        /* OBJECT: its type; POINTER: what it points at (-1: void) */
    unsigned   levels;      /* POINTER: 1 for T *, 2 for T **, ... */
    bool       far;         /* POINTER */
    RdpAddress address;     /* POINTER: its value */
    int64_t    number;      /* NUMBER */
    bool       isUnsigned;  /* NUMBER */
    double     real;        /* REAL */
    /* OBJECT: where it is */
    bool       inMemory;
    RdpAddress at;
    int        reg;         /* a register (index), or -1 */
    unsigned   regBit, regWidth;
    uint8_t    bitSize, bitOffset;   /* a bit field of the bytes at `at` */
    bool       hasBytes;
    uint8_t    bytes[16];
};

/* What a tracepoint captures of an expression each time it is met (compileCapture), and how
 * it shows (showCapture). */
struct IDECapture {
    bool         bytes;    /* an object's bytes (else a number or a pointer: 8 bytes) */
    unsigned     space;    /* bytes: where they are read */
    unsigned     length;   /* bytes: how many */
    IDEExprValue shape;    /* OBJECT (type), NUMBER (isUnsigned) or POINTER (type, levels, far) */
};

class IDEExpression {
public:
    /* The largest object show() reads for its text (a struct, an array). */
    enum { SHOWN_BYTES = 0x10000 };

    IDEExpression();
    ~IDEExpression();

    /* Parses `text`, its casts' types told by the names of `types` (may be NULL: C's own
     * words only); false (with why) when it is not an expression. */
    bool parse(const char *text, const IDEVariables *types, UIString *why);
    /* Its value in frame `frame` of `frames` (the session's stop). */
    bool evaluate(const IDEFrames &frames, int frame, IDEExprValue *out, UIString *why) const;
    /* Writes `text`'s value (an expression too) into what this one names. */
    bool assign(const IDEFrames &frames, int frame, const char *text, UIString *why) const;
    /* Its value as a whole number (a real's whole part, a pointer's offset); false (with why)
     * when it is none. */
    bool evaluateNumber(const IDEFrames &frames, int frame, int64_t *out, UIString *why) const;

    /* A condition program for the emulator (rdp_cond.h) of the CPU `d` describes, for code in
     * scope `scope` (-1: globals and registers only), its memory in space `space`: the bytes
     * to *code; false (with why) when it cannot be one. */
    bool compile(const IDEVariables &vars, const RdpDescription *d, int scope, unsigned space,
                 CoreArray *code, UIString *why) const;

    /* A capture of a trace (rdp_cond.h) of its value, compiled as a condition is (a struct,
     * an array, floating point too: their bytes), its program to *code; false (with why). */
    bool compileCapture(const IDEVariables &vars, const RdpDescription *d, int scope,
                        unsigned space, CoreArray *code, IDECapture *out, UIString *why) const;
    /* What capture `c` took (its data, without the ok byte) as the debugger shows it. */
    static void showCapture(const IDEFrames &frames, const IDECapture &c, const uint8_t *data,
                            UIString *text);

    int                nodeCount() const { return (int)_nodes.count; }
    const IDEExprNode &node(int i) const;
    int                root() const { return _root; }

    /* A value as the debugger shows it: its type's name (empty for numbers) and its text, its
     * numbers as `as` shows them. */
    static void show(const IDEFrames &frames, const IDEExprValue &v, UIString *type,
                     UIString *text, IDEValueFormat as = IDE_FORMAT_DEFAULT);
    /* Reads an object's bytes when they are not read yet; false if they cannot be. */
    static bool load(const IDEFrames &frames, IDEExprValue *v);

private:
    struct Parser;
    struct Evaluator;
    struct Compiler;
    CoreArray _nodes;   /* IDEExprNode * */
    int       _root;

    int add(IDEExprOp op, int left, int right);
    void clear();

    IDEExpression(const IDEExpression &);
    IDEExpression &operator=(const IDEExpression &);
};

#endif /* IDE_DEBUG_EXPRESSION_H */
