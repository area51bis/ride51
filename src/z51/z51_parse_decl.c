/*
 * z51/z51_parse_decl.c - The parser: declarations, the prescan of type names, units.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool is_private(const char *name)
{
    return name[0] == '_';
}

int z51_sym_bank(const Z51Sym *s)
{
    return s && s->bd ? s->bd->bank : -1;
}
int z51_fn_bank(const Z51Fn *f)
{
    return f ? z51_sym_bank(f->s) : -1;
}

static bool add_global(Z51 *r, Z51Sym *s)
{
    s->priv = is_private(s->name);
    s->bd = r->cur_bd;
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *o = r->syms[i];
        if (strcmp(o->name, s->name)) {
            continue;
        }
        bool clash = o->unit == s->unit || (!o->priv && !s->priv);
        if (!clash) {
            continue;
        }
        Z51SourcePos p = z51_unit_pos(r, o->unit, o->line);
        if (p.file >= 0 && p.file != z51_unit_pos(r, s->unit, s->line).file) {
            z51_err_at(r, s->line, s->col, "%s is defined twice (also in %s, line %d)", s->name,
                       r->files[p.file].path, p.line);
        } else {
            z51_err_at(r, s->line, s->col, "%s is defined twice (also on line %d)", s->name,
                       p.line);
        }
        return false;
    }
    r->syms = z51_grow(r->syms, &r->capsyms, r->nsyms + 1, sizeof *r->syms);
    r->syms[r->nsyms++] = s;
    return true;
}

static void decl_const(Z51 *r)
{
    z51_next(r);
    Z51Token nt = r->tok;
    const char *name = z51_ident(r, "a name");
    if (!name) {
        z51_skip_line(r);
        return;
    }
    Z51Sym *s = z51_alloc(r, sizeof *s);
    s->kind = Z51_S_CONST, s->name = name, s->type = Z51_T_INT;
    s->unit = r->unit, s->line = nt.line, s->col = nt.col;
    if (z51_accept(r, ':')) {
        s->type = z51_parse_type(r);
        if (s->type < 0) {
            z51_skip_line(r);
            return;
        }
        s->typed = true;
    }
    if (!z51_expect(r, '=')) {
        z51_skip_line(r);
        return;
    }
    s->e = z51_expr(r);
    if (!s->e) {
        z51_skip_line(r);
        return;
    }
    add_global(r, s);
    z51_end_of_statement(r);
}

static void decl_var(Z51 *r)
{
    z51_next(r);
    Z51Token nt = r->tok;
    const char *name = z51_ident(r, "a name");
    if (!name) {
        z51_skip_line(r);
        return;
    }
    Z51Sym *s = z51_new_var(r, name, nt.line, nt.col);
    Z51Node *init = NULL, *at = NULL, *align = NULL;
    if (z51_accept(r, ':')) {
        s->type = z51_parse_type(r);
        if (s->type < 0) {
            z51_skip_line(r);
            return;
        }
    }
    for (;;) {
        if (z51_accept(r, '=')) {
            init = z51_expr(r);
        } else if (z51_accept(r, '@')) {
            at = z51_expr(r);
        } else if (z51_is_word(&r->tok, "align")) {
            z51_next(r), align = z51_expr(r);
        } else {
            break;
        }
    }
    if (s->type < 0 && !init) {
        z51_err_at(r, nt.line, nt.col, "%s needs a type", name);
        z51_skip_line(r);
        return;
    }
    s->e = init, s->at_e = at, s->align_e = align;
    add_global(r, s);
    z51_end_of_statement(r);
}

static void decl_fn(Z51 *r, bool is_asm, bool interrupt)
{
    z51_next(r);
    Z51Token nt = r->tok;
    const char *name = z51_ident(r, "the function's name");
    if (!name) {
        z51_skip_line(r);
        return;
    }
    Z51Fn *f = z51_alloc(r, sizeof *f);
    Z51Sym *s = z51_alloc(r, sizeof *s);
    s->kind = Z51_S_FN, s->name = name, s->f = f;
    s->unit = r->unit, s->line = nt.line, s->col = nt.col;
    f->s = s, f->is_asm = is_asm, f->unit = r->unit, f->interrupt = interrupt;
    if (!z51_expect(r, '(')) {
        z51_skip_line(r);
        return;
    }
    if (!z51_is_op(&r->tok, ')')) {
        do {
            Z51Token pt = r->tok;
            const char *pn = z51_ident(r, "a parameter's name");
            if (!pn || !z51_expect(r, ':')) {
                z51_skip_line(r);
                return;
            }
            int type = z51_parse_type(r);
            if (type < 0) {
                z51_skip_line(r);
                return;
            }
            int reg = Z51_R_NONE;
            if (z51_is_word(&r->tok, "in")) {
                z51_next(r);
                reg = z51_parse_reg(r, false);
                if (reg < 0) {
                    z51_skip_line(r);
                    return;
                }
            }
            bool imm = false;
            if (z51_is_word(&r->tok, "imm")) { /* its value in the code (D-071) */
                Z51Token it = r->tok;
                z51_next(r);
                imm = true;
                if (reg) {
                    z51_err_at(r, it.line, it.col,
                               "%s is imm: its value is in the code, in no register", pn);
                    reg = Z51_R_NONE;
                }
            }
            if (f->nparams == Z51_MAX_PARAMS) {
                z51_err_at(r, pt.line, pt.col, "more than %d parameters", Z51_MAX_PARAMS);
                z51_skip_line(r);
                return;
            }
            for (int i = 0; i < f->nparams; i++) {
                if (!strcmp(f->params[i].name, pn)) {
                    z51_err_at(r, pt.line, pt.col, "two parameters called %s", pn);
                }
            }
            Z51Node *def = NULL;
            const char *def_text = NULL;
            if (z51_is_op(&r->tok, '=')) {
                z51_next(r);
                const char *from = r->tok.s;
                def = z51_expr(r);
                if (!def) {
                    z51_skip_line(r);
                    return;
                }
                const char *to = r->tok.s;
                if (from && to && to > from && to - from < 100) {
                    while (to > from && isspace((unsigned char)to[-1])) {
                        to--;
                    }
                    def_text = z51_strf(r, "%.*s", (int)(to - from), from);
                }
            } else if (f->nparams && f->params[f->nparams - 1].def) {
                z51_err_at(
                    r, pt.line, pt.col,
                    "%s needs a value (= ...): the parameters after one with a value have one too",
                    pn);
            }
            Z51Param *p = &f->params[f->nparams++];
            memset(p, 0, sizeof *p);
            p->name = pn, p->type = type, p->reg = reg, p->line = pt.line, p->col = pt.col;
            p->def = def, p->def_text = def_text, p->imm = imm;
        } while (z51_accept(r, ','));
    }
    if (!z51_expect(r, ')')) {
        z51_skip_line(r);
        return;
    }
    f->rtype = Z51_T_VOID;
    if (z51_accept(r, ':')) {
        f->rtype = z51_parse_type(r);
        if (f->rtype < 0) {
            z51_skip_line(r);
            return;
        }
        if (z51_is_word(&r->tok, "in")) {
            z51_next(r);
            f->rreg = z51_parse_reg(r, true);
            if (f->rreg < 0) {
                z51_skip_line(r);
                return;
            }
        }
    }
    if (z51_is_word(&r->tok, "keeps")) {
        z51_next(r);
        do {
            Z51Token kt = r->tok;
            int k = z51_parse_reg(r, false);
            if (k < 0) {
                z51_skip_line(r);
                return;
            }
            if (!z51_reg_is_word(k)) {
                z51_err_at(r, kt.line, kt.col, "keeps takes register pairs (BC, DE, HL, IX)");
            }
            f->keeps |= z51_reg_mask(k);
        } while (z51_accept(r, ','));
    }
    add_global(r, s);
    r->fns = z51_grow(r->fns, &r->capfns, r->nfns + 1, sizeof *r->fns);
    r->fns[r->nfns++] = f;
    if (is_asm) {
        if (!z51_is_op(&r->tok, '{')) {
            if (r->tok.kind != Z51_TK_NL && r->tok.kind != Z51_TK_EOF) {
                z51_expected(r, "'{' (or nothing: a routine of an import asm)");
                z51_skip_line(r);
                return;
            }
            f->external = true; /* its label is in an assembly file */
        } else {
            z51_raw_block(r, f, &f->asm_text, &f->asm_line);
        }
    } else {
        r->parsing = f;
        f->body = z51_block(r);
        r->parsing = NULL;
    }
    z51_end_of_statement(r);
}

/* struct Name { field: T ... } */
static void decl_struct(Z51 *r)
{
    z51_next(r);
    Z51Token nt = r->tok;
    int type = z51_named_type(r, &nt);
    if (!z51_ident(r, "the struct's name")) {
        z51_skip_line(r);
        return;
    }
    if (type < 0) { /* the prescan did not see it: inside a block left open */
        z51_err_at(r, nt.line, nt.col, "%.*s is declared inside a block (is a } missing above?)",
                   nt.n, nt.s);
        z51_skip_line(r);
        return;
    }
    Z51TypeInfo *t = z51_ty(r, type);
    if (t->kind != Z51_TY_PENDING) {
        z51_err_at(r, nt.line, nt.col, "%.*s is defined twice", nt.n, nt.s);
        z51_skip_line(r);
        return;
    }
    t->kind = Z51_TY_STRUCT, t->name = z51_str_n(r, nt.s, (size_t)nt.n), t->line = nt.line,
    t->col = nt.col;
    if (!z51_expect(r, '{')) {
        z51_skip_line(r);
        return;
    }
    Z51Field fs[128];
    int n = 0;
    for (;;) {
        z51_skip_nl(r);
        if (z51_accept(r, '}')) {
            break;
        }
        Z51Token ft = r->tok;
        const char *f = z51_ident(r, "a field's name");
        if (!f || !z51_expect(r, ':')) {
            z51_skip_line(r);
            return;
        }
        int ftype = z51_parse_type(r);
        if (ftype < 0) {
            z51_skip_line(r);
            return;
        }
        for (int i = 0; i < n; i++) {
            if (!strcmp(fs[i].name, f)) {
                z51_err_at(r, ft.line, ft.col, "two fields called %s", f);
            }
        }
        if (n < 128) {
            fs[n++] = (Z51Field){ f, ftype, 0, 0, ft.line, ft.col };
        }
        z51_accept(r, ',');
    }
    t->fields = z51_alloc(r, sizeof(Z51Field) * (size_t)(n ? n : 1));
    memcpy(t->fields, fs, sizeof(Z51Field) * (size_t)n);
    t->nfields = n;
    z51_end_of_statement(r);
}

/* enum Name { a, b = 5, c }: the values are computed in the check */
static void decl_enum(Z51 *r)
{
    z51_next(r);
    Z51Token nt = r->tok;
    int type = z51_named_type(r, &nt);
    if (!z51_ident(r, "the enum's name")) {
        z51_skip_line(r);
        return;
    }
    if (type < 0) { /* the prescan did not see it: inside a block left open */
        z51_err_at(r, nt.line, nt.col, "%.*s is declared inside a block (is a } missing above?)",
                   nt.n, nt.s);
        z51_skip_line(r);
        return;
    }
    Z51TypeInfo *t = z51_ty(r, type);
    if (t->kind != Z51_TY_PENDING) {
        z51_err_at(r, nt.line, nt.col, "%.*s is defined twice", nt.n, nt.s);
        z51_skip_line(r);
        return;
    }
    t->kind = Z51_TY_ENUM, t->name = z51_str_n(r, nt.s, (size_t)nt.n), t->size = 1,
    t->line = nt.line, t->col = nt.col;
    if (!z51_expect(r, '{')) {
        z51_skip_line(r);
        return;
    }
    Z51EnumValue vs[256];
    Z51Node *es[256];
    int n = 0;
    for (;;) {
        z51_skip_nl(r);
        if (z51_accept(r, '}')) {
            break;
        }
        Z51Token vt = r->tok;
        const char *v = z51_ident(r, "a value's name");
        if (!v) {
            z51_skip_line(r);
            return;
        }
        Z51Node *e = NULL;
        if (z51_accept(r, '=')) {
            e = z51_expr(r);
            if (!e) {
                z51_skip_line(r);
                return;
            }
        }
        for (int i = 0; i < n; i++) {
            if (!strcmp(vs[i].name, v)) {
                z51_err_at(r, vt.line, vt.col, "two values called %s", v);
            }
        }
        if (n < 256) {
            vs[n] = (Z51EnumValue){ v, 0 }, es[n] = e, n++;
        }
        z51_skip_nl(r);
        if (!z51_accept(r, ',') && !z51_is_op(&r->tok, '}') && !z51_is_name(&r->tok)) {
            z51_expected(r, "',' or '}'");
            z51_skip_line(r);
            return;
        }
    }
    t->vals = z51_alloc(r, sizeof(Z51EnumValue) * (size_t)(n ? n : 1));
    memcpy(t->vals, vs, sizeof(Z51EnumValue) * (size_t)n);
    t->nvals = n;
    t->exprs = z51_node_list(r, es, n);
    z51_end_of_statement(r);
}

/* bits Name [: word] { field: width, ... }: bit 0 upwards */
static void decl_bits(Z51 *r)
{
    z51_next(r);
    Z51Token nt = r->tok;
    int type = z51_named_type(r, &nt);
    if (!z51_ident(r, "the bits' name")) {
        z51_skip_line(r);
        return;
    }
    if (type < 0) { /* the prescan did not see it: inside a block left open */
        z51_err_at(r, nt.line, nt.col, "%.*s is declared inside a block (is a } missing above?)",
                   nt.n, nt.s);
        z51_skip_line(r);
        return;
    }
    Z51TypeInfo *t = z51_ty(r, type);
    if (t->kind != Z51_TY_PENDING) {
        z51_err_at(r, nt.line, nt.col, "%.*s is defined twice", nt.n, nt.s);
        z51_skip_line(r);
        return;
    }
    t->kind = Z51_TY_BITS, t->name = z51_str_n(r, nt.s, (size_t)nt.n), t->size = 1,
    t->line = nt.line, t->col = nt.col;
    if (z51_accept(r, ':')) {
        int base = z51_parse_type(r);
        if (base == Z51_T_WORD) {
            t->size = 2;
        } else if (base != Z51_T_BYTE) {
            z51_err_at(r, nt.line, nt.col, "bits are a byte or a word");
        }
    }
    if (!z51_expect(r, '{')) {
        z51_skip_line(r);
        return;
    }
    Z51Field fs[16];
    int n = 0, bit = 0;
    for (;;) {
        z51_skip_nl(r);
        if (z51_accept(r, '}')) {
            break;
        }
        Z51Token ft = r->tok;
        const char *f = z51_ident(r, "a field's name");
        if (!f || !z51_expect(r, ':')) {
            z51_skip_line(r);
            return;
        }
        if (r->tok.kind != Z51_TK_NUM || r->tok.num < 1 || r->tok.num > 16) {
            z51_expected(r, "its width in bits (a number)");
            z51_skip_line(r);
            return;
        }
        int w = r->tok.num;
        z51_next(r);
        if (bit + w > t->size * 8) {
            z51_err_at(r, ft.line, ft.col, "more than %d bits", t->size * 8);
        }
        for (int i = 0; i < n; i++) {
            if (!strcmp(fs[i].name, f)) {
                z51_err_at(r, ft.line, ft.col, "two fields called %s", f);
            }
        }
        if (n < 16) {
            fs[n++] = (Z51Field){
                f,       w == 1 ? Z51_T_BOOL : t->size == 2 && w > 8 ? Z51_T_WORD : Z51_T_BYTE,
                bit,     w,
                ft.line, ft.col
            };
        }
        bit += w;
        z51_skip_nl(r);
        if (!z51_accept(r, ',') && !z51_is_op(&r->tok, '}') && !z51_is_name(&r->tok)) {
            z51_expected(r, "',' or '}'");
            z51_skip_line(r);
            return;
        }
    }
    t->fields = z51_alloc(r, sizeof(Z51Field) * (size_t)(n ? n : 1));
    memcpy(t->fields, fs, sizeof(Z51Field) * (size_t)n);
    t->nfields = n;
    z51_end_of_statement(r);
}

/* the type names of a unit, before anything is parsed: a type can be used before it is declared */
void z51_prescan(Z51 *r, int u)
{
    r->quiet = true;
    z51_start_lexer(r, u);
    int depth = 0, banks = 0; /* a bank { }'s braces: its declarations are at the top level */
    bool bank_next = false;
    while (r->tok.kind != Z51_TK_EOF) {
        Z51Token t = r->tok;
        if (!depth && z51_is_word(&t, "bank")) {
            bank_next = true;
        } else if (z51_is_op(&t, '{') && bank_next) {
            banks++, bank_next = false, t.kind = Z51_TK_NL;
        } else if (z51_is_op(&t, '}') && !depth && banks) {
            banks--, t.kind = Z51_TK_NL;
        } else if (t.kind == Z51_TK_NL) {
            bank_next = false;
        }
        if (z51_is_op(&t, '{')) {
            depth++;
        }
        if (z51_is_op(&t, '}') && depth) {
            depth--;
        }
        if (!depth && (z51_is_word(&t, "struct") || z51_is_word(&t, "enum") ||
                       z51_is_word(&t, "bits") || z51_is_word(&t, "type"))) {
            z51_next(r);
            Z51Token nt = r->tok;
            if (!z51_is_name(&nt)) {
                continue;
            }
            z51_next(r);
            r->tnames = z51_grow(r->tnames, &r->captnames, r->ntnames + 1, sizeof *r->tnames);
            Z51TypeName *tn_ = &r->tnames[r->ntnames++];
            memset(tn_, 0, sizeof *tn_);
            tn_->name = z51_str_n(r, nt.s, (size_t)nt.n);
            tn_->unit = u, tn_->line = nt.line, tn_->col = nt.col,
            tn_->priv = is_private(tn_->name);
            tn_->type = -1;
            if (z51_is_word(&t, "type")) {
                tn_->alias = true;
                if (z51_is_op(&r->tok, '=')) {
                    tn_->pos = r->lx.pos, tn_->pos_line = r->lx.line;
                } else {
                    tn_->alias = false,
                    tn_->type = Z51_T_BYTE; /* (the parser says what is wrong) */
                }
            } else {
                tn_->type = z51_new_type(r, Z51_TY_PENDING);
                z51_ty(r, tn_->type)->name = tn_->name;
            }
            continue;
        }
        z51_next(r);
    }
    r->quiet = false;
}

static void parse_decl(Z51 *r);

/* bank N { declarations }: N a number or a constant's name */
static void decl_bank(Z51 *r)
{
    Z51Token t = r->tok;
    z51_next(r);
    if (r->cur_bd) {
        z51_err_at(r, t.line, t.col, "a bank { } inside another");
        z51_skip_line(r);
        return;
    }
    Z51Token nt = r->tok;
    if (nt.kind != Z51_TK_NUM && !z51_is_name(&nt)) {
        z51_expected(r, "the bank's number (0 to 7, or a constant)");
        z51_skip_line(r);
        return;
    }
    Z51BankDecl *bd = z51_alloc(r, sizeof *bd);
    Z51Node *e = z51_new_node(r, nt.kind == Z51_TK_NUM ? Z51_N_NUM : Z51_N_NAME, &nt);
    if (nt.kind == Z51_TK_NUM) {
        e->value = nt.num, e->type = Z51_T_INT;
    } else {
        e->name = z51_str_n(r, nt.s, (size_t)nt.n);
    }
    bd->e = e, bd->unit = r->unit, bd->line = t.line, bd->col = t.col, bd->bank = -1;
    z51_next(r);
    if (!z51_expect(r, '{')) {
        z51_skip_line(r);
        return;
    }
    r->bds = z51_grow(r->bds, &r->capbds, r->nbds + 1, sizeof *r->bds);
    r->bds[r->nbds++] = bd;
    r->cur_bd = bd;
    while (r->tok.kind != Z51_TK_EOF && !z51_is_op(&r->tok, '}')) {
        if (r->tok.kind == Z51_TK_NL) {
            z51_next(r);
            continue;
        }
        parse_decl(r);
    }
    r->cur_bd = NULL;
    if (!z51_is_op(&r->tok, '}')) {
        z51_err_at(r, t.line, t.col, "this bank { has no }");
    } else {
        z51_next(r), z51_end_of_statement(r);
    }
}

void z51_parse_unit(Z51 *r, int u)
{
    z51_start_lexer(r, u);
    while (r->tok.kind != Z51_TK_EOF) {
        if (r->tok.kind == Z51_TK_NL) {
            z51_next(r);
            continue;
        }
        if (z51_is_word(&r->tok, "bank")) {
            decl_bank(r);
        } else {
            parse_decl(r);
        }
    }
}

/* one declaration at the top level of a file (or of a bank { }) */
static void parse_decl(Z51 *r)
{
    {
        Z51Token t = r->tok;
        if (z51_is_word(&t, "const")) {
            decl_const(r);
        } else if (z51_is_word(&t, "var")) {
            decl_var(r);
        } else if (z51_is_word(&t, "fn")) {
            decl_fn(r, false, false);
        } else if (z51_is_word(&t, "struct")) {
            decl_struct(r);
        } else if (z51_is_word(&t, "enum")) {
            decl_enum(r);
        } else if (z51_is_word(&t, "bits")) {
            decl_bits(r);
        } else if (z51_is_word(&t, "type")) { /* resolved by the prescan: its type checked here */
            z51_next(r);
            Z51Token nt = r->tok;
            if (!z51_ident(r, "the type's name")) {
                z51_skip_line(r);
                return;
            }
            Z51TypeName *tn_ = z51_find_typename(r, nt.s, (size_t)nt.n);
            if (!z51_expect(r, '=')) {
                z51_skip_line(r);
                return;
            }
            if (tn_) {
                z51_resolve_alias(r, tn_);
            }
            z51_parse_type(r);
            z51_end_of_statement(r);
        } else if (z51_is_word(&t, "import")) { /* a module: read by the preprocessor */
            if (r->cur_bd) {
                z51_err_at(
                    r, t.line, t.col,
                    "import goes outside bank { }: a module's things are where it puts them");
            }
            z51_next(r);
            if (z51_is_word(&r->tok, "asm")) { /* an assembly file, assembled into the program */
                z51_next(r);
                if (r->tok.kind != Z51_TK_STR) {
                    z51_expected(r, "the file's name in quotes");
                } else {
                    char name[400];
                    snprintf(name, sizeof name, "%.*s", r->tok.n - 2, r->tok.s + 1);
                    int f = z51_find_file(r, z51_unit_pos(r, r->unit, t.line).file, name);
                    if (f < 0) {
                        z51_err_at(r, r->tok.line, r->tok.col, "cannot read %s", name);
                    } else {
                        bool have = false;
                        for (int i = 0; i < r->nasm_files; i++) {
                            have |= !strcmp(r->asm_files[i], r->files[f].path);
                        }
                        if (!have) {
                            r->asm_files = core_realloc(
                                r->asm_files, sizeof(char *) * (size_t)(r->nasm_files + 1));
                            r->asm_files[r->nasm_files++] = z51_str(r, r->files[f].path);
                        }
                    }
                    z51_next(r);
                }
            } else if (r->tok.kind != Z51_TK_STR) {
                z51_expected(r, "the module's name in quotes");
            }
            z51_skip_line(r);
        } else if (z51_is_word(&t, "asm")) {
            Z51Token n = z51_peek(r);
            if (!z51_is_word(&n, "fn")) {
                z51_err_at(r, t.line, t.col,
                           "asm { } goes inside a function; asm fn for one in assembly");
                z51_next(r);
                z51_skip_line(r);
                return;
            }
            z51_next(r);
            decl_fn(r, true, false);
        } else if (z51_is_word(&t, "interrupt")) {
            z51_next(r);
            if (!z51_is_word(&r->tok, "fn")) {
                z51_expected(r, "fn after interrupt");
                z51_skip_line(r);
                return;
            }
            decl_fn(r, false, true);
        } else if (z51_is_word(&t, "inline")) {
            z51_next(r);
            if (!z51_is_word(&r->tok, "fn")) {
                z51_expected(r, "fn after inline");
                z51_skip_line(r);
                return;
            }
            int before = r->nfns;
            decl_fn(r, false, false);
            if (r->nfns > before) {
                Z51Fn *f = r->fns[r->nfns - 1];
                f->is_inline = true;
                if (r->cur_bd) {
                    z51_err_at(
                        r, t.line, t.col,
                        "an inline fn goes outside bank { }: its code goes where it is called");
                }
                if (f->keeps) {
                    z51_err_at(r, t.line, t.col, "an inline fn keeps nothing: it is not called");
                }
            }
        } else {
            z51_expected(
                r, r->cur_bd
                       ? "a declaration (const, var, fn, struct, enum, bits, type) or the bank's }"
                       : "a declaration (const, var, fn, struct, enum, bits, type, import, bank)");
            z51_next(r);
            z51_skip_line(r);
        }
    }
}
