/*
 * z51/z51_util.c - Allocation, text and messages.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void *z51_grow(void *p, int *cap, int need, size_t size)
{
    if (need <= *cap) {
        return p;
    }
    int n = *cap ? *cap * 2 : 16;
    while (n < need) {
        n *= 2;
    }
    *cap = n;
    return core_realloc(p, (size_t)n * size);
}

void *z51_alloc(Z51 *r, size_t n)
{
    return core_arena_alloc_zero_aligned(&r->arena, n, CORE_MAX_ALIGN);
}

char *z51_str_n(Z51 *r, const char *s, size_t n)
{
    return core_arena_strndup(&r->arena, s, n);
}

char *z51_str(Z51 *r, const char *s)
{
    return z51_str_n(r, s, strlen(s));
}

char *z51_strf(Z51 *r, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return z51_str(r, buf);
}

/* a cast of `value` to `type` as a message shows it: (word)y for a name, (word)(...) for more */
const char *z51_cast_text(Z51 *r, const char *type, const Z51Node *value)
{
    return value && value->kind == Z51_N_NAME ? z51_strf(r, "(%s)%s", type, value->name)
                                              : z51_strf(r, "(%s)(...)", type);
}

int z51_lower(int c)
{
    return tolower((unsigned char)c);
}
bool z51_eq_nocase(const char *a, const char *b)
{
    while (*a && z51_lower(*a) == z51_lower(*b)) {
        a++, b++;
    }
    return !*a && !*b;
}
int z51_nocase_n(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int x = z51_lower(a[i]), y = z51_lower(b[i]);
        if (x != y || !x) {
            return x - y;
        }
    }
    return 0;
}
bool z51_ident_start(int c)
{
    return isalpha((unsigned char)c) || c == '_';
}
bool z51_ident_char(int c)
{
    return isalnum((unsigned char)c) || c == '_';
}

/* a unit's line as the file's */
Z51SourcePos z51_unit_pos(const Z51 *r, int u, int line)
{
    if (u < 0 || u >= r->nunits) {
        return (Z51SourcePos){ -1, line, 0 };
    }
    const Z51Unit *un = &r->units[u];
    if (line >= 1 && line <= un->nmap) {
        return un->map[line - 1];
    }
    if (un->nmap && line > un->nmap) {
        return (Z51SourcePos){ un->map[un->nmap - 1].file, un->map[un->nmap - 1].line + 1, 0 };
    }
    return (Z51SourcePos){ un->file, line, 0 };
}

enum { MSG_ERROR, MSG_WARNING, MSG_INFO };

static void vmsg(Z51 *r, int kind, Z51SourcePos at, int col, const char *fmt, va_list ap)
{
    bool warning = kind == MSG_WARNING;
    if (r->quiet) {
        return;
    }
    if (kind == MSG_ERROR) {
        r->nerrors++;
        if (r->nerrors > Z51_MAX_ERRORS) {
            return;
        }
    }
    r->msgs = z51_grow(r->msgs, &r->capmsgs, r->nmsgs + 1, sizeof *r->msgs);
    Z51Message *m = &r->msgs[r->nmsgs++];
    m->file_id = at.file >= 0 && at.file < r->nfiles ? at.file : -1;
    m->file = m->file_id >= 0 ? r->files[at.file].path : "";
    m->line = at.line, m->col = col;
    m->warning = warning;
    m->info = kind == MSG_INFO;
    vsnprintf(m->text, sizeof m->text, fmt, ap);
}

/* at a line of the current unit */
void z51_err_at(Z51 *r, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vmsg(r, MSG_ERROR, z51_unit_pos(r, r->unit, line), col, fmt, ap);
    va_end(ap);
}
void z51_warn_at(Z51 *r, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vmsg(r, MSG_WARNING, z51_unit_pos(r, r->unit, line), col, fmt, ap);
    va_end(ap);
}
/* at a line of a file */
void z51_err_file(Z51 *r, int file, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vmsg(r, MSG_ERROR, (Z51SourcePos){ file, line, 0 }, col, fmt, ap);
    va_end(ap);
}

void z51_info_file(Z51 *r, int file, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vmsg(r, MSG_INFO, (Z51SourcePos){ file, line, 0 }, col, fmt, ap);
    va_end(ap);
}

void z51_warn_file(Z51 *r, int file, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vmsg(r, MSG_WARNING, (Z51SourcePos){ file, line, 0 }, col, fmt, ap);
    va_end(ap);
}

/* ---- Diagnostics with a name and #allow (D-11) ---- */

static const struct {
    const char *name;
    bool error;
} diags[Z51_D_COUNT] = {
    [Z51_D_UNINIT] = { "uninit", true },
    [Z51_D_SHORT_LIST] = { "short-list", false },
    [Z51_D_LOCAL_INIT] = { "local-init", false },
    [Z51_D_LITERAL_COPY] = { "literal-copy", false },
    [Z51_D_WIDEN] = { "widen", false },
    [Z51_D_MISSING_CASE] = { "missing-case", false },
    [Z51_D_NEVER_RUNS] = { "never-runs", false },
    [Z51_D_IMM_SLOWER] = { "imm-slower", false },
    [Z51_D_IMM_UNREAD] = { "imm-unread", false },
    [Z51_D_CONTENDED] = { "contended", false },
    [Z51_D_REDEFINE] = { "redefine", false },
};

/* whether an #allow turns d off at that line (and so it is used) */
static bool allowed(Z51 *r, Z51Diag d, Z51SourcePos at)
{
    for (int i = 0; i < r->nallows; i++) {
        Z51Allow *a = &r->allows[i];
        if (a->file == at.file && a->line == at.line && (a->mask & (1u << d))) {
            a->used |= 1u << d;
            return true;
        }
    }
    return false;
}

static void vdiag(Z51 *r, Z51Diag d, Z51SourcePos at, int col, const char *fmt, va_list ap)
{
    char text[sizeof((Z51Message *)0)->text];
    if (allowed(r, d, at)) {
        return;
    }
    vsnprintf(text, sizeof text, fmt, ap);
    size_t n = strlen(text);
    snprintf(text + n, sizeof text - n, " [%s]", diags[d].name);
    if (diags[d].error) {
        z51_err_file(r, at.file, at.line, col, "%s", text);
    } else {
        z51_warn_file(r, at.file, at.line, col, "%s", text);
    }
}

void z51_diag_at(Z51 *r, Z51Diag d, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vdiag(r, d, z51_unit_pos(r, r->unit, line), col, fmt, ap);
    va_end(ap);
}

void z51_diag_file(Z51 *r, Z51Diag d, int file, int line, int col, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vdiag(r, d, (Z51SourcePos){ file, line, 0 }, col, fmt, ap);
    va_end(ap);
}

bool z51_allow(Z51 *r, int file, int line, int col, const char *names, int ul)
{
    unsigned mask = 0;
    const char *p = names;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == ',') {
            p++;
        }
        if (!*p || *p == '\r' || (p[0] == '/' && p[1] == '/')) {
            break;
        }
        const char *w = p;
        while (isalnum((unsigned char)*p) || *p == '-') {
            p++;
        }
        size_t n = (size_t)(p - w);
        int d = 0;
        while (d < Z51_D_COUNT && (strlen(diags[d].name) != n || strncmp(diags[d].name, w, n))) {
            d++;
        }
        if (!n || d == Z51_D_COUNT) {
            z51_err_at(r, ul, col, "#allow: %.*s is not a diagnostic's name (uninit, short-list, "
                                   "local-init, widen, missing-case, ...)",
                       n ? (int)n : 1, n ? w : p);
            return false;
        }
        mask |= 1u << d;
    }
    if (!mask) {
        z51_err_at(r, ul, col, "#allow needs a diagnostic's name: #allow uninit");
        return false;
    }
    r->allows = z51_grow(r->allows, &r->capallows, r->nallows + 1, sizeof *r->allows);
    Z51Allow *a = &r->allows[r->nallows++];
    a->file = file, a->line = line + 1, a->col = col;
    a->mask = mask, a->used = 0;
    return true;
}

void z51_allows_unused(Z51 *r)
{
    for (int i = 0; i < r->nallows; i++) {
        const Z51Allow *a = &r->allows[i];
        unsigned left = a->mask & ~a->used;
        for (int d = 0; d < Z51_D_COUNT; d++) {
            if (left & (1u << d)) {
                z51_warn_file(r, a->file, a->line - 1, a->col,
                              "#allow %s: nothing to turn off on the next line", diags[d].name);
            }
        }
    }
}

/* ---- Registers in signatures ---- */

const char *const z51_reg_names[] = { "",   "a",  "b",  "c",  "d",     "e",    "h", "l",
                                      "hl", "de", "bc", "ix", "carry", "zero", "x", "y",
                                      "ax", "axy" };

int z51_reg_mask(int r)
{
    static const int m[] = { 0,     1,   2, 4, 8,   16,  32, 64, 32 | 64, 8 | 16, 2 | 4,
                             128,   0,   0, 256, 512, 1 | 256, 1 | 256 | 512 };
    return m[r];
}

bool z51_reg_is_byte(int r)
{
    return (r >= Z51_R_A && r <= Z51_R_L) || r == Z51_R_X || r == Z51_R_Y;
}

bool z51_reg_is_word(int r)
{
    return (r >= Z51_R_HL && r <= Z51_R_IX) || r == Z51_R_AX;
}

int z51_log2_exact(int32_t v)
{
    if (v <= 0 || (v & (v - 1))) {
        return -1;
    }
    int k = 0;
    while (v > 1) {
        v >>= 1, k++;
    }
    return k;
}
