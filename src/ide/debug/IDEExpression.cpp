#include "ide/debug/IDEExpression.h"

#include "core/alloc.h"
#include "ide/debug/IDEDebugPanels.h"
#include "rdp/rdp_cond.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Tokens ------------------------------------------------------------------------------- */

enum TokenKind { T_END, T_NUMBER, T_REAL, T_NAME, T_REGISTER, T_PUNCT, T_BAD };

struct Token {
    TokenKind   kind;
    const char *start;
    size_t      length;
    uint64_t    number;
    double      real;
};

static bool isNameChar(char c, bool first)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           (!first && c >= '0' && c <= '9');
}

static int digitValue(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = (char)(c | 0x20);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* The punctuators, the longest first. */
static const char *const PUNCTS[] = {
    "->", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
    "(", ")", "[", "]", ".", "*", "&", "-", "+", "!", "~", "/", "%", "<", ">", "^", "|", ":",
};

/* `text` as hex digits (a seg:off's parts are hex as debuggers write them). */
static bool hexOf(const char *text, size_t n, uint64_t *out)
{
    *out = 0;
    if (n > 1 && (text[n - 1] == 'h' || text[n - 1] == 'H')) {
        n--;
    }
    if (n > 2 && text[0] == '0' && (text[1] | 0x20) == 'x') {
        text += 2, n -= 2;
    }
    for (size_t i = 0; i < n; i++) {
        int d = digitValue(text[i]);
        if (d < 0) {
            return false;
        }
        *out = *out << 4 | (uint64_t)d;
    }
    return n > 0;
}

/* `text` as binary digits ("101010b", "0b101010"); false when it is not. */
static bool binaryOf(const char *text, size_t n, uint64_t *out)
{
    if (n > 2 && text[0] == '0' && (text[1] | 0x20) == 'b') {
        text += 2, n -= 2;
    } else if (n > 1 && (text[n - 1] | 0x20) == 'b') {
        n--;
    } else {
        return false;
    }
    *out = 0;
    for (size_t i = 0; i < n; i++) {
        if (text[i] != '0' && text[i] != '1') {
            return false;
        }
        *out = *out << 1 | (uint64_t)(text[i] - '0');
    }
    return n > 0 && n <= 64;
}

/* A number: 0x2A, 2Ah, 0FFh, 101010b, 0b101010, 42, 'A', 1.5, 1e3. */
static bool lexNumber(const char *p, Token *t)
{
    size_t n = 0;
    while (isNameChar(p[n], false) || p[n] == '.' ||
           ((p[n] == '+' || p[n] == '-') && n > 0 && (p[n - 1] | 0x20) == 'e' &&
            !(p[0] == '0' && (p[1] | 0x20) == 'x'))) {
        n++;
    }
    t->start = p;
    t->length = n;
    bool hexSuffix = (p[n - 1] | 0x20) == 'h';
    bool hexPrefix = n > 2 && p[0] == '0' && (p[1] | 0x20) == 'x';
    if (hexPrefix || hexSuffix) {
        t->kind = T_NUMBER;
        return hexOf(p, n, &t->number);
    }
    if (binaryOf(p, n, &t->number)) {
        t->kind = T_NUMBER;
        return true;
    }
    char *end;
    t->number = strtoull(p, &end, 10);
    if ((size_t)(end - p) == n) {
        t->kind = T_NUMBER;
        return true;
    }
    t->real = strtod(p, &end);
    t->kind = T_REAL;
    return (size_t)(end - p) == n;
}

/* ---- Parsing --------------------------------------------------------------------------------- */

/* Binary operators by precedence (higher binds tighter). */
static const struct {
    const char *text;
    IDEExprOp   op;
    int         precedence;
} BINARY[] = {
    { "||", IDE_EXPR_LOGICAL_OR, 1 }, { "&&", IDE_EXPR_LOGICAL_AND, 2 },
    { "|", IDE_EXPR_OR, 3 },          { "^", IDE_EXPR_XOR, 4 },
    { "&", IDE_EXPR_AND, 5 },         { "==", IDE_EXPR_EQ, 6 },
    { "!=", IDE_EXPR_NE, 6 },         { "<", IDE_EXPR_LT, 7 },
    { "<=", IDE_EXPR_LE, 7 },         { ">", IDE_EXPR_GT, 7 },
    { ">=", IDE_EXPR_GE, 7 },         { "<<", IDE_EXPR_SHL, 8 },
    { ">>", IDE_EXPR_SHR, 8 },        { "+", IDE_EXPR_ADD, 9 },
    { "-", IDE_EXPR_SUB, 9 },         { "*", IDE_EXPR_MUL, 10 },
    { "/", IDE_EXPR_DIV, 10 },        { "%", IDE_EXPR_MOD, 10 },
};

static const struct {
    const char *text;
    IDEExprOp   op;
} UNARY[] = {
    { "-", IDE_EXPR_NEGATE }, { "!", IDE_EXPR_NOT }, { "~", IDE_EXPR_COMPLEMENT },
    { "*", IDE_EXPR_DEREF },  { "&", IDE_EXPR_ADDRESS },
};

/* The words a cast's type may be made of besides the program's own names. */
static const char *const TYPE_WORDS[] = {
    "unsigned", "signed", "struct", "union", "enum", "const", "volatile", "char", "short",
    "int", "long", "float", "double", "void",
};

struct IDEExpression::Parser {
    IDEExpression      &e;
    const IDEVariables *types;
    const char         *p;
    Token               t;
    UIString           *why;
    bool                failed;

    bool is(const char *punct) const
    {
        return t.kind == T_PUNCT && t.length == strlen(punct) &&
               strncmp(t.start, punct, t.length) == 0;
    }
    bool fail(const char *text)
    {
        if (!failed) {
            why->set(text);
        }
        failed = true;
        return false;
    }
    void next()
    {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        memset(&t, 0, sizeof(t));
        t.start = p;
        if (*p == '\0') {
            t.kind = T_END;
            return;
        }
        if (*p >= '0' && *p <= '9') {
            if (!lexNumber(p, &t)) {
                t.kind = T_BAD;
            }
            p += t.length;
            return;
        }
        if (*p == '\'') {   /* a character: 'A', '\n' */
            static const char ESCAPES[] = "n\nr\rt\t0\0\\\\''";
            t.kind = T_NUMBER;
            t.number = (uint8_t)p[1];
            size_t n = 3;
            if (p[1] == '\\') {
                const char *at = strchr(ESCAPES, p[2]);
                t.number = at != NULL && p[2] != '\0' ? (uint8_t)at[1] : (uint8_t)p[2];
                n = 4;
            }
            t.kind = p[1] != '\0' && strlen(p) >= n && p[n - 1] == '\'' ? T_NUMBER : T_BAD;
            t.length = n;
            p += t.kind == T_BAD ? strlen(p) : n;
            return;
        }
        if (isNameChar(*p, true) || (*p == '$' && isNameChar(p[1], true))) {
            bool reg = *p == '$';
            size_t n = reg ? 1 : 0;
            while (isNameChar(p[n], false) || (n == (reg ? 1u : 0u) && isNameChar(p[n], true))) {
                n++;
            }
            t.kind = reg ? T_REGISTER : T_NAME;
            t.start = reg ? p + 1 : p;
            t.length = reg ? n - 1 : n;
            p += n;
            return;
        }
        for (size_t i = 0; i < CORE_ARRAY_COUNT(PUNCTS); i++) {
            size_t n = strlen(PUNCTS[i]);
            if (strncmp(p, PUNCTS[i], n) == 0) {
                t.kind = T_PUNCT;
                t.length = n;
                p += n;
                return;
            }
        }
        t.kind = T_BAD;
        t.length = 1;
        p++;
    }

    int node(IDEExprOp op, int left, int right) { return e.add(op, left, right); }

    /* A cast's type, when what follows '(' is one: words of types, far, then *s, then ')'.
     * The words are told by what C and the program call their types. */
    bool castType(int *out)
    {
        const char *save = p;
        Token       saved = t;
        CoreStrBuf  name;
        unsigned    levels = 0;
        bool        far = false, words = false;
        core_strbuf_init(&name);
        while (t.kind == T_NAME) {
            UIString word(t.start, t.length);
            bool     known = false;
            for (size_t i = 0; i < CORE_ARRAY_COUNT(TYPE_WORDS) && !known; i++) {
                known = word.equals(TYPE_WORDS[i]);
            }
            for (int i = 0; types != NULL && !known && i < types->typeCount(); i++) {
                known = word.equals(types->type(i).name);
            }
            if (word.equals("far") || word.equals("huge") || word.equals("near")) {
                far = !word.equals("near");
            } else if (!known && !(words && core_strbuf_view(&name).len > 0 &&
                                   (strncmp(name.data, "struct", 6) == 0 ||
                                    strncmp(name.data, "union", 5) == 0 ||
                                    strncmp(name.data, "enum", 4) == 0))) {
                break;
            } else {
                core_strbuf_append_fmt(&name, "%s%s", name.len ? " " : "", word.cStr());
                words = true;
            }
            next();
        }
        while (words && is("*")) {
            levels++;
            next();
        }
        if (!words || !is(")")) {
            p = save;
            t = saved;
            core_strbuf_fini(&name);
            return false;
        }
        next();
        int n = node(IDE_EXPR_CAST, -1, -1);
        IDEExprNode &c = *const_cast<IDEExprNode *>(&e.node(n));
        c.name.set(core_strbuf_cstr(&name));
        c.levels = levels;
        c.far = far;
        core_strbuf_fini(&name);
        *out = n;
        return true;
    }

    int primary()
    {
        int n;
        switch (t.kind) {
        case T_NUMBER: {
            Token number = t;
            next();
            if (is(":")) {   /* seg:off */
                uint64_t segment, offset;
                next();
                if (t.kind != T_NUMBER || !hexOf(number.start, number.length, &segment) ||
                    !hexOf(t.start, t.length, &offset) || segment > 0xFFFF) {
                    fail("a far address is segment:offset in hex");
                    return -1;
                }
                next();
                n = node(IDE_EXPR_FAR, -1, -1);
                const_cast<IDEExprNode &>(e.node(n)).segment = (uint32_t)segment;
                const_cast<IDEExprNode &>(e.node(n)).number = offset;
                return n;
            }
            n = node(IDE_EXPR_NUMBER, -1, -1);
            const_cast<IDEExprNode &>(e.node(n)).number = number.number;
            return n;
        }
        case T_REAL:
            n = node(IDE_EXPR_REAL, -1, -1);
            const_cast<IDEExprNode &>(e.node(n)).real = t.real;
            next();
            return n;
        case T_NAME:
        case T_REGISTER:
            n = node(t.kind == T_NAME ? IDE_EXPR_NAME : IDE_EXPR_REGISTER, -1, -1);
            const_cast<IDEExprNode &>(e.node(n)).name.set(t.start, t.length);
            next();
            return n;
        default:
            break;
        }
        if (is("(")) {
            next();
            n = expression(0);
            if (!is(")")) {
                fail("a ')' is missing");
                return -1;
            }
            next();
            return n;
        }
        fail(t.kind == T_END ? "the expression ends too soon" : "unexpected text");
        return -1;
    }

    int postfix()
    {
        int n = primary();
        while (!failed) {
            if (is("[")) {
                next();
                int index = expression(0);
                if (!is("]")) {
                    fail("a ']' is missing");
                    return -1;
                }
                next();
                n = node(IDE_EXPR_INDEX, n, index);
            } else if (is(".") || is("->")) {
                IDEExprOp op = is(".") ? IDE_EXPR_FIELD : IDE_EXPR_ARROW;
                next();
                if (t.kind != T_NAME) {
                    fail("a field's name is missing");
                    return -1;
                }
                n = node(op, n, -1);
                const_cast<IDEExprNode &>(e.node(n)).name.set(t.start, t.length);
                next();
            } else {
                break;
            }
        }
        return n;
    }

    int unary()
    {
        for (size_t i = 0; i < CORE_ARRAY_COUNT(UNARY); i++) {
            if (is(UNARY[i].text)) {
                next();
                int operand = unary();
                return node(UNARY[i].op, operand, -1);
            }
        }
        if (is("(")) {
            const char *save = p;
            Token       saved = t;
            int         cast;
            next();
            if (castType(&cast)) {
                const_cast<IDEExprNode &>(e.node(cast)).left = unary();
                return cast;
            }
            p = save;
            t = saved;
        }
        return postfix();
    }

    /* Binary operators of at least `precedence`, by precedence climbing. */
    int expression(int precedence)
    {
        int left = unary();
        for (;;) {
            size_t k = CORE_ARRAY_COUNT(BINARY);
            for (size_t i = 0; i < CORE_ARRAY_COUNT(BINARY) && k == CORE_ARRAY_COUNT(BINARY);
                 i++) {
                k = is(BINARY[i].text) && BINARY[i].precedence >= precedence
                        ? i : CORE_ARRAY_COUNT(BINARY);
            }
            if (failed || k == CORE_ARRAY_COUNT(BINARY)) {
                return left;
            }
            next();
            int right = expression(BINARY[k].precedence + 1);
            left = node(BINARY[k].op, left, right);
        }
    }
};

/* ---- The tree ---------------------------------------------------------------------------- */

IDEExpression::IDEExpression() : _root(-1)
{
    core_array_init(&_nodes, sizeof(IDEExprNode *));
}

IDEExpression::~IDEExpression()
{
    clear();
    core_array_fini(&_nodes);
}

void IDEExpression::clear()
{
    for (size_t i = 0; i < _nodes.count; i++) {
        delete *CORE_ARRAY_AT(&_nodes, IDEExprNode *, i);
    }
    core_array_clear(&_nodes);
    _root = -1;
}

const IDEExprNode &IDEExpression::node(int i) const
{
    return **CORE_ARRAY_AT(&_nodes, IDEExprNode *, (size_t)i);
}

int IDEExpression::add(IDEExprOp op, int left, int right)
{
    IDEExprNode *n = new IDEExprNode;
    n->op = op;
    n->left = left;
    n->right = right;
    n->number = 0;
    n->segment = 0;
    n->real = 0;
    n->levels = 0;
    n->far = false;
    core_array_append(&_nodes, &n);
    return (int)_nodes.count - 1;
}

bool IDEExpression::parse(const char *text, const IDEVariables *types, UIString *why)
{
    UIString ignored;
    Parser   p = { *this, types, text, Token(), why != NULL ? why : &ignored, false };
    clear();
    p.next();
    _root = p.expression(0);
    if (!p.failed && p.t.kind != T_END) {
        p.fail(p.t.kind == T_BAD ? "unexpected text" : "an operator is missing");
    }
    if (p.failed) {
        clear();
    }
    return !p.failed;
}

/* ---- Values ------------------------------------------------------------------------------- */

static void noValue(IDEExprValue *v)
{
    memset(v, 0, sizeof(*v));
    v->kind = IDEExprValue::NONE;
    v->type = -1;
    v->reg = -1;
}

/* Bytes of a near pointer: a data pointer of the space the CPU runs in. */
static unsigned nearSize(const IDEFrames &frames)
{
    const RdpDescription *d = frames.session()->description();
    unsigned              space = frames.session()->position().space;
    return d != NULL && space < d->space_count && d->spaces[space].offset_bits > 16 ? 4 : 2;
}

bool IDEExpression::load(const IDEFrames &frames, IDEExprValue *v)
{
    const IDEVariables &vars = frames.session()->symbols().variables();
    if (v->kind != IDEExprValue::OBJECT || v->hasBytes) {
        return true;
    }
    unsigned size = vars.type(v->type).size;
    if (!v->inMemory || size > sizeof(v->bytes)) {
        return false;
    }
    RdpRead r;
    uint8_t storage[16];
    r.at = v->at;
    r.size = size;
    r.out = storage;
    r.ok = false;
    if (rdp_client_read(frames.session()->client(), &r, 1, NULL) != CORE_STATUS_OK || !r.ok) {
        return false;
    }
    if (v->bitSize > 0) {
        IDEField f = { "", v->type, 0, v->bitSize, v->bitOffset };
        vars.fieldBytes(f, storage, size, v->bytes);
    } else {
        memcpy(v->bytes, storage, size);
    }
    v->hasBytes = true;
    return true;
}

struct IDEExpression::Evaluator {
    const IDEExpression &e;
    const IDEFrames     &frames;
    int                  frame;
    const IDEVariables  &vars;
    UIString            *why;

    bool fail(const char *text)
    {
        why->set(text);
        return false;
    }
    const IDEDebugSession &session() const { return *frames.session(); }

    /* ---- Names ---- */

    bool variable(const IDEVariable &v, IDEExprValue *out)
    {
        IDEValuePlace place;
        noValue(out);
        frames.place(v, frame, &place);
        out->kind = IDEExprValue::OBJECT;
        out->type = v.type;
        switch (place.kind) {
        case IDE_PLACE_MEMORY:
            out->inMemory = true;
            out->at = place.at;
            return true;
        case IDE_PLACE_BYTES:
            memcpy(out->bytes, place.bytes, place.size);
            out->hasBytes = true;
            frames.registerSlot(v.reg, (unsigned *)&out->reg, &out->regBit, &out->regWidth);
            return true;
        default:
            return fail(place.note);
        }
    }

    bool registerNamed(const char *name, IDEExprValue *out)
    {
        unsigned reg, bit, width;
        if (!frames.registerSlot(name, &reg, &bit, &width)) {
            return false;
        }
        noValue(out);
        out->kind = IDEExprValue::NUMBER;
        out->isUnsigned = true;
        out->number = (int64_t)rdp_register_bits(frames.registers(), reg, bit, width);
        out->reg = (int)reg;
        out->regBit = bit;
        out->regWidth = width;
        return true;
    }

    bool name(const IDEExprNode &n, IDEExprValue *out)
    {
        const char *text = n.name.cStr();
        const IDEFrame &f = frames.frame(frame);
        for (int s = f.scope; s >= 0; s = vars.scope(s).parent) {   /* innermost first */
            const IDEScope &scope = vars.scope(s);
            for (int i = scope.count - 1; i >= 0; i--) {
                if (strcmp(vars.local(scope.first + i).name, text) == 0) {
                    return variable(vars.local(scope.first + i), out);
                }
            }
        }
        for (int i = 0; i < vars.globalCount(); i++) {
            if (strcmp(vars.global(i).name, text) == 0) {
                return variable(vars.global(i), out);
            }
        }
        for (int t = 0; t < vars.typeCount(); t++) {   /* enum constants */
            const IDEType &type = vars.type(t);
            for (int i = 0; type.kind == IDE_TYPE_ENUM && i < type.members; i++) {
                if (strcmp(vars.value(type.first + i).name, text) == 0) {
                    noValue(out);
                    out->kind = IDEExprValue::NUMBER;
                    out->number = vars.value(type.first + i).value;
                    return true;
                }
            }
        }
        if (registerNamed(text, out)) {
            return true;
        }
        const IDESymbol *symbol = session().symbols().find(text);
        if (symbol != NULL) {   /* a symbol is its address */
            noValue(out);
            out->kind = IDEExprValue::POINTER;
            out->levels = 1;
            out->far = true;
            out->address = symbol->at;
            return true;
        }
        CoreStrBuf message;
        core_strbuf_init(&message);
        core_strbuf_append_fmt(&message, "'%s' is not known here", text);
        fail(core_strbuf_cstr(&message));
        core_strbuf_fini(&message);
        return false;
    }

    /* ---- Conversions ---- */

    /* What a near pointer's offset is in: DS's segment. */
    uint32_t dataSegment() const
    {
        uint64_t ds = 0;
        if (!frames.registerValue("ds", &ds)) {
            return session().position().segment;   /* flat */
        }
        return (uint32_t)ds;
    }

    /* An object as the value it holds: numbers, pointers; arrays as a pointer to their
     * first element. Structs stay objects. */
    bool scalar(IDEExprValue *v)
    {
        if (v->kind != IDEExprValue::OBJECT) {
            return true;
        }
        const IDEType &t = vars.type(v->type);
        if (t.kind == IDE_TYPE_ARRAY) {
            if (!v->inMemory) {
                return fail("an array kept in a register cannot be indexed");
            }
            IDEExprValue p;
            noValue(&p);
            p.kind = IDEExprValue::POINTER;
            p.type = t.element;
            p.levels = 1;
            p.far = v->at.segment != dataSegment();
            p.address = v->at;
            *v = p;
            return true;
        }
        if (t.kind == IDE_TYPE_STRUCT || t.kind == IDE_TYPE_VOID) {
            return true;
        }
        if (!load(frames, v)) {
            return fail("cannot be read");
        }
        IDEExprValue s;
        noValue(&s);
        s.reg = v->reg, s.regBit = v->regBit, s.regWidth = v->regWidth;
        uint64_t raw = ideBytesNumber(v->bytes, t.size, vars.bigEndian());
        switch (t.kind) {
        case IDE_TYPE_FLOAT: {
            CoreStrBuf b;
            core_strbuf_init(&b);
            uint8_t little[16];
            ideLittleBytes(v->bytes, t.size < sizeof little ? t.size : sizeof little,
                           vars.bigEndian(), little);
            ideFormatFloat(little, t.size, &b);
            s.kind = IDEExprValue::REAL;
            s.real = strtod(core_strbuf_cstr(&b), NULL);
            core_strbuf_fini(&b);
            break;
        }
        case IDE_TYPE_FIXED:
            s.kind = IDEExprValue::REAL;
            s.real = (double)(t.isSigned && t.size < 8 && (raw >> (t.size * 8 - 1) & 1)
                                  ? (int64_t)(raw - ((uint64_t)1 << (t.size * 8)))
                                  : (int64_t)raw) / 256.0;
            break;
        case IDE_TYPE_POINTER: {
            s.kind = IDEExprValue::POINTER;
            s.type = t.element;
            s.levels = 1;
            s.far = t.far;
            if (!frames.pointee(t, v->bytes, &s.address)) {   /* null */
                s.address = session().position();
                s.address.segment = t.far ? 0 : dataSegment();
                s.address.offset = 0;
            }
            if (vars.type(t.element).kind == IDE_TYPE_POINTER) {   /* T ** */
                const IDEType &inner = vars.type(t.element);
                s.type = inner.element;
                s.levels = 2;
                s.far = t.far;
            }
            break;
        }
        default:
            s.kind = IDEExprValue::NUMBER;
            s.isUnsigned = !t.isSigned;
            s.number = t.isSigned && t.size < 8 && (raw >> (t.size * 8 - 1) & 1)
                           ? (int64_t)(raw - ((uint64_t)1 << (t.size * 8)))
                           : (int64_t)raw;
            break;
        }
        *v = s;
        return true;
    }

    bool number(IDEExprValue *v, int64_t *out)
    {
        if (!scalar(v)) {
            return false;
        }
        switch (v->kind) {
        case IDEExprValue::NUMBER:  *out = v->number; return true;
        case IDEExprValue::REAL:    *out = (int64_t)v->real; return true;
        case IDEExprValue::POINTER: *out = (int64_t)v->address.offset; return true;
        default:                    return fail("not a number");
        }
    }

    bool truth(IDEExprValue *v, bool *out)
    {
        if (!scalar(v)) {
            return false;
        }
        switch (v->kind) {
        case IDEExprValue::NUMBER:  *out = v->number != 0; return true;
        case IDEExprValue::REAL:    *out = v->real != 0; return true;
        case IDEExprValue::POINTER:
            *out = v->address.offset != 0 || (v->far && v->address.segment != 0);
            return true;
        default:                    return fail("not a value that is true or false");
        }
    }

    /* Bytes of what a pointer points at, one step: the type's, or a pointer's. */
    unsigned stride(const IDEExprValue &p)
    {
        if (p.levels > 1) {
            return p.far ? 4 : nearSize(frames);
        }
        return p.type >= 0 && vars.type(p.type).size > 0 ? vars.type(p.type).size : 1;
    }

    /* *p */
    bool follow(const IDEExprValue &p, IDEExprValue *out)
    {
        if (p.kind != IDEExprValue::POINTER) {
            return fail("only a pointer can be followed");
        }
        noValue(out);
        if (p.levels > 1) {   /* a pointer read from memory */
            unsigned size = p.far ? 4 : nearSize(frames);
            RdpRead  r;
            uint8_t  bytes[8];
            r.at = p.address;
            r.size = size;
            r.out = bytes;
            r.ok = false;
            if (rdp_client_read(session().client(), &r, 1, NULL) != CORE_STATUS_OK || !r.ok) {
                return fail("cannot be read");
            }
            uint64_t value = ideBytesNumber(bytes, size, vars.bigEndian());
            out->kind = IDEExprValue::POINTER;
            out->type = p.type;
            out->levels = p.levels - 1;
            out->far = p.far;
            out->address = p.address;
            out->address.segment = p.far ? (uint32_t)(value >> 16) : dataSegment();
            out->address.offset = p.far ? (value & 0xFFFF) : value;
            return true;
        }
        if (p.type < 0 || vars.type(p.type).size == 0) {
            return fail("a void pointer cannot be followed");
        }
        out->kind = IDEExprValue::OBJECT;
        out->type = p.type;
        out->inMemory = true;
        out->at = p.address;
        return true;
    }

    bool field(IDEExprValue *s, const char *name, IDEExprValue *out)
    {
        if (s->kind != IDEExprValue::OBJECT || vars.type(s->type).kind != IDE_TYPE_STRUCT) {
            return fail("only a struct or a union has fields");
        }
        const IDEType &t = vars.type(s->type);
        for (int i = 0; i < t.members; i++) {
            const IDEField &f = vars.field(t.first + i);
            if (strcmp(f.name, name) != 0) {
                continue;
            }
            noValue(out);
            out->kind = IDEExprValue::OBJECT;
            out->type = f.type;
            if (s->inMemory) {
                out->inMemory = true;
                out->at = s->at;
                out->at.offset += f.offset;
                out->bitSize = f.bitSize;
                out->bitOffset = f.bitOffset;
            } else if (s->hasBytes && vars.fieldBytes(f, s->bytes, sizeof(s->bytes),
                                                       out->bytes)) {
                out->hasBytes = true;
            } else {
                return fail("cannot be read");
            }
            return true;
        }
        CoreStrBuf message;
        core_strbuf_init(&message);
        core_strbuf_append_fmt(&message, "%s has no field '%s'", t.name, name);
        fail(core_strbuf_cstr(&message));
        core_strbuf_fini(&message);
        return false;
    }

    bool indexed(IDEExprValue *base, IDEExprValue *at, IDEExprValue *out)
    {
        int64_t i;
        if (!number(at, &i)) {
            return false;
        }
        if (base->kind == IDEExprValue::OBJECT && vars.type(base->type).kind == IDE_TYPE_ARRAY &&
            !base->inMemory) {
            const IDEType &t = vars.type(base->type);
            unsigned size = vars.type(t.element).size;
            if (!base->hasBytes || i < 0 || (uint64_t)(i + 1) * size > sizeof(base->bytes)) {
                return fail("out of what can be read");
            }
            noValue(out);
            out->kind = IDEExprValue::OBJECT;
            out->type = t.element;
            memcpy(out->bytes, base->bytes + i * size, size);
            out->hasBytes = true;
            return true;
        }
        if (!scalar(base)) {
            return false;
        }
        if (base->kind != IDEExprValue::POINTER) {
            return fail("only an array or a pointer can be indexed");
        }
        IDEExprValue p = *base;
        p.address.offset += (uint64_t)(i * (int64_t)stride(p));
        return follow(p, out);
    }

    /* `n` as an object of type `type` (a cast to a type that is not a pointer). */
    bool convert(IDEExprValue *v, int type, IDEExprValue *out)
    {
        const IDEType &t = vars.type(type);
        if (!scalar(v)) {
            return false;
        }
        noValue(out);
        out->kind = IDEExprValue::OBJECT;
        out->type = type;
        out->hasBytes = true;
        if (t.size > sizeof(out->bytes)) {
            return fail("cannot be made that type");
        }
        if (t.kind == IDE_TYPE_FLOAT || t.kind == IDE_TYPE_FIXED) {
            double real = v->kind == IDEExprValue::REAL ? v->real : (double)v->number;
            return encodeReal(t, real, out->bytes);
        }
        int64_t n;
        if (!number(v, &n)) {
            return false;
        }
        ideNumberBytes((uint64_t)n, t.size, vars.bigEndian(), out->bytes);
        return true;
    }

    bool encodeReal(const IDEType &t, double real, uint8_t *bytes)
    {
        if (t.kind == IDE_TYPE_FIXED) {
            ideNumberBytes((uint64_t)(int64_t)floor(real * 256.0 + 0.5), t.size,
                           vars.bigEndian(), bytes);
        } else if (t.size == 4) {
            float f = (float)real;
            memcpy(bytes, &f, 4);
        } else if (t.size == 8) {
            memcpy(bytes, &real, 8);
        } else if (t.size == 10) {
            ideEncodeExtended(real, bytes);
        } else {
            return fail("a floating-point size this debugger does not know");
        }
        if (t.kind == IDE_TYPE_FLOAT && vars.bigEndian()) {   /* the host's order turned */
            uint8_t little[16];
            memcpy(little, bytes, t.size);
            ideLittleBytes(little, t.size, true, bytes);
        }
        return true;
    }

    /* The type a cast names: the program's (its name, or C's long one for a short one). */
    int typeNamed(const char *name)
    {
        static const struct {
            const char *shorter, *longer;
        } SAME[] = {
            { "unsigned", "unsigned int" }, { "signed", "int" }, { "signed int", "int" },
            { "long int", "long" }, { "short int", "short" }, { "unsigned long int",
                                                                "unsigned long" },
        };
        for (int i = 0; i < vars.typeCount(); i++) {
            if (strcmp(vars.type(i).name, name) == 0) {
                return i;
            }
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(SAME); k++) {
            if (strcmp(SAME[k].shorter, name) == 0) {
                return typeNamed(SAME[k].longer);
            }
        }
        return -1;
    }

    bool cast(const IDEExprNode &n, IDEExprValue *operand, IDEExprValue *out)
    {
        int type = typeNamed(n.name.cStr());
        bool isVoid = n.name.equals("void");
        if (type < 0 && !isVoid) {
            CoreStrBuf message;
            core_strbuf_init(&message);
            core_strbuf_append_fmt(&message, "the program has no type '%s'", n.name.cStr());
            fail(core_strbuf_cstr(&message));
            core_strbuf_fini(&message);
            return false;
        }
        if (n.levels == 0) {
            if (isVoid) {
                return fail("a value cannot be made void");
            }
            return convert(operand, type, out);
        }
        if (!scalar(operand)) {
            return false;
        }
        noValue(out);
        out->kind = IDEExprValue::POINTER;
        out->type = type;
        out->levels = n.levels;
        out->far = n.far;
        if (operand->kind == IDEExprValue::POINTER) {
            out->address = operand->address;
            return true;
        }
        int64_t value;
        if (!number(operand, &value)) {
            return false;
        }
        out->address = session().position();
        out->address.segment = n.far ? (uint32_t)((uint64_t)value >> 16 & 0xFFFF)
                                     : dataSegment();
        out->address.offset = n.far ? ((uint64_t)value & 0xFFFF) : (uint64_t)value;
        return true;
    }

    /* ---- Operators ---- */

    bool arithmetic(IDEExprOp op, IDEExprValue *a, IDEExprValue *b, IDEExprValue *out)
    {
        if (!scalar(a) || !scalar(b)) {
            return false;
        }
        noValue(out);
        bool pa = a->kind == IDEExprValue::POINTER, pb = b->kind == IDEExprValue::POINTER;
        if ((pa || pb) && (op == IDE_EXPR_ADD || op == IDE_EXPR_SUB)) {
            if (pa && pb && op == IDE_EXPR_SUB) {
                out->kind = IDEExprValue::NUMBER;
                out->number = ((int64_t)a->address.offset - (int64_t)b->address.offset) /
                              (int64_t)stride(*a);
                return true;
            }
            IDEExprValue *p = pa ? a : b, *n = pa ? b : a;
            int64_t       k;
            if (pa && pb) {
                return fail("two pointers cannot be added");
            }
            if (!number(n, &k)) {
                return false;
            }
            *out = *p;
            out->address.offset += (uint64_t)((op == IDE_EXPR_SUB ? -k : k) *
                                              (int64_t)stride(*p));
            return true;
        }
        if (pa || pb) {   /* comparisons of pointers: segment, then offset */
            uint64_t x = pa ? ((uint64_t)a->address.segment << 32 | a->address.offset)
                            : (uint64_t)a->number;
            uint64_t y = pb ? ((uint64_t)b->address.segment << 32 | b->address.offset)
                            : (uint64_t)b->number;
            if (!pa || !pb) {   /* against a number (0 for NULL): the offsets */
                x = pa ? a->address.offset : x;
                y = pb ? b->address.offset : y;
            }
            return compare(op, x < y ? -1 : x > y, out);
        }
        if (a->kind == IDEExprValue::REAL || b->kind == IDEExprValue::REAL) {
            double x = a->kind == IDEExprValue::REAL ? a->real : (double)a->number;
            double y = b->kind == IDEExprValue::REAL ? b->real : (double)b->number;
            out->kind = IDEExprValue::REAL;
            switch (op) {
            case IDE_EXPR_ADD: out->real = x + y; return true;
            case IDE_EXPR_SUB: out->real = x - y; return true;
            case IDE_EXPR_MUL: out->real = x * y; return true;
            case IDE_EXPR_DIV:
                if (y == 0) {
                    return fail("division by zero");
                }
                out->real = x / y;
                return true;
            default:
                if (op >= IDE_EXPR_LT && op <= IDE_EXPR_NE) {
                    return compare(op, x < y ? -1 : x > y, out);
                }
                return fail("not an operator of floating-point numbers");
            }
        }
        bool     u = a->isUnsigned || b->isUnsigned;
        int64_t  x = a->number, y = b->number;
        uint64_t ux = (uint64_t)x, uy = (uint64_t)y;
        out->kind = IDEExprValue::NUMBER;
        out->isUnsigned = u;
        switch (op) {
        case IDE_EXPR_ADD: out->number = (int64_t)(ux + uy); return true;
        case IDE_EXPR_SUB: out->number = (int64_t)(ux - uy); return true;
        case IDE_EXPR_MUL: out->number = (int64_t)(ux * uy); return true;
        case IDE_EXPR_DIV:
        case IDE_EXPR_MOD:
            if (y == 0) {
                return fail("division by zero");
            }
            out->number = op == IDE_EXPR_DIV ? (u ? (int64_t)(ux / uy) : x / y)
                                             : (u ? (int64_t)(ux % uy) : x % y);
            return true;
        case IDE_EXPR_SHL: out->number = (int64_t)(ux << (uy & 63)); return true;
        case IDE_EXPR_SHR: out->number = u ? (int64_t)(ux >> (uy & 63)) : x >> (uy & 63);
                           return true;
        case IDE_EXPR_AND: out->number = x & y; return true;
        case IDE_EXPR_XOR: out->number = x ^ y; return true;
        case IDE_EXPR_OR:  out->number = x | y; return true;
        default:
            return compare(op, u ? (ux < uy ? -1 : ux > uy) : (x < y ? -1 : x > y), out);
        }
    }

    bool compare(IDEExprOp op, int order, IDEExprValue *out)
    {
        static const struct {
            IDEExprOp op;
            bool      less, equal, greater;
        } RESULTS[] = {
            { IDE_EXPR_LT, true, false, false }, { IDE_EXPR_LE, true, true, false },
            { IDE_EXPR_GT, false, false, true }, { IDE_EXPR_GE, false, true, true },
            { IDE_EXPR_EQ, false, true, false }, { IDE_EXPR_NE, true, false, true },
        };
        for (size_t i = 0; i < CORE_ARRAY_COUNT(RESULTS); i++) {
            if (RESULTS[i].op == op) {
                noValue(out);
                out->kind = IDEExprValue::NUMBER;
                out->number = order < 0 ? RESULTS[i].less : order > 0 ? RESULTS[i].greater
                                                                      : RESULTS[i].equal;
                return true;
            }
        }
        return fail("not an operator of pointers");
    }

    bool unaryOp(IDEExprOp op, IDEExprValue *a, IDEExprValue *out)
    {
        bool t;
        if (op == IDE_EXPR_NOT) {
            if (!truth(a, &t)) {
                return false;
            }
            noValue(out);
            out->kind = IDEExprValue::NUMBER;
            out->number = !t;
            return true;
        }
        if (!scalar(a)) {
            return false;
        }
        *out = *a;
        out->reg = -1;
        if (a->kind == IDEExprValue::REAL && op == IDE_EXPR_NEGATE) {
            out->real = -a->real;
            return true;
        }
        if (a->kind != IDEExprValue::NUMBER) {
            return fail("not a number");
        }
        out->number = op == IDE_EXPR_NEGATE ? (int64_t)(0 - (uint64_t)a->number) : ~a->number;
        return true;
    }

    bool eval(int index, IDEExprValue *out)
    {
        const IDEExprNode &n = e.node(index);
        IDEExprValue       a, b;
        noValue(out);
        switch (n.op) {
        case IDE_EXPR_NUMBER:
            out->kind = IDEExprValue::NUMBER;
            out->number = (int64_t)n.number;
            return true;
        case IDE_EXPR_REAL:
            out->kind = IDEExprValue::REAL;
            out->real = n.real;
            return true;
        case IDE_EXPR_FAR:
            out->kind = IDEExprValue::POINTER;
            out->levels = 1;
            out->far = true;
            out->address = session().position();
            out->address.segment = n.segment;
            out->address.offset = n.number;
            return true;
        case IDE_EXPR_NAME:
            return name(n, out);
        case IDE_EXPR_REGISTER:
            if (!registerNamed(n.name.cStr(), out)) {
                return fail("the target has no such register");
            }
            return true;
        case IDE_EXPR_FIELD:
            return eval(n.left, &a) && field(&a, n.name.cStr(), out);
        case IDE_EXPR_ARROW:
            return eval(n.left, &a) && scalar(&a) && follow(a, &b) &&
                   field(&b, n.name.cStr(), out);
        case IDE_EXPR_INDEX:
            return eval(n.left, &a) && eval(n.right, &b) && indexed(&a, &b, out);
        case IDE_EXPR_DEREF:
            return eval(n.left, &a) && scalar(&a) && follow(a, out);
        case IDE_EXPR_ADDRESS:
            if (!eval(n.left, &a)) {
                return false;
            }
            if (a.kind != IDEExprValue::OBJECT || !a.inMemory || a.bitSize > 0) {
                return fail("only what is in memory has an address");
            }
            out->kind = IDEExprValue::POINTER;
            out->type = a.type;
            out->levels = 1;
            out->far = a.at.segment != dataSegment();
            out->address = a.at;
            return true;
        case IDE_EXPR_NEGATE:
        case IDE_EXPR_NOT:
        case IDE_EXPR_COMPLEMENT:
            return eval(n.left, &a) && unaryOp(n.op, &a, out);
        case IDE_EXPR_CAST:
            return eval(n.left, &a) && cast(n, &a, out);
        case IDE_EXPR_LOGICAL_AND:
        case IDE_EXPR_LOGICAL_OR: {
            bool x, y = false;
            if (!eval(n.left, &a) || !truth(&a, &x)) {
                return false;
            }
            if (x == (n.op == IDE_EXPR_LOGICAL_AND) && (!eval(n.right, &b) || !truth(&b, &y))) {
                return false;
            }
            out->kind = IDEExprValue::NUMBER;
            out->number = n.op == IDE_EXPR_LOGICAL_AND ? x && y : x || y;
            return true;
        }
        default:
            return eval(n.left, &a) && eval(n.right, &b) && arithmetic(n.op, &a, &b, out);
        }
    }
};

bool IDEExpression::evaluate(const IDEFrames &frames, int frame, IDEExprValue *out,
                             UIString *why) const
{
    UIString ignored;
    noValue(out);
    if (_root < 0 || frames.session() == NULL || frame < 0 || frame >= frames.count()) {
        (why != NULL ? why : &ignored)->set("the program is not stopped");
        return false;
    }
    Evaluator ev = { *this, frames, frame, frames.session()->symbols().variables(),
                     why != NULL ? why : &ignored };
    return ev.eval(_root, out);
}

/* ---- Assigning ------------------------------------------------------------------------------ */

bool IDEExpression::evaluateNumber(const IDEFrames &frames, int frame, int64_t *out,
                                   UIString *why) const
{
    UIString     ignored;
    UIString    *reason = why != NULL ? why : &ignored;
    IDEExprValue v;
    if (!evaluate(frames, frame, &v, reason)) {
        return false;
    }
    Evaluator ev = { *this, frames, frame, frames.session()->symbols().variables(), reason };
    return ev.number(&v, out);
}

bool IDEExpression::assign(const IDEFrames &frames, int frame, const char *text,
                           UIString *why) const
{
    UIString      ignored;
    UIString     *reason = why != NULL ? why : &ignored;
    IDEExprValue  target, value;
    IDEExpression source;
    if (!evaluate(frames, frame, &target, reason)) {
        return false;
    }
    if (!source.parse(text, &frames.session()->symbols().variables(), reason) ||
        !source.evaluate(frames, frame, &value, reason)) {
        return false;
    }
    IDEDebugSession    &session = *frames.session();
    const IDEVariables &vars = session.symbols().variables();
    Evaluator ev = { *this, frames, frame, vars, reason };
    bool      big = vars.bigEndian();
    uint8_t   bytes[16];
    unsigned  size;
    if (target.kind == IDEExprValue::OBJECT) {
        const IDEType &t = vars.type(target.type);
        IDEExprValue   made;
        size = t.size;
        if (t.kind == IDE_TYPE_STRUCT || t.kind == IDE_TYPE_ARRAY || size > sizeof(bytes)) {
            reason->set("a struct or an array is set a part at a time");
            return false;
        }
        if (t.kind == IDE_TYPE_POINTER) {
            int64_t n;
            if (!ev.scalar(&value)) {
                return false;
            }
            if (value.kind == IDEExprValue::POINTER) {
                n = (int64_t)(t.far ? ((uint64_t)value.address.segment << 16 |
                                       (value.address.offset & 0xFFFF))
                                    : value.address.offset);
            } else if (!ev.number(&value, &n)) {
                return false;
            }
            ideNumberBytes((uint64_t)n, size, big, bytes);
        } else if (!ev.convert(&value, target.type, &made)) {
            return false;
        } else {
            memcpy(bytes, made.bytes, size);
        }
    } else if (target.kind == IDEExprValue::NUMBER && target.reg >= 0) {
        int64_t n;
        if (!ev.number(&value, &n)) {
            return false;
        }
        size = (target.regWidth + 7) / 8;
        ideNumberBytes((uint64_t)n, size, big, bytes);
    } else {
        reason->set("only a variable, a part of one or a register can be set");
        return false;
    }
    if (target.reg >= 0) {   /* a register, or its bits */
        uint64_t full = rdp_value_u64(&frames.registers()[target.reg]);
        uint64_t mask = ideWidthMask(target.regWidth) << target.regBit;
        uint64_t part = ideBytesNumber(bytes, size, big) & ideWidthMask(target.regWidth);
        return session.setRegister((unsigned)target.reg,
                                   rdp_value_of((full & ~mask) | part << target.regBit), reason);
    }
    if (!target.inMemory) {
        reason->set("cannot be set");
        return false;
    }
    if (target.bitSize > 0) {   /* a bit field: its bits in the bytes it shares */
        RdpRead r;
        uint8_t storage[16];
        r.at = target.at;
        r.size = size;
        r.out = storage;
        r.ok = false;
        if (rdp_client_read(session.client(), &r, 1, NULL) != CORE_STATUS_OK || !r.ok) {
            reason->set("cannot be read");
            return false;
        }
        uint64_t mask = ideWidthMask(target.bitSize) << target.bitOffset;
        uint64_t word = (ideBytesNumber(storage, size, big) & ~mask) |
                        (ideBytesNumber(bytes, size, big) << target.bitOffset & mask);
        ideNumberBytes(word, size, big, bytes);
    }
    CoreError err;
    core_error_clear(&err);
    if (rdp_client_write(session.client(), &target.at, bytes, size, &err) != CORE_STATUS_OK) {
        reason->set(err.message);
        return false;
    }
    return true;
}

/* ---- Compiling for the emulator ------------------------------------------------------------- */

/* What a compiled node left on the stack: an object's address, a number, or a pointer (an
 * address as rdp_cond.h writes them: the segment in the high half). */
struct CompiledValue {
    enum Kind { ADDRESS, NUMBER, POINTER } kind;
    int      type;           /* ADDRESS: the object's; POINTER: what it points at (-1: void) */
    unsigned levels;         /* POINTER */
    bool     far;            /* POINTER */
    bool     isSigned;       /* NUMBER */
    uint8_t  bitSize, bitOffset;   /* ADDRESS of a bit field */
};

struct IDEExpression::Compiler {
    const IDEExpression  &e;
    const IDEVariables   &vars;
    const RdpDescription *d;
    int                   scope;
    unsigned              space;
    CoreArray            *code;
    UIString             *why;

    bool fail(const char *text)
    {
        why->set(text);
        return false;
    }
    void byte(unsigned b)
    {
        uint8_t v = (uint8_t)b;
        core_array_append(code, &v);
    }
    void op(RdpOp o) { byte(o); }
    /* LOAD's byte order: the target's. */
    unsigned order() const { return vars.bigEndian() ? RDP_LOAD_BIG : 0; }
    void constant(int64_t v)
    {
        op(RDP_OP_CONST);
        for (unsigned i = 0; i < 8; i++) {
            byte((unsigned)((uint64_t)v >> (8 * i)) & 0xFF);
        }
    }
    bool reg(const char *name)
    {
        unsigned r, bit, width;
        if (!ideRegisterSlot(d, name, &r, &bit, &width)) {
            CoreStrBuf message;
            core_strbuf_init(&message);
            core_strbuf_append_fmt(&message, "the target has no register %s", name);
            fail(core_strbuf_cstr(&message));
            core_strbuf_fini(&message);
            return false;
        }
        op(RDP_OP_REG), byte(r), byte(bit), byte(width);
        return true;
    }
    /* segment register `segment` and the offset on the stack made an address */
    bool address(const char *segment)
    {
        if (segment == NULL) {
            return true;   /* flat: segment 0 */
        }
        if (!reg(segment)) {
            return false;
        }
        constant(32), op(RDP_OP_SHL), op(RDP_OP_OR);
        return true;
    }
    unsigned nearSize() const
    {
        return d != NULL && space < d->space_count && d->spaces[space].offset_bits > 16 ? 4 : 2;
    }
    const char *dataSegment() const
    {
        unsigned r, b, w;
        return ideRegisterSlot(d, "ds", &r, &b, &w) ? "ds" : NULL;
    }

    bool variable(const IDEVariable &v, CompiledValue *out)
    {
        const IDEType &t = vars.type(v.type);
        memset(out, 0, sizeof(*out));
        out->type = v.type;
        if (v.gone) {
            return fail("optimized out");
        }
        switch (v.where) {
        case IDE_IN_MEMORY:
            constant((int64_t)((uint64_t)v.at.segment << 32 | (v.at.offset & 0xFFFFFFFFu)));
            out->kind = CompiledValue::ADDRESS;
            return true;
        case IDE_IN_FRAME: {
            const IDEScope &fn = vars.scope(vars.functionOf(scope));
            if (fn.frameRegister == NULL) {
                return fail("its function has no frame");
            }
            unsigned bits = d != NULL && space < d->space_count ? d->spaces[space].offset_bits
                                                                 : 32;
            if (!reg(fn.frameRegister)) {
                return false;
            }
            if (v.baseIndirect) {   /* the frame base saved in the frame */
                constant(v.baseAt), op(RDP_OP_ADD), op(RDP_OP_ZEXT), byte(bits);
                if (!address(fn.frameSegment)) {
                    return false;
                }
                op(RDP_OP_LOAD), byte(space), byte(fn.slot), byte(order());
            }
            constant(v.frameOffset), op(RDP_OP_ADD), op(RDP_OP_ZEXT);
            byte(bits);
            out->kind = CompiledValue::ADDRESS;
            return address(fn.frameSegment);
        }
        case IDE_IN_REGISTER:
            out->kind = CompiledValue::NUMBER;
            out->isSigned = t.isSigned;
            if (!reg(v.reg)) {
                return false;
            }
            if (t.isSigned && t.size < 8) {
                op(RDP_OP_SEXT), byte(t.size * 8);
            }
            return true;
        }
        return false;
    }

    bool name(const IDEExprNode &n, CompiledValue *out)
    {
        const char *text = n.name.cStr();
        for (int s = scope; s >= 0; s = vars.scope(s).parent) {
            const IDEScope &sc = vars.scope(s);
            for (int i = sc.count - 1; i >= 0; i--) {
                if (strcmp(vars.local(sc.first + i).name, text) == 0) {
                    return variable(vars.local(sc.first + i), out);
                }
            }
        }
        for (int i = 0; i < vars.globalCount(); i++) {
            if (strcmp(vars.global(i).name, text) == 0) {
                return variable(vars.global(i), out);
            }
        }
        for (int t = 0; t < vars.typeCount(); t++) {
            const IDEType &type = vars.type(t);
            for (int i = 0; type.kind == IDE_TYPE_ENUM && i < type.members; i++) {
                if (strcmp(vars.value(type.first + i).name, text) == 0) {
                    memset(out, 0, sizeof(*out));
                    out->kind = CompiledValue::NUMBER;
                    out->isSigned = true;
                    constant(vars.value(type.first + i).value);
                    return true;
                }
            }
        }
        unsigned r, b, w;
        if (ideRegisterSlot(d, text, &r, &b, &w)) {
            memset(out, 0, sizeof(*out));
            out->kind = CompiledValue::NUMBER;
            return reg(text);
        }
        CoreStrBuf message;
        core_strbuf_init(&message);
        core_strbuf_append_fmt(&message, "'%s' is not known there", text);
        fail(core_strbuf_cstr(&message));
        core_strbuf_fini(&message);
        return false;
    }

    /* An object made its value: numbers loaded, pointers loaded as addresses, arrays as the
     * address of their first element. */
    bool value(CompiledValue *v)
    {
        if (v->kind != CompiledValue::ADDRESS) {
            return true;
        }
        const IDEType &t = vars.type(v->type);
        switch (t.kind) {
        case IDE_TYPE_ARRAY:
            v->kind = CompiledValue::POINTER;
            v->type = t.element;
            v->levels = 1;
            v->far = true;
            return true;
        case IDE_TYPE_STRUCT: return fail("a struct is compared a field at a time");
        case IDE_TYPE_FLOAT:
        case IDE_TYPE_FIXED:  return fail("floating point cannot be in a condition");
        case IDE_TYPE_VOID:   return fail("void has no value");
        default:              break;
        }
        bool bits = v->bitSize > 0;
        op(RDP_OP_LOAD), byte(space), byte(t.size),
            byte(order() | (t.isSigned && !bits ? RDP_LOAD_SIGNED : 0));
        if (bits) {
            constant(v->bitOffset), op(RDP_OP_USHR);
            op(t.isSigned ? RDP_OP_SEXT : RDP_OP_ZEXT), byte(v->bitSize);
        }
        if (t.kind == IDE_TYPE_POINTER) {
            if (t.far) {   /* seg:off as an address */
                op(RDP_OP_DUP), constant(16), op(RDP_OP_USHR), constant(32), op(RDP_OP_SHL);
                op(RDP_OP_SWAP), constant(0xFFFF), op(RDP_OP_AND), op(RDP_OP_OR);
            } else if (!address(t.segment)) {
                return false;
            }
            v->kind = CompiledValue::POINTER;
            v->levels = 1;
            v->far = t.far;
            v->type = t.element;
            if (t.element >= 0 && vars.type(t.element).kind == IDE_TYPE_POINTER) {
                v->type = vars.type(t.element).element;
                v->levels = 2;
            }
            return true;
        }
        v->kind = CompiledValue::NUMBER;
        v->isSigned = t.isSigned;
        return true;
    }

    unsigned stride(const CompiledValue &p) const
    {
        if (p.levels > 1) {
            return p.far ? 4 : nearSize();
        }
        return p.type >= 0 && vars.type(p.type).size > 0 ? vars.type(p.type).size : 1;
    }

    /* *p */
    bool follow(CompiledValue *p)
    {
        if (p->kind != CompiledValue::POINTER) {
            return fail("only a pointer can be followed");
        }
        if (p->levels > 1) {
            op(RDP_OP_LOAD), byte(space), byte(p->far ? 4 : nearSize()), byte(order());
            if (p->far) {
                op(RDP_OP_DUP), constant(16), op(RDP_OP_USHR), constant(32), op(RDP_OP_SHL);
                op(RDP_OP_SWAP), constant(0xFFFF), op(RDP_OP_AND), op(RDP_OP_OR);
            } else if (!address(dataSegment())) {
                return false;
            }
            p->levels--;
            return true;
        }
        if (p->type < 0) {
            return fail("a void pointer cannot be followed");
        }
        p->kind = CompiledValue::ADDRESS;
        p->bitSize = 0;
        return true;
    }

    bool field(CompiledValue *s, const char *name)
    {
        if (s->kind != CompiledValue::ADDRESS || vars.type(s->type).kind != IDE_TYPE_STRUCT) {
            return fail("only a struct or a union has fields");
        }
        const IDEType &t = vars.type(s->type);
        for (int i = 0; i < t.members; i++) {
            const IDEField &f = vars.field(t.first + i);
            if (strcmp(f.name, name) == 0) {
                constant(f.offset), op(RDP_OP_ADD);
                s->type = f.type;
                s->bitSize = f.bitSize;
                s->bitOffset = f.bitOffset;
                return true;
            }
        }
        return fail("no field of that name");
    }

    bool arithmetic(IDEExprOp o, CompiledValue *a, CompiledValue *b, CompiledValue *out)
    {
        static const struct {
            IDEExprOp e;
            RdpOp     s, u;
        } OPS[] = {
            { IDE_EXPR_MUL, RDP_OP_MUL, RDP_OP_MUL },   { IDE_EXPR_DIV, RDP_OP_DIV, RDP_OP_UDIV },
            { IDE_EXPR_MOD, RDP_OP_MOD, RDP_OP_UMOD },  { IDE_EXPR_ADD, RDP_OP_ADD, RDP_OP_ADD },
            { IDE_EXPR_SUB, RDP_OP_SUB, RDP_OP_SUB },   { IDE_EXPR_SHL, RDP_OP_SHL, RDP_OP_SHL },
            { IDE_EXPR_SHR, RDP_OP_SHR, RDP_OP_USHR },  { IDE_EXPR_LT, RDP_OP_LT, RDP_OP_ULT },
            { IDE_EXPR_LE, RDP_OP_LE, RDP_OP_ULE },     { IDE_EXPR_GT, RDP_OP_GT, RDP_OP_UGT },
            { IDE_EXPR_GE, RDP_OP_GE, RDP_OP_UGE },     { IDE_EXPR_EQ, RDP_OP_EQ, RDP_OP_EQ },
            { IDE_EXPR_NE, RDP_OP_NE, RDP_OP_NE },      { IDE_EXPR_AND, RDP_OP_AND, RDP_OP_AND },
            { IDE_EXPR_XOR, RDP_OP_XOR, RDP_OP_XOR },   { IDE_EXPR_OR, RDP_OP_OR, RDP_OP_OR },
            { IDE_EXPR_LOGICAL_AND, RDP_OP_LAND, RDP_OP_LAND },
            { IDE_EXPR_LOGICAL_OR, RDP_OP_LOR, RDP_OP_LOR },
        };
        bool pa = a->kind == CompiledValue::POINTER, pb = b->kind == CompiledValue::POINTER;
        memset(out, 0, sizeof(*out));
        out->kind = CompiledValue::NUMBER;
        if ((pa || pb) && (o == IDE_EXPR_ADD || o == IDE_EXPR_SUB)) {
            if (pa && pb) {
                if (o == IDE_EXPR_ADD) {
                    return fail("two pointers cannot be added");
                }
                op(RDP_OP_SUB), constant(stride(*a)), op(RDP_OP_DIV);
                out->isSigned = true;
                return true;
            }
            if (pb) {   /* n + p: p's stride on n, which is below p */
                op(RDP_OP_SWAP);
            }
            constant(stride(pa ? *a : *b)), op(RDP_OP_MUL), op(o == IDE_EXPR_SUB ? RDP_OP_SUB
                                                                                : RDP_OP_ADD);
            *out = pa ? *a : *b;
            return true;
        }
        if (pa != pb && o >= IDE_EXPR_LT && o <= IDE_EXPR_NE) {   /* against 0: offsets */
            if (pa) {
                op(RDP_OP_SWAP), op(RDP_OP_ZEXT), byte(32), op(RDP_OP_SWAP);
            } else {
                op(RDP_OP_ZEXT), byte(32);
            }
        }
        bool u = pa || pb || !(a->kind == CompiledValue::NUMBER && a->isSigned) ||
                 !(b->kind == CompiledValue::NUMBER && b->isSigned);
        for (size_t i = 0; i < CORE_ARRAY_COUNT(OPS); i++) {
            if (OPS[i].e == o) {
                op(u ? OPS[i].u : OPS[i].s);
                out->isSigned = !u || (o >= IDE_EXPR_LT && o <= IDE_EXPR_NE) ||
                                o == IDE_EXPR_LOGICAL_AND || o == IDE_EXPR_LOGICAL_OR;
                return true;
            }
        }
        return fail("not an operator of conditions");
    }

    bool cast(const IDEExprNode &n, CompiledValue *v)
    {
        int type = -1;
        for (int i = 0; i < vars.typeCount() && type < 0; i++) {
            type = strcmp(vars.type(i).name, n.name.cStr()) == 0 ? i : -1;
        }
        if (type < 0 && !(n.name.equals("void") && n.levels > 0)) {
            return fail("the program has no such type");
        }
        if (!value(v)) {
            return false;
        }
        if (n.levels > 0) {
            if (v->kind == CompiledValue::NUMBER) {   /* a number as an address */
                if (n.far) {
                    op(RDP_OP_DUP), constant(16), op(RDP_OP_USHR), constant(32), op(RDP_OP_SHL);
                    op(RDP_OP_SWAP), constant(0xFFFF), op(RDP_OP_AND), op(RDP_OP_OR);
                } else if (!address(dataSegment())) {
                    return false;
                }
            }
            v->kind = CompiledValue::POINTER;
            v->type = type;
            v->levels = n.levels;
            v->far = n.far;
            return true;
        }
        const IDEType &t = vars.type(type);
        if (t.kind == IDE_TYPE_FLOAT || t.kind == IDE_TYPE_STRUCT || t.kind == IDE_TYPE_ARRAY) {
            return fail("a condition casts to whole numbers and pointers only");
        }
        op(t.isSigned ? RDP_OP_SEXT : RDP_OP_ZEXT), byte(t.size * 8);
        v->kind = CompiledValue::NUMBER;
        v->isSigned = t.isSigned;
        return true;
    }

    bool node(int index, CompiledValue *out)
    {
        const IDEExprNode &n = e.node(index);
        CompiledValue      a, b;
        memset(out, 0, sizeof(*out));
        switch (n.op) {
        case IDE_EXPR_NUMBER:
            out->kind = CompiledValue::NUMBER;
            out->isSigned = true;
            constant((int64_t)n.number);
            return true;
        case IDE_EXPR_REAL:
            return fail("floating point cannot be in a condition");
        case IDE_EXPR_FAR:
            out->kind = CompiledValue::POINTER;
            out->type = -1;
            out->levels = 1;
            out->far = true;
            constant((int64_t)((uint64_t)n.segment << 32 | (n.number & 0xFFFFFFFFu)));
            return true;
        case IDE_EXPR_NAME:
            return name(n, out);
        case IDE_EXPR_REGISTER:
            out->kind = CompiledValue::NUMBER;
            return reg(n.name.cStr());
        case IDE_EXPR_FIELD:
            if (!node(n.left, out)) {
                return false;
            }
            return field(out, n.name.cStr());
        case IDE_EXPR_ARROW:
            return node(n.left, out) && value(out) && follow(out) && field(out, n.name.cStr());
        case IDE_EXPR_INDEX:
            if (!node(n.left, out)) {
                return false;
            }
            if (out->kind == CompiledValue::ADDRESS &&
                vars.type(out->type).kind == IDE_TYPE_ARRAY) {
                int element = vars.type(out->type).element;
                if (!node(n.right, &b) || !value(&b)) {
                    return false;
                }
                constant(vars.type(element).size), op(RDP_OP_MUL), op(RDP_OP_ADD);
                out->type = element;
                return true;
            }
            if (!value(out) || out->kind != CompiledValue::POINTER || !node(n.right, &b) ||
                !value(&b)) {
                return out->kind == CompiledValue::POINTER || why->length() > 0
                           ? false : fail("only an array or a pointer can be indexed");
            }
            constant(stride(*out)), op(RDP_OP_MUL), op(RDP_OP_ADD);
            return follow(out);
        case IDE_EXPR_DEREF:
            return node(n.left, out) && value(out) && follow(out);
        case IDE_EXPR_ADDRESS:
            if (!node(n.left, out)) {
                return false;
            }
            if (out->kind != CompiledValue::ADDRESS || out->bitSize > 0) {
                return fail("only what is in memory has an address");
            }
            out->kind = CompiledValue::POINTER;
            out->levels = 1;
            out->far = true;
            return true;
        case IDE_EXPR_NEGATE:
        case IDE_EXPR_NOT:
        case IDE_EXPR_COMPLEMENT:
            if (!node(n.left, out) || !value(out)) {
                return false;
            }
            op(n.op == IDE_EXPR_NEGATE ? RDP_OP_NEG : n.op == IDE_EXPR_NOT ? RDP_OP_NOT
                                                                            : RDP_OP_BNOT);
            out->kind = CompiledValue::NUMBER;
            out->isSigned = true;
            return true;
        case IDE_EXPR_CAST:
            return node(n.left, out) && cast(n, out);
        default:
            return node(n.left, &a) && value(&a) && node(n.right, &b) && value(&b) &&
                   arithmetic(n.op, &a, &b, out);
        }
    }
};

bool IDEExpression::compile(const IDEVariables &vars, const RdpDescription *d, int scope,
                            unsigned space, CoreArray *code, UIString *why) const
{
    UIString      ignored;
    CompiledValue v;
    Compiler      c = { *this, vars, d, scope, space, code, why != NULL ? why : &ignored };
    core_array_clear(code);
    if (_root < 0) {
        c.fail("an empty condition");
        return false;
    }
    return c.node(_root, &v) && c.value(&v);
}

bool IDEExpression::compileCapture(const IDEVariables &vars, const RdpDescription *d,
                                   int scope, unsigned space, CoreArray *code, IDECapture *out,
                                   UIString *why) const
{
    UIString      ignored;
    CompiledValue v;
    Compiler      c = { *this, vars, d, scope, space, code, why != NULL ? why : &ignored };
    core_array_clear(code);
    memset(out, 0, sizeof(*out));
    out->shape.reg = -1;
    out->space = space;
    if (_root < 0) {
        c.fail("an empty expression");
        return false;
    }
    if (!c.node(_root, &v)) {
        return false;
    }
    if (v.kind == CompiledValue::ADDRESS && v.bitSize == 0) {   /* its bytes, whatever it is */
        unsigned size = vars.type(v.type).size;
        if (size == 0) {
            return c.fail("it has no size");
        }
        if (size > RDP_CAPTURE_MAX) {
            return c.fail("too large to log");
        }
        out->bytes = true;
        out->length = size;
        out->shape.kind = IDEExprValue::OBJECT;
        out->shape.type = v.type;
        return true;
    }
    if (!c.value(&v)) {
        return false;
    }
    out->shape.kind = v.kind == CompiledValue::POINTER ? IDEExprValue::POINTER
                                                        : IDEExprValue::NUMBER;
    out->shape.type = v.type;
    out->shape.levels = v.levels;
    out->shape.far = v.far;
    out->shape.isUnsigned = !v.isSigned;
    return true;
}

void IDEExpression::showCapture(const IDEFrames &frames, const IDECapture &c,
                                const uint8_t *data, UIString *text)
{
    UIString     type;
    IDEExprValue v = c.shape;
    uint64_t     n = 0;
    if (c.bytes) {
        frames.session()->symbols().variables().format(c.shape.type, data, c.length, 120, text);
        return;
    }
    for (unsigned k = 8; k > 0; k--) {
        n = n << 8 | data[k - 1];
    }
    v.number = (int64_t)n;
    v.address.space = (uint8_t)c.space;
    v.address.segment = (uint32_t)(n >> 32);
    v.address.offset = n & 0xFFFFFFFFu;
    show(frames, v, &type, text);
}

/* ---- Showing ------------------------------------------------------------------------------- */

/* The bits a number an expression made is shown in: a register's, else as few of 16, 32 and
 * 64 as hold it. */
static unsigned numberBits(const IDEExprValue &v)
{
    int64_t n = v.number;
    if (v.reg >= 0) {
        return v.regWidth;
    }
    if (v.isUnsigned || n >= 0) {
        return (uint64_t)n <= 0xFFFFu ? 16 : (uint64_t)n <= 0xFFFFFFFFu ? 32 : 64;
    }
    return n >= -0x8000 ? 16 : n >= -(int64_t)0x80000000 ? 32 : 64;
}

void IDEExpression::show(const IDEFrames &frames, const IDEExprValue &value, UIString *type,
                         UIString *text, IDEValueFormat as)
{
    const IDEVariables &vars = frames.session()->symbols().variables();
    IDEExprValue        v = value;
    CoreStrBuf          b;
    core_strbuf_init(&b);
    type->set("");
    switch (v.kind) {
    case IDEExprValue::OBJECT: {
        unsigned size = vars.type(v.type).size;
        vars.typeName(v.type, type);
        if (load(frames, &v)) {
            vars.format(v.type, v.bytes, size, 120, text, as);
        } else if (v.inMemory && v.bitSize == 0 && size <= SHOWN_BYTES) {
            /* larger than a value holds (a struct, an array): read for its text */
            uint8_t *bytes = (uint8_t *)core_alloc(size);
            RdpRead  r;
            r.at = v.at;
            r.size = size;
            r.out = bytes;
            r.ok = false;
            if (rdp_client_read(frames.session()->client(), &r, 1, NULL) == CORE_STATUS_OK &&
                r.ok) {
                vars.format(v.type, bytes, size, 120, text, as);
            } else {
                text->set("cannot be read");
            }
            core_free(bytes);
        } else {
            text->set(vars.type(v.type).kind == IDE_TYPE_STRUCT ||
                              vars.type(v.type).kind == IDE_TYPE_ARRAY
                          ? "{...}" : "cannot be read");
        }
        core_strbuf_fini(&b);
        return;
    }
    case IDEExprValue::NUMBER:
        if (as != IDE_FORMAT_DEFAULT) {
            ideFormatBits((uint64_t)v.number, numberBits(v), !v.isUnsigned, as, &b);
        } else if (v.number < 0 && !v.isUnsigned) {
            ideAppendNumber(0 - (uint64_t)v.number, true, &b);
        } else {
            ideAppendNumber((uint64_t)v.number, false, &b);
        }
        if (as == IDE_FORMAT_DEFAULT && v.reg >= 0) {   /* a register: its hex too */
            char hex[40];
            ideFormatHex(rdp_value_of((uint64_t)v.number), v.regWidth, hex);
            core_strbuf_append_fmt(&b, " (%sh)", hex);
        }
        break;
    case IDEExprValue::REAL: {
        uint8_t bytes[8];
        memcpy(bytes, &v.real, 8);
        ideFormatFloat(bytes, 8, &b);
        type->set("double");
        break;
    }
    case IDEExprValue::POINTER: {
        UIString of;
        if (v.type >= 0) {
            vars.typeName(v.type, &of);
        } else {
            of.set("void");
        }
        core_strbuf_append_fmt(&b, "%s %s", of.cStr(), v.far ? "far " : "");
        for (unsigned i = 0; i < v.levels; i++) {
            core_strbuf_append_char(&b, '*');
        }
        type->set(core_strbuf_cstr(&b));
        core_strbuf_clear(&b);
        if (v.address.offset == 0 && (!v.far || v.address.segment == 0)) {
            core_strbuf_append_cstr(&b, "NULL");
        } else if (as != IDE_FORMAT_DEFAULT && !v.far) {
            ideFormatBits(v.address.offset, v.address.offset <= 0xFFFFu ? 16 : 32, false, as, &b);
        } else if (v.far) {
            core_strbuf_append_fmt(&b, "%04X:%04lXh", (unsigned)v.address.segment,
                                   (unsigned long)v.address.offset);
        } else {
            core_strbuf_append_fmt(&b, "%04lXh", (unsigned long)v.address.offset);
        }
        break;
    }
    default:
        break;
    }
    text->set(core_strbuf_cstr(&b), b.len);
    core_strbuf_fini(&b);
}
