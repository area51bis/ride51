/*
 * z51/z51_lex.c - The lexer.
 */
#include "z51/z51_internal.h"
#include "z51/z51_asm_internal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 42 0x2A $2A 0b101 %101 1_000; 1.5 (fixed point, not yet) */
/* A number (D-3): 42, 1_000, 1.5 (fixed point, not yet typed); 0x2A, $2A, 2Ah, 0FFh (a run of
 * letters and digits ending in h is hexadecimal); 0b101010, 101010b. No %101010: % is always the
 * remainder. */
static int digit_value(int c)
{
    c = z51_lower(c);
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* the digits of [p, end) in base (with _ between them); false when one is not */
static bool digits_value(const char *p, const char *end, int base, int64_t *x)
{
    int digits = 0;
    *x = 0;
    for (; p < end; p++) {
        int d = digit_value(*p);
        if (*p == '_' && digits) {
            continue;
        }
        if (d < 0 || d >= base) {
            return false;
        }
        *x = *x * base + d;
        if (*x > 0xFFFFFFFLL) {
            return false;
        }
        digits++;
    }
    return digits > 0;
}

bool z51_parse_number(const char *s, size_t *used, int32_t *v, bool *fixed)
{
    const char *p = s, *end = s;
    int64_t x = 0;
    bool ok;
    *fixed = false;
    if (*p == '$') {
        for (end = p + 1; z51_ident_char(*end); end++) {
        }
        ok = digits_value(p + 1, end, 16, &x);
    } else {
        while (z51_ident_char(*end)) {
            end++;
        }
        if (z51_lower(end[-1]) == 'h' && end - p > 1) {
            ok = digits_value(p, end - 1, 16, &x);
        } else if (p[0] == '0' && z51_lower(p[1]) == 'x') {
            ok = digits_value(p + 2, end, 16, &x);
        } else if (p[0] == '0' && z51_lower(p[1]) == 'b' && end - p > 2) {
            ok = digits_value(p + 2, end, 2, &x);
        } else if (z51_lower(end[-1]) == 'b' && end - p > 1) {
            ok = digits_value(p, end - 1, 2, &x);
        } else {
            ok = digits_value(p, end, 10, &x);
            if (ok && *end == '.' && isdigit((unsigned char)end[1])) {
                *fixed = true;
                for (end++; isdigit((unsigned char)*end); end++) {
                }
                if (z51_ident_char(*end)) {
                    return false;
                }
            }
        }
    }
    if (!ok) {
        return false;
    }
    *used = (size_t)(end - s);
    *v = (int32_t)x;
    return true;
}

/* one character of a string or a character literal, in the Spectrum's set; -1: not one there */
int z51_str_char(const char **pp)
{
    const unsigned char *p = (const unsigned char *)*pp;
    int c = *p++;
    if (c == 0xC2 && (*p == 0xA3 || *p == 0xA9)) { /* £ and © in UTF-8 */
        c = *p++ == 0xA3 ? 0x60 : 0x7F;
    } else if (c >= 0x80) {
        c = -1;
    } else if (c == '\\') {
        c = *p++;
        switch (c) {
        case 'n': c = 13; break; /* the Spectrum's ENTER */
        case 't': c = 9; break;
        case '0': c = 0; break;
        case 'x': {
            int v = 0;
            for (int i = 0; i < 2 && isxdigit(*p); i++, p++) {
                v = v * 16 + (isdigit(*p) ? *p - '0' : z51_lower(*p) - 'a' + 10);
            }
            c = v;
            break;
        }
        case '"':
        case '\'':
        case '\\': break;
        default: c = -1;
        }
    }
    *pp = (const char *)p;
    return c;
}

static Z51Token lex(Z51 *r)
{
    Z51LexState *L = &r->lx;
    const char *s = L->src;
    Z51Token t = { 0 };
again:
    while (L->pos < L->len && (s[L->pos] == ' ' || s[L->pos] == '\t' || s[L->pos] == '\r')) {
        L->pos++;
    }
    t.line = L->line, t.col = (int)(L->pos - L->bol) + 1;
    if (L->pos >= L->len) {
        t.kind = Z51_TK_EOF, t.nl = true;
        return t;
    }
    char c = s[L->pos];
    if (c == '\n') { /* a blank that says where a statement can end (z51_statement_ends) */
        L->pos++;
        L->line++, L->bol = L->pos;
        t.nl = true;
        goto again;
    }
    if (c == ';') { /* two statements on one line */
        L->pos++;
        t.kind = Z51_TK_NL;
        return t;
    }
    if (c == '/' && s[L->pos + 1] == '/') {
        while (L->pos < L->len && s[L->pos] != '\n') {
            L->pos++;
        }
        goto again;
    }
    if (c == '/' && s[L->pos + 1] == '*') {
        int depth = 0;
        while (L->pos < L->len) {
            if (s[L->pos] == '/' && s[L->pos + 1] == '*') {
                depth++, L->pos += 2;
            } else if (s[L->pos] == '*' && s[L->pos + 1] == '/') {
                L->pos += 2;
                if (!--depth) {
                    break;
                }
            } else {
                if (s[L->pos] == '\n') {
                    L->line++, L->bol = L->pos + 1;
                }
                L->pos++;
            }
        }
        if (depth) {
            z51_err_at(r, t.line, t.col, "a comment without its end");
        }
        goto again;
    }
    const char *p = s + L->pos;
    if (z51_ident_start(c)) {
        size_t n = 0;
        while (z51_ident_char(p[n])) {
            n++;
        }
        t.kind = Z51_TK_ID, t.s = p, t.n = (int)n;
        L->pos += n;
        return t;
    }
    if (isdigit((unsigned char)c) || (c == '$' && isxdigit((unsigned char)p[1]))) {
        size_t used;
        bool fixed;
        if (!z51_parse_number(p, &used, &t.num, &fixed)) {
            size_t n = 1;
            while (z51_ident_char(p[n])) {
                n++;
            }
            z51_err_at(r, t.line, t.col, "bad number %.*s", (int)n, p);
            used = n, t.num = 0;
        }
        t.kind = Z51_TK_NUM, t.s = p, t.n = (int)used;
        if (fixed) { /* 1.5: a real number until it has a type (fix, sfix) */
            char buf[64];
            size_t k = 0;
            for (size_t i = 0; i < used && k < sizeof buf - 1; i++) {
                if (p[i] != '_') {
                    buf[k++] = p[i];
                }
            }
            buf[k] = 0;
            t.real = strtod(buf, NULL), t.n = -2;
        }
        L->pos += used;
        return t;
    }
    if (c == '\'') {
        const char *q = p + 1;
        int v = *q == '\'' ? -1 : z51_str_char(&q);
        if (v < 0 || *q != '\'') {
            z51_err_at(r, t.line, t.col, "a character is one letter between ' ' (the Spectrum's)");
            while (*q && *q != '\'' && *q != '\n') {
                q++;
            }
        }
        if (*q == '\'') {
            q++;
        }
        t.kind = Z51_TK_NUM, t.num = v < 0 ? 0 : v, t.s = p,
        t.n = -1; /* -1: a character (a byte) */
        L->pos += (size_t)(q - p);
        return t;
    }
    if (c == '"') {
        const char *q = p + 1;
        while (*q && *q != '"' && *q != '\n') {
            if (*q == '\\' && q[1]) {
                q++;
            }
            q++;
        }
        if (*q != '"') {
            z51_err_at(r, t.line, t.col, "a string without its end");
        } else {
            q++;
        }
        t.kind = Z51_TK_STR, t.s = p, t.n = (int)(q - p);
        L->pos += (size_t)(q - p);
        return t;
    }
    /* operators */
    static const struct {
        const char *s;
        int op;
    } ops[] = { { "<<=", Z51_OP_OPEQ },  { "..<", Z51_OP_UPTO }, { ">>=", Z51_OP_OPEQ },
                { "=>", Z51_OP_ARROW },  { "->", Z51_OP_PTR },   { "..", Z51_OP_RANGE },
                { "==", Z51_OP_EQ },     { "!=", Z51_OP_NE },    { "<=", Z51_OP_LE },
                { ">=", Z51_OP_GE },     { "<<", Z51_OP_SHL },   { ">>", Z51_OP_SHR },
                { "&&", Z51_OP_ANDAND }, { "||", Z51_OP_OROR },  { "++", Z51_OP_INC },
                { "--", Z51_OP_DEC },    { "+=", Z51_OP_OPEQ },  { "-=", Z51_OP_OPEQ },
                { "*=", Z51_OP_OPEQ },   { "/=", Z51_OP_OPEQ },  { "%=", Z51_OP_OPEQ },
                { "&=", Z51_OP_OPEQ },   { "|=", Z51_OP_OPEQ },  { "^=", Z51_OP_OPEQ } };
    t.kind = Z51_TK_OP;
    for (size_t i = 0; i < sizeof ops / sizeof *ops; i++) {
        size_t n = strlen(ops[i].s);
        if (!strncmp(p, ops[i].s, n)) {
            t.op = ops[i].op, t.s = p, t.n = (int)n;
            if (t.op == Z51_OP_OPEQ) {
                t.num = n == 3 ? (p[0] == '<' ? Z51_OP_SHL : Z51_OP_SHR) : p[0];
            }
            L->pos += n;
            return t;
        }
    }
    if (strchr("+-*/%&|^~!<>=(){}[],:.@", c)) {
        t.op = c, t.s = p, t.n = 1;
        L->pos++;
        return t;
    }
    z51_err_at(r, t.line, t.col, "unexpected character '%c'", c);
    L->pos++;
    goto again;
}

void z51_next(Z51 *r)
{
    r->tok = lex(r);
}
Z51Token z51_peek(Z51 *r)
{
    Z51LexState saved = r->lx;
    int nerr = r->nerrors, nmsg = r->nmsgs;
    Z51Token t = lex(r);
    r->lx = saved, r->nerrors = nerr, r->nmsgs = nmsg;
    return t;
}

bool z51_is_op(const Z51Token *t, int op)
{
    return t->kind == Z51_TK_OP && t->op == op;
}
bool z51_is_word(const Z51Token *t, const char *w)
{
    return t->kind == Z51_TK_ID && (size_t)t->n == strlen(w) && !strncmp(t->s, w, (size_t)t->n);
}

static const char *keywords[] = {
    "align",  "asm",   "bits", "break", "const", "continue", "do",     "else",      "fall",
    "enum",   "false", "fn",   "for",   "if",    "import",   "inline", "interrupt", "in",
    "keeps",  "loop",  "mem",  "memw",  "null",  "repeat",   "return", "sizeof",    "struct",
    "when",   "true",  "type", "var",   "while", "imm",  NULL
};
bool z51_is_keyword(const char *s, int n)
{
    for (int i = 0; keywords[i]; i++) {
        if ((size_t)n == strlen(keywords[i]) && !strncmp(s, keywords[i], (size_t)n)) {
            return true;
        }
    }
    return false;
}
bool z51_is_name(const Z51Token *t)
{
    return t->kind == Z51_TK_ID && !z51_is_keyword(t->s, t->n);
}

static void describe(const Z51Token *t, char *out, size_t n)
{
    if (t->kind == Z51_TK_EOF) {
        snprintf(out, n, "the end of the file");
    } else if (t->kind == Z51_TK_NL) {
        snprintf(out, n, "the end of the line");
    } else {
        snprintf(out, n, "'%.*s'", t->n < 0 ? 3 : t->n > 40 ? 40 : t->n, t->s);
    }
}

void z51_expected(Z51 *r, const char *what)
{
    char d[64];
    describe(&r->tok, d, sizeof d);
    z51_err_at(r, r->tok.line, r->tok.col, "%s expected, not %s", what, d);
}

/* skips to the end of the line after an error: to a ';' or the first token of a later line than
 * the statement's start (z51_start_statement) */
void z51_skip_line(Z51 *r)
{
    int depth = 0;
    while (r->tok.kind != Z51_TK_EOF) {
        if ((r->tok.kind == Z51_TK_NL || (r->tok.nl && r->tok.s != r->stmt_at)) && depth <= 0) {
            return;
        }
        if (z51_is_op(&r->tok, '{')) {
            depth++;
        }
        if (z51_is_op(&r->tok, '}')) {
            if (depth <= 0) {
                return;
            }
            depth--;
        }
        z51_next(r);
    }
}

bool z51_accept(Z51 *r, int op)
{
    if (!z51_is_op(&r->tok, op)) {
        return false;
    }
    z51_next(r);
    return true;
}

bool z51_expect(Z51 *r, int op)
{
    if (z51_accept(r, op)) {
        return true;
    }
    char w[8];
    snprintf(w, sizeof w, "'%c'", op);
    z51_expected(r, w);
    return false;
}

const char *z51_ident(Z51 *r, const char *what)
{
    if (!z51_is_name(&r->tok)) {
        z51_expected(r, what);
        return NULL;
    }
    const char *s = z51_str_n(r, r->tok.s, (size_t)r->tok.n);
    z51_next(r);
    return s;
}

/* a statement or a declaration starts at the current token (where z51_skip_line goes past) */
void z51_start_statement(Z51 *r)
{
    r->stmt_at = r->tok.s;
}

/* a line break, a ';', a '}' or the end: where a statement can end; elsewhere a line break is a
 * blank (an operator or a '(' or '[' on a new line does not go on with the line before) */
bool z51_statement_ends(const Z51Token *t)
{
    return t->nl || t->kind == Z51_TK_NL || t->kind == Z51_TK_EOF || z51_is_op(t, '}');
}

void z51_skip_nl(Z51 *r)
{
    while (r->tok.kind == Z51_TK_NL) {
        z51_next(r);
    }
}

/* the text of a { } block as it is (asm), from just after the '{' the current token is */

/* the labels a block of assembly defines (name: at the start of a line): its function's */
static void collect_labels(Z51 *r, Z51Fn *f, const char *text, int line, int col)
{
    for (const char *p = text;; line++, col = 0) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p), i = 0;
        while (i < n && (p[i] == ' ' || p[i] == '\t' || p[i] == '\r')) {
            i++;
        }
        size_t j = i;
        if (i < n && z51_asm_ident_start(p[i])) {
            while (j < n && z51_asm_ident_char(p[j])) {
                j++;
            }
            if (j < n && p[j] == ':') {
                f->labels = z51_grow(f->labels, &f->caplabels, f->nlabels + 1, sizeof *f->labels);
                f->labels[f->nlabels++] =
                    (Z51AsmLabel){ z51_str_n(r, p + i, j - i), line, col + (int)i + 1 };
            }
        }
        if (!e) {
            break;
        }
        p = e + 1;
    }
}

/* the text of a { } of assembly, up to its }; its labels go to f */
bool z51_raw_block(Z51 *r, Z51Fn *f, const char **text, int *line)
{
    Z51LexState *L = &r->lx;
    const char *s = L->src;
    size_t p = L->pos;
    int col = (int)(L->pos - L->bol);
    *line = L->line;
    int ln = L->line;
    size_t bol = L->bol;
    while (p < L->len && s[p] != '}') {
        if (s[p] == ';') {
            while (p < L->len && s[p] != '\n') {
                p++;
            }
            continue;
        }
        if (s[p] == '"' || (s[p] == '\'' && !(p >= 2 && z51_lower(s[p - 1]) == 'f' &&
                                              z51_lower(s[p - 2]) == 'a'))) {
            char q = s[p++];
            while (p < L->len && s[p] != q && s[p] != '\n') {
                p++;
            }
            if (p < L->len && s[p] == q) {
                p++;
            }
            continue;
        }
        if (s[p] == '\n') {
            ln++, bol = p + 1;
        }
        p++;
    }
    if (p >= L->len) {
        z51_err_at(r, r->tok.line, r->tok.col, "this { has no }");
        return false;
    }
    *text = z51_str_n(r, s + L->pos, p - L->pos);
    if (f) {
        collect_labels(r, f, *text, *line, col);
    }
    L->pos = p + 1, L->line = ln, L->bol = bol;
    z51_next(r);
    return true;
}

Z51LexState z51_lex_text(Z51 *r, const char *text, size_t n, int line)
{
    Z51LexState saved = r->lx;
    r->lx = (Z51LexState){ text, 0, n, line, 0 };
    z51_next(r);
    return saved;
}

void z51_lex_text_end(Z51 *r, Z51LexState saved)
{
    r->lx = saved;
}

void z51_start_lexer(Z51 *r, int u)
{
    r->unit = u;
    r->lx = (Z51LexState){ r->units[u].pp, 0, r->units[u].len, 1, 0 };
    z51_next(r);
}
