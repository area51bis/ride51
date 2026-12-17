/*
 * z51/z51_json.c - The debug information and the program's names as JSON,
 * for debuggers and editors that run the compiler as a program (z51
 * --debug, --symbols).
 */
#include "z51/z51_internal.h"

#include "core/json.h"
#include "core/str.h"

#include <string.h>

static void key(CoreJsonWriter *w, const char *k)
{
    core_json_write_key(w, core_str_from_cstr(k));
}

static void string(CoreJsonWriter *w, const char *k, const char *v)
{
    key(w, k);
    core_json_write_string(w, core_str_from_cstr(v ? v : ""));
}

static void integer(CoreJsonWriter *w, const char *k, int64_t v)
{
    key(w, k);
    core_json_write_integer(w, v);
}

static void files(CoreJsonWriter *w, const Z51 *r)
{
    key(w, "files");
    core_json_write_begin_array(w);
    for (size_t i = 0; i < z51_file_count(r); i++) {
        core_json_write_string(w, core_str_from_cstr(z51_file_name(r, (int)i)));
    }
    core_json_write_end_array(w);
}

static void variable(CoreJsonWriter *w, const Z51DebugVar *v, bool local)
{
    core_json_write_begin_object(w);
    string(w, "name", v->name);
    integer(w, "type", v->type);
    integer(w, "address", v->addr);
    if (!local) {
        integer(w, "bank", v->bank);
    }
    if (local && v->param) {
        key(w, "parameter"), core_json_write_bool(w, true);
    }
    if (v->reg) {
        string(w, "register", v->reg);
        if (v->live_lo || v->live_hi) {
            key(w, "live");
            core_json_write_begin_array(w);
            core_json_write_integer(w, v->live_lo), core_json_write_integer(w, v->live_hi);
            core_json_write_end_array(w);
        }
    }
    if (v->gone) {
        key(w, "gone"), core_json_write_bool(w, true);
    }
    core_json_write_end_object(w);
}

static void types(CoreJsonWriter *w, const Z51 *r)
{
    static const char *const KIND[] = { [Z51_DEBUG_BYTE] = "byte",   [Z51_DEBUG_WORD] = "word",
                                        [Z51_DEBUG_BOOL] = "bool",   [Z51_DEBUG_PTR] = "pointer",
                                        [Z51_DEBUG_ARRAY] = "array", [Z51_DEBUG_STRUCT] = "struct",
                                        [Z51_DEBUG_ENUM] = "enum" };
    const Z51DebugType *dt;
    size_t n = z51_debug_types(r, &dt);
    key(w, "types");
    core_json_write_begin_array(w);
    for (size_t i = 0; i < n; i++) {
        const Z51DebugType *x = &dt[i];
        core_json_write_begin_object(w);
        string(w, "kind", KIND[x->kind]);
        if (x->name) {
            string(w, "name", x->name);
        }
        integer(w, "size", x->size);
        if (x->kind == Z51_DEBUG_PTR || x->kind == Z51_DEBUG_ARRAY) {
            integer(w, "element", x->elem);
        }
        if (x->kind == Z51_DEBUG_ARRAY) {
            integer(w, "count", x->n);
        }
        if (x->kind == Z51_DEBUG_STRUCT) {
            key(w, "fields");
            core_json_write_begin_array(w);
            for (int k = 0; k < x->nfields; k++) {
                core_json_write_begin_object(w);
                string(w, "name", x->fields[k].name);
                integer(w, "type", x->fields[k].type);
                integer(w, "offset", x->fields[k].off);
                core_json_write_end_object(w);
            }
            core_json_write_end_array(w);
        }
        if (x->kind == Z51_DEBUG_ENUM) {
            key(w, "values");
            core_json_write_begin_array(w);
            for (int k = 0; k < x->nvalues; k++) {
                core_json_write_begin_object(w);
                string(w, "name", x->values[k].name);
                integer(w, "value", x->values[k].value);
                core_json_write_end_object(w);
            }
            core_json_write_end_array(w);
        }
        core_json_write_end_object(w);
    }
    core_json_write_end_array(w);
}

char *z51_debug_json(const Z51 *r)
{
    CoreStrBuf out;
    CoreJsonWriter w;
    const Z51DebugVar *gl;
    const Z51DebugFunc *fs;
    const Z51LineCost *cs;
    size_t ng = z51_debug_globals(r, &gl), nf = z51_debug_funcs(r, &fs);
    size_t nc = z51_line_costs(r, &cs);
    core_strbuf_init(&out);
    core_json_writer_init(&w, &out, 2);
    core_json_write_begin_object(&w);
    key(&w, "banked"), core_json_write_bool(&w, z51_has_banks(r));
    key(&w, "banks_rom"), core_json_write_bool(&w, z51_has_banks(r) && r->profile->banks->rom);
    int bits = 0;   /* (a bank's bytes: 2^bits) */
    while (r->profile->banks && 1 << bits < (int)r->profile->banks->size) {
        bits++;
    }
    integer(&w, "bank_bits", bits ? bits : 14);
    integer(&w, "start", z51_start(r));
    files(&w, r);
    types(&w, r);
    key(&w, "globals");
    core_json_write_begin_array(&w);
    for (size_t i = 0; i < ng; i++) {
        variable(&w, &gl[i], false);
    }
    core_json_write_end_array(&w);
    key(&w, "functions");
    core_json_write_begin_array(&w);
    for (size_t i = 0; i < nf; i++) {
        const Z51DebugFunc *f = &fs[i];
        core_json_write_begin_object(&w);
        string(&w, "name", f->name);
        integer(&w, "file", f->file);
        integer(&w, "line", f->line);
        integer(&w, "low", f->lo);
        integer(&w, "high", f->hi);
        integer(&w, "bank", f->bank);
        if (f->far >= 0) {
            integer(&w, "far_low", f->far);
            integer(&w, "far_high", f->far_end);
            integer(&w, "far_bank", f->far_bank);
        }
        if (f->interrupt) {
            key(&w, "interrupt"), core_json_write_bool(&w, true);
        }
        key(&w, "variables");
        core_json_write_begin_array(&w);
        for (int k = 0; k < f->nvars; k++) {
            variable(&w, &f->vars[k], true);
        }
        core_json_write_end_array(&w);
        core_json_write_end_object(&w);
    }
    core_json_write_end_array(&w);
    key(&w, "lines"); /* the line table: each source line's code */
    core_json_write_begin_array(&w);
    for (size_t i = 0; i < z51_line_count(r); i++) {
        const Z51Line *l = z51_line_at(r, i);
        core_json_write_begin_object(&w);
        integer(&w, "file", l->file);
        integer(&w, "line", l->line);
        integer(&w, "address", l->address);
        integer(&w, "length", l->length);
        if (l->bank >= 0) {
            integer(&w, "bank", l->bank);
        }
        if (l->copy) {
            integer(&w, "copy", l->copy);
        }
        core_json_write_end_object(&w);
    }
    core_json_write_end_array(&w);
    key(&w, "tstates");
    core_json_write_begin_array(&w);
    for (size_t i = 0; i < nc; i++) {
        core_json_write_begin_object(&w);
        integer(&w, "file", cs[i].file);
        integer(&w, "line", cs[i].line);
        integer(&w, "lo", cs[i].lo);
        integer(&w, "hi", cs[i].hi);
        core_json_write_end_object(&w);
    }
    core_json_write_end_array(&w);
    core_json_write_end_object(&w);
    core_strbuf_append_char(&out, '\n');
    return core_strbuf_detach(&out);
}

char *z51_symbols_json(const Z51 *r)
{
    static const char *const KIND[] = {
        [Z51_SYMBOL_FN] = "fn",           [Z51_SYMBOL_VAR] = "var",
        [Z51_SYMBOL_CONST] = "const",     [Z51_SYMBOL_STRUCT] = "struct",
        [Z51_SYMBOL_ENUM] = "enum",       [Z51_SYMBOL_BITS] = "bits",
        [Z51_SYMBOL_TYPE] = "type",       [Z51_SYMBOL_FIELD] = "field",
        [Z51_SYMBOL_ENUMVAL] = "enumval", [Z51_SYMBOL_PARAM] = "param",
        [Z51_SYMBOL_LOCAL] = "local"
    };
    CoreStrBuf out;
    CoreJsonWriter w;
    core_strbuf_init(&out);
    core_json_writer_init(&w, &out, 2);
    core_json_write_begin_object(&w);
    files(&w, r);
    key(&w, "symbols");
    core_json_write_begin_array(&w);
    for (size_t i = 0; i < z51_symbol_count(r); i++) {
        const Z51Symbol *d = z51_symbol_at(r, i);
        core_json_write_begin_object(&w);
        string(&w, "name", d->name);
        string(&w, "kind", KIND[d->kind]);
        if (d->type[0]) {
            string(&w, "type", d->type);
        }
        if (d->params[0] || d->kind == Z51_SYMBOL_FN) {
            string(&w, "params", d->params);
        }
        integer(&w, "file", d->file);
        integer(&w, "line", d->line);
        integer(&w, "col", d->col);
        if (d->from || d->to) {
            integer(&w, "from", d->from);
            integer(&w, "to", d->to);
        }
        if (d->parent >= 0) {
            integer(&w, "parent", d->parent);
        }
        if (d->members >= 0) {
            integer(&w, "members", d->members);
        }
        if (d->seen) {
            key(&w, "seen"), core_json_write_bool(&w, true);
        }
        if (d->doc[0]) {
            string(&w, "doc", d->doc);
        }
        core_json_write_end_object(&w);
    }
    core_json_write_end_array(&w);
    core_json_write_end_object(&w);
    core_strbuf_append_char(&out, '\n');
    return core_strbuf_detach(&out);
}
