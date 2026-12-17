/*
 * z51/z51_preprocess.c - The preprocessor: #define, #if, #include, import.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

Z51Define *z51_find_define(Z51 *r, const char *name, size_t n, int u, int line)
{
    for (int i = r->ndefs - 1; i >= 0; i--) {
        Z51Define *d = &r->defs[i];
        if (strlen(d->name) != n || strncmp(d->name, name, n)) {
            continue;
        }
        if (d->unit < 0 || (d->unit == u && line >= d->from && line < d->to)) {
            return d;
        }
    }
    return NULL;
}

void z51_add_define(Z51 *r, const char *name, size_t n, bool has_value, int32_t value, int u,
                    int from)
{
    r->defs = z51_grow(r->defs, &r->capdefs, r->ndefs + 1, sizeof *r->defs);
    r->defs[r->ndefs++] = (Z51Define){ z51_str_n(r, name, n), has_value, value, u, from, INT_MAX };
}

/* An expression of the preprocessor's, read with the language's tokens, operators and their
 * levels (z51_binary_level) and computed as the language computes them (z51_int_op): `names`
 * its names all defines' (a #define's value: a name the preprocessor does not know is wrong, not
 * 0) */
typedef struct {
    Z51 *r;
    int line;
    bool bad, names;
} ppexpr;

static int32_t pp_binary(ppexpr *e, int level);

/* a name after `defined`, in ( ) or not */
static int32_t pp_defined(ppexpr *e)
{
    Z51 *r = e->r;
    bool paren = z51_is_op(&r->tok, '(');
    if (paren) {
        z51_next(r);
    }
    Z51Token name = r->tok;
    e->bad |= name.kind != Z51_TK_ID;
    z51_next(r);
    if (paren) {
        e->bad |= !z51_is_op(&r->tok, ')');
        z51_next(r);
    }
    return name.kind == Z51_TK_ID &&
           z51_find_define(r, name.s, (size_t)name.n, r->unit, e->line) != NULL;
}

static int32_t pp_unary(ppexpr *e)
{
    Z51 *r = e->r;
    Z51Token t = r->tok;
    if (t.kind == Z51_TK_OP && (t.op == '!' || t.op == '-' || t.op == '~')) {
        z51_next(r);
        int32_t v = pp_unary(e);
        return t.op == '!' ? !v : t.op == '-' ? -v : ~v;
    }
    if (z51_is_op(&t, '(')) {
        z51_next(r);
        int32_t v = pp_binary(e, Z51_LEVELS);
        e->bad |= !z51_is_op(&r->tok, ')');
        z51_next(r);
        return v;
    }
    z51_next(r);
    if (t.kind == Z51_TK_NUM && t.n != -2) {   /* (a number with a point: not the preprocessor's) */
        return t.num;
    }
    if (t.kind != Z51_TK_ID) {
        e->bad = true;
        return 0;
    }
    if (z51_is_word(&t, "defined")) {
        return pp_defined(e);
    }
    if (z51_is_word(&t, "true") || z51_is_word(&t, "false")) {
        return z51_is_word(&t, "true");
    }
    Z51Define *d = z51_find_define(r, t.s, (size_t)t.n, r->unit, e->line);
    e->bad = e->bad || (e->names && !d);
    return d ? (d->has_value ? d->value : 1) : 0;
}

/* the operators of `level` and tighter (precedence climbing on the language's levels) */
static int32_t pp_binary(ppexpr *e, int level)
{
    Z51 *r = e->r;
    int32_t v = pp_unary(e);
    for (;;) {
        Z51Token t = r->tok;
        int at = t.kind == Z51_TK_OP ? z51_binary_level(t.op) : 0;
        if (!at || at > level) {
            return v;
        }
        z51_next(r);
        int32_t w = pp_binary(e, at - 1);
        int64_t out;
        e->bad |= !z51_int_op(t.op, v, w, &out);
        v = (int32_t)out;
    }
}

static bool pp_eval(Z51 *r, const char *s, int line, bool names, int32_t *v)
{
    ppexpr e = { r, line, false, names };
    const char *end = strchr(s, '\n');
    Z51LexState saved = z51_lex_text(r, s, end ? (size_t)(end - s) : strlen(s), line);
    *v = pp_binary(&e, Z51_LEVELS);
    e.bad |= r->tok.kind != Z51_TK_EOF;
    z51_lex_text_end(r, saved);
    return !e.bad;
}

/* A machine's module is imported with its library's folder (D-101: "zx/rom", "sms/vdp"), only
 * in a program for that machine: the folder of another machine's library that `name` starts
 * with, NULL when it is the program's own or no machine's (the common library's, the
 * project's). */
static const char *other_machine(const Z51 *r, const char *name)
{
    const char *slash = strchr(name, '/');
    if (!slash) {
        return NULL;
    }
    size_t n = (size_t)(slash - name);
    for (int i = 0; i < Z51_MACHINE_COUNT; i++) {
        const char *lib = z51_profile((Z51Machine)i)->library;
        if (strlen(lib) == n && !strncmp(lib, name, n)) {
            return strcmp(lib, r->profile->library) ? lib : NULL;
        }
    }
    return NULL;
}

/* whether `name` is the machine's rom module ("zx/rom"): the program keeps the ROM */
static bool is_rom_module(const Z51 *r, const char *name)
{
    size_t n = strlen(r->profile->library);
    return !strncmp(name, r->profile->library, n) && name[n] == '/' && !strcmp(name + n + 1, "rom");
}

/* the text between quotes (#error, #include, import) */
static bool pp_quoted(const char *s, char *out, size_t n)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    size_t k = 0;
    if (*s != '"') {
        for (; *s && *s != '\r' && *s != '\n' && k + 1 < n; s++) {
            out[k++] = *s;
        }
        out[k] = 0;
        return false;
    }
    for (s++; *s && *s != '"' && k + 1 < n; s++) {
        out[k++] = *s;
    }
    out[k] = 0;
    return *s == '"';
}

/* after #include: `output` and its commands (D-133), into cmd; their count, 0 when it is not
 * `output` (a file's name), or -1 for anything else after `output` */
static int pp_output(const char *s, char cmd[][400], int cap)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (strncmp(s, "output", 6) != 0 || (s[6] != ' ' && s[6] != '\t' && s[6] != '"')) {
        return 0;
    }
    int n = z51_command_list(s + 6, cmd, cap);
    return n > 0 ? n : -1;
}

/* after #include "file": nothing more than a comment */
static bool pp_only_file(const char *s)
{
    const char *q = strchr(s, '"');
    q = q ? strchr(q + 1, '"') : NULL;
    for (q = q ? q + 1 : s; *q == ' ' || *q == '\t' || *q == '\r'; q++) {
    }
    return !*q || *q == '\n' || (q[0] == '/' && q[1] == '/');
}

/* where the next line starts inside a block comment (they nest) */
static int comment_depth_after(const char *s, size_t n, int depth)
{
    for (size_t i = 0; i < n; i++) {
        if (depth) {
            if (s[i] == '*' && i + 1 < n && s[i + 1] == '/') {
                depth--, i++;
            } else if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
                depth++, i++;
            }
            continue;
        }
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') {
            break;
        }
        if (s[i] == '/' && i + 1 < n && s[i + 1] == '*') {
            depth++, i++;
        } else if (s[i] == '"' || s[i] == '\'') {
            char q = s[i];
            for (i++; i < n && s[i] != q; i++) {
                if (s[i] == '\\') {
                    i++;
                }
            }
        }
    }
    return depth;
}

typedef struct {
    bool active, taken, parent, in_else;
    int line;
} ifstate;

/* a file's lines into unit u (the unit's main file, or a file #included there) */
static void pp_file(Z51 *r, int u, int file, int depth, int *stack)
{
    /* the file's as it was read (the files' table grows with the files read from here) */
    Z51SourceFile fs = r->files[file];
    const Z51SourceFile *f = &fs;
    uint8_t *inactive = NULL; /* marked on the file's first reading only */
    if (!f->inactive) {
        inactive = r->files[file].inactive = core_alloc_zero((size_t)f->nlines);
    }
    ifstate ifs[Z51_MAX_IF];
    int nif = 0, cdepth = 0, brace = 0;
    stack[depth] = file;
    for (int ln = 1; ln <= f->nlines; ln++) {
        size_t s = f->line_at[ln - 1], e = s;
        while (e < f->len && f->text[e] != '\n') {
            e++;
        }
        if (ln == f->nlines && s == e) {
            break; /* the empty line after the last newline */
        }
        bool active = nif == 0 || ifs[nif - 1].active;
        if (inactive) {
            inactive[ln - 1] = !active;
        }
        const char *p = f->text + s;
        while (p < f->text + e && (*p == ' ' || *p == '\t')) {
            p++;
        }
        if (!cdepth && p < f->text + e && *p == '#') {
            /* a directive: a blank line in the unit, its own copy to read */
            int ul = z51_unit_line(r, u, "", 0, file, ln);
            char line[1024];
            size_t len = (size_t)(f->text + e - p) < sizeof line - 1 ? (size_t)(f->text + e - p)
                                                                     : sizeof line - 1;
            memcpy(line, p, len);
            line[len] = 0;
            char *d = line + 1;
            while (*d == ' ' || *d == '\t') {
                d++;
            }
            const char *w = d;
            while (isalpha((unsigned char)*d)) {
                d++;
            }
            size_t wn = (size_t)(d - w);
            char *rest = d;
            while (*rest == ' ' || *rest == '\t') {
                rest++;
            }
            int col = (int)(p - (f->text + s)) + 1;
#define IS(x) (wn == strlen(x) && !strncmp(w, x, wn))
            if (inactive && nif && (IS("elif") || IS("else") || IS("endif"))) {
                inactive[ln - 1] = !ifs[nif - 1].parent; /* as its #if: read or not */
            }
            if (IS("ifdef") || IS("ifndef") || IS("if")) {
                bool v = false;
                if (IS("if")) {
                    int32_t x;
                    if (active && !pp_eval(r, rest, ul, false, &x)) {
                        z51_err_at(r, ul, col, "#if: cannot understand %s", rest);
                    } else {
                        v = active && x;
                    }
                } else {
                    const char *ns = rest;
                    size_t nn = 0;
                    while (z51_ident_char(ns[nn])) {
                        nn++;
                    }
                    if (!nn) {
                        z51_err_at(r, ul, col, "#%.*s needs a name", (int)wn, w);
                    }
                    v = z51_find_define(r, ns, nn, u, ul) != NULL;
                    if (IS("ifndef")) {
                        v = !v;
                    }
                }
                if (nif == Z51_MAX_IF) {
                    z51_err_at(r, ul, col, "#if nested too deep");
                } else {
                    ifs[nif].parent = active, ifs[nif].active = active && v, ifs[nif].taken = v;
                    ifs[nif].in_else = false, ifs[nif].line = ul;
                    nif++;
                }
            } else if (IS("elif")) {
                if (!nif || ifs[nif - 1].in_else) {
                    z51_err_at(r, ul, col, "#elif without #if");
                } else {
                    int32_t x = 0;
                    bool v = false;
                    if (ifs[nif - 1].parent && !ifs[nif - 1].taken) {
                        if (!pp_eval(r, rest, ul, false, &x)) {
                            z51_err_at(r, ul, col, "#elif: cannot understand %s", rest);
                        }
                        v = x != 0;
                    }
                    ifs[nif - 1].active = ifs[nif - 1].parent && !ifs[nif - 1].taken && v;
                    if (v) {
                        ifs[nif - 1].taken = true;
                    }
                }
            } else if (IS("else")) {
                if (!nif || ifs[nif - 1].in_else) {
                    z51_err_at(r, ul, col, "#else without #if");
                } else {
                    ifs[nif - 1].active = ifs[nif - 1].parent && !ifs[nif - 1].taken;
                    ifs[nif - 1].taken = true, ifs[nif - 1].in_else = true;
                }
            } else if (IS("endif")) {
                if (!nif) {
                    z51_err_at(r, ul, col, "#endif without #if");
                } else {
                    nif--;
                }
            } else if (!active) {
                /* other directives in an inactive part: nothing */
            } else if (IS("define")) {
                const char *ns = rest;
                size_t nn = 0;
                while (z51_ident_char(ns[nn])) {
                    nn++;
                }
                if (!nn || !z51_ident_start(ns[0])) {
                    z51_err_at(r, ul, col, "#define needs a name");
                } else {
                    const char *v = ns + nn;
                    while (*v == ' ' || *v == '\t') {
                        v++;
                    }
                    int32_t x = 0;
                    bool has = *v && *v != '\r' && !(v[0] == '/' && v[1] == '/');
                    if (has && !pp_eval(r, v, ul, true, &x)) {
                        z51_err_at(r, ul, col,
                                   "#define %.*s: a number or nothing (of numbers and #defines: "
                                   "a const or a var is not the preprocessor's)",
                                   (int)nn, ns);
                    } else {
                        if (z51_find_define(r, ns, nn, u, ul)) {
                            z51_diag_at(r, Z51_D_REDEFINE, ul, col, "%.*s defined again", (int)nn,
                                        ns);
                        }
                        z51_add_define(r, ns, nn, has, x, u, ul + 1);
                    }
                }
            } else if (IS("undef")) {
                const char *ns = rest;
                size_t nn = 0;
                while (z51_ident_char(ns[nn])) {
                    nn++;
                }
                for (int i = r->ndefs - 1; i >= 0; i--) {
                    Z51Define *dd = &r->defs[i];
                    if (strlen(dd->name) == nn && !strncmp(dd->name, ns, nn) && dd->unit == u &&
                        ul >= dd->from && ul < dd->to) {
                        dd->to = ul;
                        break;
                    }
                }
            } else if (IS("allow")) { /* D-11: diagnostics turned off on the next line */
                z51_allow(r, file, ln, col, rest, ul);
            } else if (IS("optimize")) { /* D-15: the mode of the function on the next line */
                z51_optimize_directive(r, u, ul, col, rest);
            } else if (IS("assert")) { /* D-18: checked once the program's names are known */
                z51_assert_directive(r, u, ul, col + (int)(rest - line), rest);
            } else if (IS("error") || IS("warning")) {
                char m[200];
                pp_quoted(rest, m, sizeof m);
                if (IS("error")) {
                    z51_err_at(r, ul, col, "%s", m);
                } else {
                    z51_warn_at(r, ul, col, "%s", m);
                }
            } else if (IS("include")) {
                char name[400], cmd[Z51_MAX_COMMANDS][400];
                int ncmds = pp_output(rest, cmd, Z51_MAX_COMMANDS);
                if (ncmds < 0 || (ncmds == 0 && (!pp_quoted(rest, name, sizeof name) ||
                                                 !pp_only_file(rest)))) {
                    z51_err_at(r, ul, col,
                               "#include \"file\", or #include output \"command\" | ...");
                } else {
                    const char *cmds[Z51_MAX_COMMANDS];
                    for (int i = 0; i < ncmds; i++) {
                        cmds[i] = cmd[i];
                    }
                    if (ncmds) {
                        snprintf(name, sizeof name, "%s", cmd[0]);   /* (for its messages) */
                    }
                    int inc = ncmds ? z51_command_output(r, file, cmds, ncmds, u, ul, col)
                                    : z51_find_file(r, file, name);
                    bool loop = false;
                    for (int i = 0; i <= depth; i++) {
                        loop |= stack[i] == inc;
                    }
                    if (inc < 0) {
                        if (!ncmds) {
                            z51_err_at(r, ul, col, "cannot read %s", name);
                        }
                    } else if (loop) {
                        z51_err_at(r, ul, col, "%s includes itself", name);
                    } else if (depth + 1 >= Z51_MAX_INCLUDE) {
                        z51_err_at(r, ul, col, "#include nested too deep");
                    } else {
                        int copy = r->pp_copy;
                        z51_note_insert(r, file, ln, col, inc, false);
                        r->pp_copy = ++r->ncopies; /* each #include is a copy of the file's lines */
                        pp_file(r, u, inc, depth + 1, stack);
                        r->pp_copy = copy;
                    }
                }
            } else {
                z51_err_at(r, ul, col, "unknown directive #%.*s", (int)wn, w);
            }
#undef IS
            continue;
        }
        if (!active) {
            z51_unit_line(r, u, "", 0, file, ln);
            continue;
        }
        int ul = z51_unit_line(r, u, f->text + s, e - s, file, ln);
        /* import "name" (at the top of the file): that module, now, with the defines in force */
        if (!cdepth && !brace && e - (size_t)(p - f->text) > 7 && !strncmp(p, "import", 6) &&
            (p[6] == ' ' || p[6] == '\t')) {
            const char *q = p + 6;
            while (*q == ' ' || *q == '\t') {
                q++;
            }
            char name[400];
            if (*q == '"' && pp_quoted(q, name, sizeof name)) {
                char file_name[420];
                snprintf(file_name, sizeof file_name, "%s.z51", name);
                const char *other = other_machine(r, name);
                int m = other ? -1 : z51_find_file(r, file, file_name);
                if (other) {
                    z51_err_at(r, ul, (int)(q - (f->text + s)) + 1,
                               "%s is a module of lib/%s: the program is for %s", name, other,
                               r->profile->name);
                } else if (m < 0) {
                    z51_err_at(r, ul, (int)(q - (f->text + s)) + 1, "cannot read %s", file_name);
                } else {
                    int mu = z51_load_unit(r, m, u, ul);
                    if (is_rom_module(r, name)) {
                        r->rom = true, r->rom_line = (Z51SourcePos){ file, ln, 0 };
                    }
                    Z51Unit *un = &r->units[u];
                    bool have = mu == u;
                    for (int i = 0; i < un->nimports; i++) {
                        have |= un->imports[i] == mu;
                    }
                    if (!have) {
                        un->imports =
                            z51_grow(un->imports, &un->capimports, un->nimports + 1, sizeof(int));
                        un->imports[un->nimports++] = mu;
                    }
                }
            }
        }
        /* braces, roughly: an import is only one at the top */
        for (const char *c = p; c < f->text + e && !cdepth; c++) {
            if (c[0] == '/' && c[1] == '/') {
                break;
            }
            if (*c == '{') {
                brace++;
            }
            if (*c == '}' && brace) {
                brace--;
            }
        }
        cdepth = comment_depth_after(f->text + s, e - s, cdepth);
    }
    if (nif) {
        z51_err_at(r, ifs[nif - 1].line, 1, "#if without #endif");
    }
}

/* a module: read and preprocessed once, the importer's defines in force at the import */
int z51_load_unit(Z51 *r, int file, int from_unit, int from_line)
{
    for (int i = 0; i < r->nunits; i++) {
        if (r->units[i].file == file) {
            return i;
        }
    }
    r->units = z51_grow(r->units, &r->capunits, r->nunits + 1, sizeof *r->units);
    int u = r->nunits++;
    memset(&r->units[u], 0, sizeof r->units[u]);
    r->units[u].file = file;
    if (from_unit >= 0) {
        int n = r->ndefs;
        for (int i = 0; i < n; i++) {
            Z51Define d = r->defs[i];
            if (d.unit == from_unit && from_line >= d.from && from_line < d.to) {
                z51_add_define(r, d.name, strlen(d.name), d.has_value, d.value, u, 0);
            }
        }
    }
    int saved = r->unit;
    r->unit = u;
    int stack[Z51_MAX_INCLUDE];
    pp_file(r, u, file, 0, stack);
    r->unit = saved;
    return u;
}
