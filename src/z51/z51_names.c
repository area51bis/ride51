/*
 * z51/z51_names.c - The program's names, for an editor (completion, hover, go to definition).
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- the names, for an editor */

/* Whether line `l` is a /// comment; `*text` its text after the /// and a space. */
static bool doc_line(const char *l, const char **text)
{
    while (*l == ' ' || *l == '\t') {
        l++;
    }
    if (strncmp(l, "///", 3)) {
        return false;
    }
    l += 3;
    *text = *l == ' ' ? l + 1 : l;
    return true;
}

/* The `count` /// lines from `l` on joined by spaces, an empty one ending a paragraph ('\n'),
 * appended to `out`; a command's line (`\image`, Doxygen's) is a line of its own. */
static void doc_join(const char *l, int count, CoreStrBuf *out)
{
    bool command = false;   /* the last line a command's */
    for (int i = 0; i < count; i++) {
        const char *t;
        doc_line(l, &t);
        const char *e = strchr(t, '\n');
        size_t len = e ? (size_t)(e - t) : strlen(t);
        l = e ? e + 1 : t + len;
        while (len && (t[len - 1] == '\r' || t[len - 1] == ' ')) {
            len--;
        }
        bool open = out->len && out->data[out->len - 1] != '\n';
        if (len == 0) {
            if (open) {
                core_strbuf_append_char(out, '\n');
            }
            command = false;
            continue;
        }
        bool is_command = t[0] == '\\';
        if (open) {
            core_strbuf_append_char(out, is_command || command ? '\n' : ' ');
        }
        core_strbuf_append(out, t, len);
        command = is_command;
    }
    if (out->len && out->data[out->len - 1] == '\n') {
        core_strbuf_truncate(out, out->len - 1);
    }
}

/* The /// lines right above line `line` (1-based) of `f`, joined (doc_join), in the arena; ""
 * when there are none. */
static const char *dsym_doc(Z51 *r, const Z51SourceFile *f, int line)
{
    const char *text;
    int first = line; /* the first of the /// lines right above (none: line) */
    while (first > 1 && doc_line(f->text + f->line_at[first - 2], &text)) {
        first--;
    }
    if (first == line) {
        return "";
    }
    CoreStrBuf doc;
    core_strbuf_init(&doc);
    doc_join(f->text + f->line_at[first - 1], line - first, &doc);
    const char *kept = z51_str_n(r, doc.data ? doc.data : "", doc.len);
    core_strbuf_fini(&doc);
    return kept;
}

void z51_module_doc(const char *text, CoreStrBuf *out)
{
    const char *l = text, *rest;
    int count = 0;
    while (doc_line(l, &rest)) {
        count++;
        const char *e = strchr(l, '\n');
        if (!e) {
            break;
        }
        l = e + 1;
    }
    doc_join(text, count, out);
}

static int dsym_add(Z51 *r, const char *name, int kind, int unit, int line, int col)
{
    r->dsyms = z51_grow(r->dsyms, &r->capdsyms, r->ndsyms + 1, sizeof *r->dsyms);
    Z51Symbol *d = &r->dsyms[r->ndsyms];
    memset(d, 0, sizeof *d);
    Z51SourcePos p = unit < 0 ? (Z51SourcePos){ -1, 0, 0 } : z51_unit_pos(r, unit, line);
    d->name = name, d->kind = kind, d->file = p.file, d->line = p.line, d->col = col;
    d->parent = d->members = -1;
    d->seen = unit == 0;
    d->doc = p.file >= 0 && p.line > 1 ? dsym_doc(r, &r->files[p.file], p.line) : "";
    return r->ndsyms++;
}

/* through pointers and arrays to a struct or bits: its symbol, -1 */
static int dsym_members(const Z51 *r, const int *of_type, int t)
{
    for (int guard = 0; t >= Z51_T_FIRST && t < r->ntypes && guard < 16; guard++) {
        const Z51TypeInfo *x = z51_ty(r, t);
        if (x->kind == Z51_TY_ARRAY || x->kind == Z51_TY_PTR) {
            t = x->elem;
        } else {
            return x->kind == Z51_TY_STRUCT || x->kind == Z51_TY_BITS ? of_type[t] : -1;
        }
    }
    return -1;
}

static void dsym_type(const Z51 *r, char *out, size_t n, int t)
{
    if (t < 0 || t >= r->ntypes || t == Z51_T_INT) {
        out[0] = 0;
    } else {
        snprintf(out, n, "%s", z51_tn(r, t));
    }
}

static void collect_names(Z51 *r)
{
    int *of_type = core_alloc(sizeof(int) * (size_t)(r->ntypes + 1));
    for (int t = 0; t < r->ntypes; t++) {
        of_type[t] = -1;
    }
    /* the types: struct, enum, bits, type */
    int first_type = r->ndsyms;
    for (int i = 0; i < r->ntnames; i++) {
        Z51TypeName *tn_ = &r->tnames[i];
        const Z51TypeInfo *x =
            tn_->type >= 0 && tn_->type < r->ntypes ? z51_ty(r, tn_->type) : NULL;
        int kind = tn_->alias                    ? Z51_SYMBOL_TYPE
                   : x && x->kind == Z51_TY_ENUM ? Z51_SYMBOL_ENUM
                   : x && x->kind == Z51_TY_BITS ? Z51_SYMBOL_BITS
                                                 : Z51_SYMBOL_STRUCT;
        int d = dsym_add(r, tn_->name, kind, tn_->unit, tn_->line, tn_->col);
        r->dsyms[d].seen = z51_visible_from(r, tn_->unit, tn_->priv, 0);
        if (tn_->alias) {
            dsym_type(r, r->dsyms[d].type, sizeof r->dsyms[d].type, tn_->type);
        } else if (x) {
            of_type[tn_->type] = d;
        }
    }
    for (int i = 0; i < r->ntnames; i++) { /* the members, after each type */
        Z51TypeName *tn_ = &r->tnames[i];
        int d = first_type + i;
        if (tn_->alias) {
            r->dsyms[d].members = dsym_members(r, of_type, tn_->type);
            continue;
        }
        if (tn_->type < 0 || tn_->type >= r->ntypes) {
            continue;
        }
        const Z51TypeInfo *x = z51_ty(r, tn_->type);
        for (int k = 0; k < x->nfields; k++) {
            int f = dsym_add(r, x->fields[k].name, Z51_SYMBOL_FIELD, x->unit, x->fields[k].line,
                             x->fields[k].col);
            r->dsyms[f].parent = d, r->dsyms[f].seen = r->dsyms[d].seen;
            if (x->kind == Z51_TY_BITS) {
                snprintf(r->dsyms[f].type, sizeof r->dsyms[f].type, "%d bit%s", x->fields[k].width,
                         x->fields[k].width == 1 ? "" : "s");
            } else {
                dsym_type(r, r->dsyms[f].type, sizeof r->dsyms[f].type, x->fields[k].type);
            }
            r->dsyms[f].members = dsym_members(r, of_type, x->fields[k].type);
        }
        if (x->kind == Z51_TY_ENUM) {
            r->dsyms[d].members = d;
            for (int k = 0; k < x->nvals; k++) {
                int v = dsym_add(r, x->vals[k].name, Z51_SYMBOL_ENUMVAL, x->unit, x->line, x->col);
                r->dsyms[v].parent = d, r->dsyms[v].seen = r->dsyms[d].seen;
                if (!x->exprs) {
                    snprintf(r->dsyms[v].type, sizeof r->dsyms[v].type, "%d",
                             (int)x->vals[k].value);
                }
            }
        }
    }
    /* constants, variables, functions; then each function's parameters and locals */
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        int kind = s->kind == Z51_S_FN    ? Z51_SYMBOL_FN
                   : s->kind == Z51_S_VAR ? Z51_SYMBOL_VAR
                                          : Z51_SYMBOL_CONST;
        int d = dsym_add(r, s->name, kind, s->unit, s->line, s->col);
        Z51Symbol *o = &r->dsyms[d];
        o->seen = z51_visible_from(r, s->unit, s->priv, 0);
        if (kind == Z51_SYMBOL_FN) {
            Z51Fn *f = s->f;
            dsym_type(r, o->type, sizeof o->type, f->rtype == Z51_T_VOID ? -1 : f->rtype);
            size_t k = 0;
            for (int p = 0; p < f->nparams && k + 1 < sizeof o->params; p++) {
                k +=
                    (size_t)snprintf(o->params + k, sizeof o->params - k, "%s%s: %s%s%s",
                                     p ? ", " : "", f->params[p].name, z51_tn(r, f->params[p].type),
                                     f->params[p].def_text ? " = " : "",
                                     f->params[p].def_text ? f->params[p].def_text : "");
            }
            o->members = dsym_members(r, of_type, f->rtype);
            if (f->body) {
                o->from = z51_unit_pos(r, f->unit, f->body->line).line,
                o->to = z51_unit_pos(r, f->unit, f->body->end_line).line;
            }
            int from = o->from, to = o->to;
            for (int p = 0; p < f->nparams; p++) {
                int q = dsym_add(r, f->params[p].name, Z51_SYMBOL_PARAM, f->unit, f->params[p].line,
                                 f->params[p].col);
                dsym_type(r, r->dsyms[q].type, sizeof r->dsyms[q].type, f->params[p].type);
                r->dsyms[q].parent = d, r->dsyms[q].from = from, r->dsyms[q].to = to,
                r->dsyms[q].seen = false;
                r->dsyms[q].members = dsym_members(r, of_type, f->params[p].type);
            }
            for (int l = 0; l < f->nlocals; l++) {
                Z51Sym *v = f->locals[l];
                if (v->name[0] == '@' || v->copy) {
                    continue; /* the compiler's own; an inline fn's, copied */
                }
                bool is_param = false;
                for (int p = 0; p < f->nparams; p++) {
                    is_param |= f->params[p].var == v;
                }
                if (is_param) {
                    continue;
                }
                int q = dsym_add(r, v->name, Z51_SYMBOL_LOCAL, f->unit, v->line, v->col);
                dsym_type(r, r->dsyms[q].type, sizeof r->dsyms[q].type, v->type);
                r->dsyms[q].parent = d, r->dsyms[q].seen = false;
                r->dsyms[q].from = r->dsyms[q].line;
                r->dsyms[q].to = v->scope_end ? z51_unit_pos(r, f->unit, v->scope_end).line : to;
                r->dsyms[q].members = dsym_members(r, of_type, v->type);
            }
        } else {
            dsym_type(r, o->type, sizeof o->type, s->type);
            if (kind == Z51_SYMBOL_CONST && s->state == 2 &&
                (!o->type[0] || s->type < Z51_T_FIRST) && s->type != Z51_T_REAL) {
                size_t at = strlen(o->type);
                snprintf(o->type + at, sizeof o->type - at, "%s%d", at ? " = " : "",
                         (int)s->value);
            }
            o->members = dsym_members(r, of_type, s->type);
        }
    }
    for (int i = 0; i < r->ndsyms;
         i++) { /* a /// above a function or a type is not its parameters' and fields' */
        Z51Symbol *d = &r->dsyms[i];
        if (d->parent >= 0 && d->parent != i && r->dsyms[d->parent].line == d->line &&
            r->dsyms[d->parent].file == d->file) {
            d->doc = "";
        }
    }
    core_free(of_type);
}

bool z51_analyze_file(Z51 *r, const char *path)
{
    int f = z51_load_file(r, path);
    if (f < 0) {
        return false;
    }
    z51_predefine(r);
    z51_load_unit(r, f, -1, 0);
    for (int u = 0; u < r->nunits; u++) {
        z51_prescan(r, u);
    }
    for (int u = 0; u < r->nunits; u++) {
        z51_parse_unit(r, u);
    }
    z51_check_program(r); /* also after errors: as far as it can */
    collect_names(r);
    return true;
}
