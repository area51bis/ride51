/*
 * z51/z51_pass_imm.c - imm parameters (D-071): a parameter whose value lives in the
 * instructions that use it (self-modifying code).
 *
 * Until the last moment before assembling, a use carries the parameter's name as a value
 * (f.@imm.p: an immediate, (nn), or (ix+d)'s d), and each call's store is a store to another
 * name (f.@imm.p.@set): the passes over the assembly see an unknown value and a store, and
 * leave both alone. z51_imm_expand then makes each use a place (a label before its
 * instruction, the value's address beside it) holding the value every call gives, or 0, and
 * each store one store per place (none when every call gives the same number: it is in the
 * code from the start). Once assembled, z51_imm_verify decodes each instruction (z80isa)
 * and checks the place is its value of the parameter's size.
 */
#include "z51/z51_internal.h"
#include "z51/z51_asm_internal.h"

#include "core/alloc.h"
#include "core/str.h"
#include "z80isa/z80isa.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

const char *z51_imm_token(Z51 *r, const Z51Fn *f, const Z51Param *p)
{
    return z51_strf(r, "%s.@imm.%s", f->s->label, p->name);
}

const Z51Param *z51_imm_param(const Z51Fn *f, const char *name)
{
    for (int i = 0; f && i < f->nparams; i++) {
        if (f->params[i].imm && f->params[i].var && !strcmp(f->params[i].name, name)) {
            return &f->params[i];
        }
    }
    return NULL;
}

bool z51_has_imm(const Z51Fn *f)
{
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].imm) {
            return true;
        }
    }
    return false;
}

const char *z51_imm_read(Z51 *r, const Z51Node *e)
{
    const Z51Fn *f = e->sym->owner;
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].var == e->sym) {
            return z51_imm_token(r, f, &f->params[i]);
        }
    }
    return "0"; /* (cannot happen: its var is a parameter's) */
}

void z51_imm_check(Z51 *r)
{
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!z51_has_imm(f)) {
            continue;
        }
        r->unit = f->unit;
        const char *why = f->recursive ? "it cannot call itself back (a call would overwrite them)"
                          : f->addressed
                              ? "it cannot be called through a pointer (a call writes them)"
                          : f->s->bd ? "it goes outside bank { } (a call from another bank would "
                                       "write a bank that is not paged in)"
                                     : NULL;
        if (why) {
            z51_err_at(r, f->s->line, f->s->col, "%s has imm parameters: %s", f->s->name, why);
        }
    }
}

/* ---------------------------------------------------------------- before assembling */

typedef struct {
    const Z51Fn *f;
    const Z51Param *p;
    const char *token, *set, *what;
    char value[16]; /* what goes in the code: every call's number, or 0 */
    int size;
    const char **slots; /* the places' value labels */
    int nslots, capslots;
} Imm;

/* `name` as a whole word in `text` from `from`, or NULL */
static char *find_word(char *text, const char *name, char *from)
{
    size_t n = strlen(name);
    for (char *p = strstr(from, name); p; p = strstr(p + 1, name)) {
        bool before = p > text && z51_asm_ident_char((unsigned char)p[-1]);
        bool after = z51_asm_ident_char((unsigned char)p[n]);
        if (!before && !after) {
            return p;
        }
    }
    return NULL;
}

/* (ix+name), (iy+name): +1; (ix-name): -1; else 0 */
static int index_sign(const char *text, const char *at)
{
    const char *q = at;
    while (q > text && (q[-1] == ' ' || q[-1] == '\t')) {
        q--;
    }
    if (q == text || (q[-1] != '+' && q[-1] != '-')) {
        return 0;
    }
    int sign = q[-1] == '+' ? 1 : -1;
    q--;
    while (q > text && (q[-1] == ' ' || q[-1] == '\t')) {
        q--;
    }
    if (q - text < 2 || tolower((unsigned char)q[-2]) != 'i' ||
        (tolower((unsigned char)q[-1]) != 'x' && tolower((unsigned char)q[-1]) != 'y') ||
        (q - text > 2 && z51_asm_ident_char((unsigned char)q[-3]))) {
        return 0;
    }
    return sign;
}

static void append(CoreStrBuf *b, const char *s)
{
    if (b->len) {
        core_strbuf_append_char(b, '\n');
    }
    core_strbuf_append_cstr(b, s);
}

/* the uses of `m` on line i: each a place */
static void make_places(Z51 *r, Z51Lines *L, int i, Imm *m)
{
    char *line = L->text[i];
    CoreStrBuf before, after, text;
    core_strbuf_init(&before), core_strbuf_init(&after), core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, line);
    for (char *at = find_word(text.data, m->token, text.data); at;
         at = find_word(text.data, m->token, at)) {
        int sign = index_sign(text.data, at);
        size_t off = (size_t)(at - text.data), n = strlen(m->token);
        if (sign < 0) {
            z51_err_file(r, L->map[i].file, L->map[i].line, 0,
                         "%s: write (ix+%s), an imm parameter's value is added to IX or IY",
                         m->what, m->p->name);
        }
        int k = m->nslots + 1;
        const char *label = z51_strf(r, "%s@%d", m->token, k);
        const char *slot = z51_strf(r, "%s.@p", label);
        append(&before, z51_strf(r, "%s:", label));
        if (sign) {
            append(&before, z51_strf(r, "%s equ %s+2", slot, label)); /* DD/FD, the opcode, d */
        } else {
            append(&after, z51_strf(r, "%s equ $-%d", slot, m->size)); /* n and nn come last */
        }
        if (k == 1) {
            append(&after, z51_strf(r, "%s equ %s", m->set, slot)); /* the debugger's */
        }
        m->slots = z51_grow(m->slots, &m->capslots, m->nslots + 1, sizeof *m->slots);
        m->slots[m->nslots++] = slot;
        r->imm_slots = z51_grow(r->imm_slots, &r->capimm_slots, r->nimm_slots + 1,
                                sizeof *r->imm_slots);
        r->imm_slots[r->nimm_slots++] =
            (Z51ImmSlot){ label, m->what, L->map[i], (uint8_t)m->size, sign != 0 };
        /* the value in its place */
        CoreStrBuf rest;
        core_strbuf_init(&rest);
        core_strbuf_append_cstr(&rest, at + n);
        core_strbuf_truncate(&text, off);
        core_strbuf_append_cstr(&text, m->value);
        size_t resume = text.len;
        core_strbuf_append_cstr(&text, core_strbuf_cstr(&rest));
        core_strbuf_fini(&rest);
        at = text.data + resume - 1; /* (searched again after the value) */
    }
    if (before.len || after.len) {
        CoreStrBuf all;
        core_strbuf_init(&all);
        if (before.len) {
            append(&all, before.data);
        }
        append(&all, text.data);
        if (after.len) {
            append(&all, after.data);
        }
        core_free(L->text[i]);
        L->text[i] = core_strbuf_detach(&all);
    }
    core_strbuf_fini(&before), core_strbuf_fini(&after), core_strbuf_fini(&text);
}

/* a call's store of `m` ("ld (f.@imm.p.@set),a" or ",hl"): one per place, or none */
static bool expand_store(Z51Lines *L, int i, const Imm *m)
{
    char a[200], hl[200];
    snprintf(a, sizeof a, "\tld (%s),a", m->set);
    snprintf(hl, sizeof hl, "\tld (%s),hl", m->set);
    bool byte = !strcmp(L->text[i], a);
    if (!byte && strcmp(L->text[i], hl)) {
        return false;
    }
    CoreStrBuf stores;
    core_strbuf_init(&stores);
    for (int k = 0; k < m->nslots; k++) {
        char s[200];
        snprintf(s, sizeof s, "\tld (%s),%s", m->slots[k], byte ? "a" : "hl");
        append(&stores, s);
    }
    core_free(L->text[i]);
    L->text[i] = core_strbuf_detach(&stores); /* ("" with no place: its function never reads it) */
    return true;
}

void z51_imm_expand(Z51 *r)
{
    Imm *ms = NULL;
    int n = 0, cap = 0;
    for (int i = 0; i < r->nfns; i++) {
        const Z51Fn *f = r->fns[i];
        for (int k = 0; k < f->nparams; k++) {
            const Z51Param *p = &f->params[k];
            if (!p->imm || !p->var) {
                continue;
            }
            ms = z51_grow(ms, &cap, n + 1, sizeof *ms);
            Imm *m = &ms[n++];
            memset(m, 0, sizeof *m);
            m->f = f, m->p = p, m->token = z51_imm_token(r, f, p), m->set = p->var->label;
            m->what = z51_strf(r, "%s's %s", f->s->name, p->name);
            m->size = z51_size_of(r, p->type);
            snprintf(m->value, sizeof m->value, "%d",
                     p->imm_same ? (int)(p->imm_value & (m->size == 1 ? 0xFF : 0xFFFF)) : 0);
        }
    }
    if (!n) {
        return;
    }
    Z51Lines L = z51_split_out(r);
    for (int i = 0; i < L.n; i++) { /* the uses first: the stores need every place */
        if (!L.text[i] || z51_is_comment(L.text[i])) {
            continue;
        }
        for (int k = 0; k < n; k++) {
            if (strstr(L.text[i], ms[k].token)) {
                make_places(r, &L, i, &ms[k]);
            }
        }
    }
    for (int i = 0; i < L.n; i++) {
        for (int k = 0; L.text[i] && k < n; k++) {
            if (strstr(L.text[i], ms[k].set) && expand_store(&L, i, &ms[k])) {
                break;
            }
        }
    }
    z51_join_out(r, &L);
    for (int k = 0; k < n; k++) {
        if (!ms[k].nslots) {
            Z51SourcePos at = z51_unit_pos(r, ms[k].f->unit, ms[k].p->line);
            z51_diag_file(r, Z51_D_IMM_UNREAD, at.file, at.line, ms[k].p->col,
                          "%s is imm and never read: no instruction carries it", ms[k].what);
        }
        core_free(ms[k].slots);
    }
    core_free(ms);
}

/* ---------------------------------------------------------------- once assembled */

/* the instruction assembled at `address` */
static bool insn_at(Z51 *r, int32_t address, Z80IsaInsn *insn)
{
    for (size_t i = 0; i < z51_asm_line_count(r->as); i++) {
        const Z51AsmLine *l = z51_asm_line_at(r->as, i);
        if (l->address != (uint16_t)address || !l->length) {
            continue;
        }
        return z80isa_decode(z51_line_code(r, l), l->length, l->address, insn) > 0;
    }
    return false;
}

/* the kind of the value an instruction carries (n, nn, (nn), (n), a jump's distance) */
static int value_kind(const Z80IsaInsn *insn)
{
    for (int a = 0; a < 2; a++) {
        switch (insn->arg[a].kind) {
        case Z80ISA_ARG_IMM8:
        case Z80ISA_ARG_IMM16:
        case Z80ISA_ARG_IND_IMM:
        case Z80ISA_ARG_PORT_IMM:
        case Z80ISA_ARG_REL: return insn->arg[a].kind;
        }
    }
    return Z80ISA_ARG_NONE;
}

void z51_imm_verify(Z51 *r)
{
    const char *warned = NULL;
    for (int i = 0; i < r->nimm_slots; i++) {
        const Z51ImmSlot *s = &r->imm_slots[i];
        int32_t at;
        Z80IsaInsn insn;
        if (!z51_asm_symbol(r->as, s->at, &at) || !insn_at(r, at, &insn)) {
            continue; /* (the assembler said why) */
        }
        int kind = value_kind(&insn);
        const char *why = NULL;
        if (s->disp) {
            why = insn.disp_at != 2 ? "this instruction has no (ix+d)" : NULL;
        } else if (kind == Z80ISA_ARG_REL) {
            why = "a relative jump's distance (jr, djnz) cannot be one: use jp";
        } else if (!insn.imm_at || insn.imm_at + s->size != insn.length) {
            why = kind == Z80ISA_ARG_NONE ? "this instruction carries no value of its own"
                  : s->size == 1          ? "it is a byte, and this instruction's value is a word"
                                          : "it is a word, and this instruction's value is a byte";
        } else if ((s->size == 1) != (kind == Z80ISA_ARG_IMM8 || kind == Z80ISA_ARG_PORT_IMM)) {
            why = s->size == 1 ? "it is a byte, and this instruction's value is a word"
                               : "it is a word, and this instruction's value is a byte";
        }
        if (why) {
            z51_err_file(r, s->pos.file, s->pos.line, 0,
                         "%s is an imm parameter: an instruction's n, nn, (nn) or (ix+d)'s d: %s",
                         s->what, why);
        } else if (at >= 0x4000 && at < 0x8000 && warned != s->what) {
            warned = s->what;
            z51_diag_file(r, Z51_D_CONTENDED, s->pos.file, s->pos.line, 0,
                          "%s is in contended memory (4000h-7FFFh): a call's writes there wait "
                          "for the screen",
                          s->what);
        }
    }
}
