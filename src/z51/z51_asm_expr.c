/*
 * z51/z51_asm_expr.c - Numbers, characters and expressions of the
 * assembler (see z51_asm_internal.h).
 *
 * Numbers: 42, $2A, #2A, 0x2A, 2Ah, %101010, 0b101010, 101010b, 52q, 52o,
 * with '_' between digits. Characters: 'A', "A" (escapes between double
 * quotes). Operators, from the loosest: || && | ^ & (== != <> =)
 * (< <= > >=) (<< >>) (+ -) (* / %), unary - + ~ !, LOW and HIGH, $ the
 * line's address. Arithmetic is on 32 bits and wraps.
 */
#include "z51/z51_asm_internal.h"

#include <ctype.h>
#include <string.h>

typedef struct Expr {
    Z51Asm     *a;
    const char *p;
    bool        unknown;   /* used a symbol not known yet */
    bool        bad;
} Expr;

typedef enum BinaryOp {
    OP_OR, OP_AND, OP_BIT_OR, OP_BIT_XOR, OP_BIT_AND, OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_SHL, OP_SHR, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD
} BinaryOp;

/* Longest first, so "<<" is not read as "<". */
static const struct {
    const char *text;
    int         precedence;
    BinaryOp    op;
} BINARY[] = {
    { "||", 1, OP_OR },  { "&&", 2, OP_AND }, { "==", 6, OP_EQ },  { "!=", 6, OP_NE },
    { "<>", 6, OP_NE },  { "<=", 7, OP_LE },  { ">=", 7, OP_GE },  { "<<", 8, OP_SHL },
    { ">>", 8, OP_SHR }, { "|", 3, OP_BIT_OR }, { "^", 4, OP_BIT_XOR }, { "&", 5, OP_BIT_AND },
    { "=", 6, OP_EQ },   { "<", 7, OP_LT },   { ">", 7, OP_GT },   { "+", 9, OP_ADD },
    { "-", 9, OP_SUB },  { "*", 10, OP_MUL }, { "/", 10, OP_DIV }, { "%", 10, OP_MOD }
};

static int32_t binary(Expr *e, int min);

static int lower(int c)
{
    return tolower((unsigned char)c);
}

/* The digits of a number without its prefix and '_'s; its base from a
 * suffix when it has none. */
static bool digits_value(const char *p, size_t n, int base, int32_t *out)
{
    char buf[64];
    size_t i, k = 0;
    uint32_t v = 0;
    if (n == 0 || n >= sizeof buf) {
        return false;
    }
    for (i = 0; i < n; i++) {
        if (p[i] != '_') {
            buf[k++] = p[i];
        }
    }
    buf[k] = '\0';
    if (base == 10 && k > 0) {
        char last = (char)lower(buf[k - 1]);
        bool binary_digits = k > 1;
        for (i = 0; i + 1 < k; i++) {
            binary_digits = binary_digits && (buf[i] == '0' || buf[i] == '1');
        }
        if (last == 'h') {
            base = 16;
            buf[--k] = '\0';
        } else if (buf[0] == '0' && lower(buf[1]) == 'b' && k > 2) {
            memmove(buf, buf + 2, k - 1);
            k -= 2;
            base = 2;
        } else if (last == 'b' && binary_digits) {
            base = 2;
            buf[--k] = '\0';
        } else if (last == 'q' || last == 'o') {
            base = 8;
            buf[--k] = '\0';
        }
    }
    if (k == 0) {
        return false;
    }
    for (i = 0; i < k; i++) {
        int c = lower(buf[i]), d;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            d = c - 'a' + 10;
        } else {
            return false;
        }
        if (d >= base) {
            return false;
        }
        v = v * (uint32_t)base + (uint32_t)d;
    }
    *out = (int32_t)v;
    return true;
}

bool z51_asm_parse_number(const char *s, const char **end, int32_t *out)
{
    const char *p = s, *q;
    int base = 10;
    if ((*p == '$' || *p == '#') && isxdigit((unsigned char)p[1])) {
        base = 16;
        p++;
    } else if (*p == '%' && (p[1] == '0' || p[1] == '1')) {
        base = 2;
        p++;
    } else if (p[0] == '0' && lower(p[1]) == 'x' && isxdigit((unsigned char)p[2])) {
        base = 16;
        p += 2;
    } else if (!isdigit((unsigned char)*p)) {
        return false;
    }
    q = p;
    while (isalnum((unsigned char)*q) || *q == '_') {
        q++;
    }
    if (!digits_value(p, (size_t)(q - p), base, out)) {
        return false;
    }
    *end = q;
    return true;
}

/* Escapes between double quotes: \n \r \t \0 \a \b \e \f \v \xNN, and \c
 * for any other c. */
int z51_asm_string_char(const char **pp, char quote)
{
    static const struct { char code; char value; } ESCAPES[] = {
        { 'n', 10 }, { 'r', 13 }, { 't', 9 }, { '0', 0 }, { 'a', 7 }, { 'b', 8 }, { 'e', 27 },
        { 'f', 12 }, { 'v', 11 }
    };
    const char *p = *pp;
    int c = (unsigned char)*p++;
    if (c == '\\' && quote == '"' && *p) {
        int code = (unsigned char)*p++;
        size_t i;
        c = code;
        for (i = 0; i < CORE_ARRAY_COUNT(ESCAPES); i++) {
            if (ESCAPES[i].code == code) {
                c = ESCAPES[i].value;
            }
        }
        if (code == 'x') {
            int k;
            c = 0;
            for (k = 0; k < 2 && isxdigit((unsigned char)*p); k++, p++) {
                c = c * 16 + (isdigit((unsigned char)*p) ? *p - '0' : lower(*p) - 'a' + 10);
            }
        }
    }
    *pp = p;
    return c;
}

static int32_t bracketed(Expr *e, char close)
{
    int32_t v;
    e->p++;
    v = binary(e, 0);
    e->p = z51_asm_skip_space(e->p);
    if (*e->p != close) {
        e->bad = true;
        return 0;
    }
    e->p++;
    return v;
}

static int32_t character(Expr *e)
{
    const char *p = e->p;
    char quote = *p++;
    int32_t v;
    if (*p == quote || !*p) {
        e->bad = true;
        return 0;
    }
    v = z51_asm_string_char(&p, quote);
    if (*p != quote) {
        e->bad = true;
        return 0;
    }
    e->p = p + 1;
    return v;
}

static int32_t name(Expr *e)
{
    Z51Asm *a = e->a;
    const char *p = e->p, *q = p;
    char full[Z51_ASM_NAME_MAX];
    const Z51AsmSymbol *s;
    size_t n;
    while (z51_asm_ident_char(*q)) {
        q++;
    }
    n = (size_t)(q - p);
    e->p = q;
    /* LOW x / HIGH x, also as functions */
    if (z51_asm_same_word(p, n, "low") || z51_asm_same_word(p, n, "high")) {
        const char *r = z51_asm_skip_space(q);
        if (*r && *r != ',' && *r != ')' && *r != ']') {
            int32_t v = binary(e, 11);
            return n == 4 ? (v >> 8) & 255 : v & 255;
        }
    }
    if (!z51_asm_full_name(a, p, n, full)) {
        e->bad = true;
        return 0;
    }
    s = z51_asm_find_symbol(a, full);
    if (s && z51_asm_symbol_known(a, s)) {
        return s->value;
    }
    e->unknown = true;
    Z51_ASM_FINAL_ERROR(a, "'%s' is not defined", full);
    return 0;
}

static int32_t primary(Expr *e)
{
    int32_t v;
    e->p = z51_asm_skip_space(e->p);
    if (*e->p == '(' || *e->p == '[') {
        return bracketed(e, *e->p == '(' ? ')' : ']');
    }
    if (*e->p == '\'' || *e->p == '"') {
        return character(e);
    }
    if (z51_asm_parse_number(e->p, &e->p, &v)) {
        return v;
    }
    if (*e->p == '$') {
        e->p++;
        return (int32_t)e->a->line_pc;
    }
    if (z51_asm_ident_start(*e->p)) {
        return name(e);
    }
    e->bad = true;
    return 0;
}

static int32_t unary(Expr *e)
{
    char c;
    e->p = z51_asm_skip_space(e->p);
    c = *e->p;
    if (c == '-' || c == '+' || c == '~' || (c == '!' && e->p[1] != '=')) {
        int32_t v;
        e->p++;
        v = unary(e);
        return c == '-' ? (int32_t)(0u - (uint32_t)v) : c == '+' ? v : c == '~' ? ~v : !v;
    }
    return primary(e);
}

static int find_binary(const char *p, size_t *length)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(BINARY); i++) {
        size_t n = strlen(BINARY[i].text);
        if (strncmp(p, BINARY[i].text, n) == 0) {
            *length = n;
            return (int)i;
        }
    }
    return -1;
}

static int32_t apply(Expr *e, BinaryOp op, int32_t l, int32_t r)
{
    uint32_t ul = (uint32_t)l, ur = (uint32_t)r;
    switch (op) {
    case OP_OR:      return l || r;
    case OP_AND:     return l && r;
    case OP_BIT_OR:  return l | r;
    case OP_BIT_XOR: return l ^ r;
    case OP_BIT_AND: return l & r;
    case OP_EQ:      return l == r;
    case OP_NE:      return l != r;
    case OP_LT:      return l < r;
    case OP_LE:      return l <= r;
    case OP_GT:      return l > r;
    case OP_GE:      return l >= r;
    case OP_SHL:     return (int32_t)(ul << (r & 31));
    case OP_SHR:     return l >> (r & 31);
    case OP_ADD:     return (int32_t)(ul + ur);
    case OP_SUB:     return (int32_t)(ul - ur);
    case OP_MUL:     return (int32_t)(ul * ur);
    case OP_DIV:
    case OP_MOD:
        if (r == 0) {
            if (!e->unknown) {
                Z51_ASM_FINAL_ERROR(e->a, "division by zero");
            }
            return 0;
        }
        return op == OP_DIV ? l / r : l % r;
    }
    return 0;
}

static int32_t binary(Expr *e, int min)
{
    int32_t l = unary(e);
    for (;;) {
        size_t length;
        int i;
        int32_t r;
        e->p = z51_asm_skip_space(e->p);
        i = find_binary(e->p, &length);
        if (i < 0 || BINARY[i].precedence < min) {
            return l;
        }
        e->p += length;
        r = binary(e, BINARY[i].precedence + 1);
        l = apply(e, BINARY[i].op, l, r);
    }
}

bool z51_asm_eval(Z51Asm *a, const char *s, int32_t *out, bool *unknown)
{
    Expr e;
    int32_t v;
    e.a = a;
    e.p = s;
    e.unknown = false;
    e.bad = false;
    v = binary(&e, 0);
    e.p = z51_asm_skip_space(e.p);
    if (e.bad || *e.p) {
        Z51_ASM_ERROR(a, "bad expression: %s", z51_asm_skip_space(s));
        *out = 0;
        if (unknown) {
            *unknown = true;
        }
        return false;
    }
    if (unknown) {
        *unknown = e.unknown;
    }
    *out = v;
    return true;
}

bool z51_asm_known(Z51Asm *a, const char *s, int32_t *out, const char *what)
{
    bool unknown;
    if (!z51_asm_eval(a, s, out, &unknown)) {
        return false;
    }
    if (unknown) {
        Z51_ASM_FINAL_ERROR(a, "%s needs a value known here", what);
        return false;
    }
    return true;
}

/* Skips a quoted string starting at *p (on its quote); p ends on the
 * closing quote, or on the last character when it is not closed. */
static const char *skip_quoted(const char *p)
{
    char q = *p++;
    while (*p && *p != q) {
        if (*p == '\\' && q == '"' && p[1]) {
            p++;
        }
        p++;
    }
    return *p ? p : p - 1;
}

/* Whether the quote at p ends "af'". */
static bool is_af_quote(const char *s, const char *p)
{
    return p - s >= 2 && lower(p[-1]) == 'f' && lower(p[-2]) == 'a' &&
           (p - s == 2 || !z51_asm_ident_char(p[-3]));
}

int z51_asm_split(const char *s, char out[][Z51_ASM_OPERAND_MAX], int max)
{
    int n = 0, depth = 0;
    const char *start = s, *p;
    for (p = s;; p++) {
        if (*p == '\'' && is_af_quote(s, p)) {
            continue;
        }
        if (*p == '\'' || *p == '"') {
            p = skip_quoted(p);
            continue;
        }
        depth += (*p == '(' || *p == '[') - (*p == ')' || *p == ']');
        if (!*p || (*p == ',' && depth == 0)) {
            if (n < max) {
                size_t len = (size_t)(p - start);
                if (len >= Z51_ASM_OPERAND_MAX) {
                    len = Z51_ASM_OPERAND_MAX - 1;
                }
                memcpy(out[n], start, len);
                out[n][len] = '\0';
            }
            n++;
            if (!*p) {
                break;
            }
            start = p + 1;
        }
    }
    if (n == 1 && !*z51_asm_skip_space(out[0])) {
        n = 0;
    }
    return n;
}

const char *z51_asm_match_close(const char *s)
{
    char open = s[0], close = open == '(' ? ')' : ']';
    int depth = 0;
    const char *p;
    for (p = s; *p; p++) {
        if (*p == '\'' || *p == '"') {
            p = skip_quoted(p);
            if (!*p || (p[0] != '\'' && p[0] != '"')) {
                return NULL;
            }
            continue;
        }
        if (*p == open) {
            depth++;
        } else if (*p == close && --depth == 0) {
            return p;
        }
    }
    return NULL;
}
