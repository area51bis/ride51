/*
 * z51/z51_gen_data.c - Code generation: data, the interrupt table and the program.
 */
#include "z51/z51_internal.h"

#include <stdio.h>
#include <string.h>

/* the runtime's routines, put in when the program uses them */

static const char *const rt_mul8 = "@mul8:\t\t\t; A = A * B\n"
                                   "\tld c,a\n\txor a\n"
                                   ".loop:\n\tsrl b\n\tjr nc,.skip\n\tadd a,c\n"
                                   ".skip:\n\tsla c\n\tinc b\n\tdec b\n\tjr nz,.loop\n\tret\n";
static const char *const rt_div8 =
    "@div8:\t\t\t; A / B: A = the quotient, C = the remainder\n"
    "\tld h,a\n\tld c,0\n\tld d,8\n"
    ".loop:\n\tsla h\n\trl c\n\tjr c,.sub\n\tld a,c\n\tcp b\n\tjr c,.next\n"
    ".sub:\n\tld a,c\n\tsub b\n\tld c,a\n\tinc h\n"
    ".next:\n\tdec d\n\tjr nz,.loop\n\tld a,h\n\tret\n";
/* HL * DE: the smaller one is the multiplier, and the loop ends when its bits do (3 * 3: 2 turns)
 */
static const char *const rt_mul16 =
    "@mul16:\t\t\t; HL = HL * DE\n"
    "\tld a,d\n\tcp h\n\tjr c,.go\n\tjr nz,.swap\n\tld a,e\n\tcp l\n\tjr c,.go\n"
    ".swap:\n\tex de,hl\n"
    ".go:\n\tld b,h\n\tld c,l\n\tld hl,0\n"
    ".loop:\n\tld a,d\n\tor e\n\tret z\n\tsrl d\n\trr e\n\tjr nc,.skip\n\tadd hl,bc\n"
    ".skip:\n\tsla c\n\trl b\n\tjr .loop\n";
/* HL / DE: both under 256, a division of bytes (@div8); a dividend under the divisor, 0 at once;
 * else 16 turns */
static const char *const rt_div16 =
    "@div16:\t\t\t; HL / DE: HL = the quotient, DE = the remainder\n"
    "\tld a,h\n\tor d\n\tjr nz,.wide\n\tld a,e\n\tor a\n\tjr z,.wide\n"
    "\tld b,e\n\tld a,l\n\tcall @div8\n\tld l,a\n\tld h,0\n\tld e,c\n\tld d,0\n\tret\n"
    ".wide:\n\tld a,d\n\tor e\n\tjr z,.long\n\tld a,d\n\tor a\n\tjr z,.byte\n"
    "\tor a\n\tsbc hl,de\n\tadd hl,de\n\tjr nc,.long\n"
    "\tex de,hl\n\tld hl,0\n\tret\n"
    /* by a byte: the dividend's bits into A, the remainder, a byte all through (past 8 bits only
     * on its way to below the divisor: subtracted at once), the quotient's into HL */
    ".byte:\n\tld c,e\n\txor a\n\tld b,16\n"
    ".bl:\n\tadd hl,hl\n\trla\n\tjr c,.bs\n\tcp c\n\tjr c,.bn\n"
    ".bs:\n\tsub c\n\tinc l\n"
    ".bn:\n\tdjnz .bl\n\tld e,a\n\tld d,0\n\tret\n"
    ".long:\n"
    "\tld b,d\n\tld c,e\n\tex de,hl\n\tld hl,0\n\tld a,16\n"
    ".loop:\n\tex de,hl\n\tadd hl,hl\n\tex de,hl\n\tadc hl,hl\n\tjr c,.sub\n"
    "\tor a\n\tsbc hl,bc\n\tjr nc,.set\n\tadd hl,bc\n\tjr .next\n"
    ".sub:\n\tor a\n\tsbc hl,bc\n"
    ".set:\n\tinc e\n"
    ".next:\n\tdec a\n\tjr nz,.loop\n\tex de,hl\n\tret\n";

#define NEG_HL "\txor a\n\tsub l\n\tld l,a\n\tsbc a,a\n\tsub h\n\tld h,a\n"
#define NEG_DE "\txor a\n\tsub e\n\tld e,a\n\tsbc a,a\n\tsub d\n\tld d,a\n"
static const char *const rt_div8s =
    "@div8s:\t\t\t; A / B signed: A = the quotient, C = the remainder (the dividend's sign)\n"
    "\tld e,a\n\txor b\n\tpush af\n\tld a,e\n\tpush af\n"
    "\tbit 7,a\n\tjr z,.p1\n\tneg\n"
    ".p1:\n\tbit 7,b\n\tjr z,.p2\n\tld c,a\n\tld a,b\n\tneg\n\tld b,a\n\tld a,c\n"
    ".p2:\n\tcall @div8\n\tld e,a\n\tpop af\n\tbit 7,a\n\tjr z,.p3\n\tld a,c\n\tneg\n\tld c,a\n"
    ".p3:\n\tpop af\n\tbit 7,a\n\tld a,e\n\tret z\n\tneg\n\tret\n";
static const char *const rt_div16s =
    "@div16s:\t\t; HL / DE signed: HL = the quotient, DE = the remainder (the dividend's sign)\n"
    "\tld a,h\n\txor d\n\tpush af\n\tld a,h\n\tpush af\n"
    "\tbit 7,h\n\tjr z,.p1\n" NEG_HL ".p1:\n\tbit 7,d\n\tjr z,.p2\n" NEG_DE
    ".p2:\n\tcall @div16\n\tpop af\n\tbit 7,a\n\tjr z,.p3\n" NEG_DE
    ".p3:\n\tpop af\n\tbit 7,a\n\tret z\n" NEG_HL "\tret\n";
static const char *const rt_mulfix =
    "@mulfix:\t\t; HL = HL * DE / 256: 8.8 times 8.8 (the product in DE:HL, its middle)\n"
    "\tld b,h\n\tld c,l\n\tld hl,0\n\tld a,16\n"
    ".loop:\n\tadd hl,hl\n\trl e\n\trl d\n\tjr nc,.skip\n\tadd hl,bc\n\tjr nc,.skip\n\tinc de\n"
    ".skip:\n\tdec a\n\tjr nz,.loop\n\tld l,h\n\tld h,e\n\tret\n";
static const char *const rt_mulsfix =
    "@mulsfix:\t\t; HL = HL * DE / 256, signed\n"
    "\tld a,h\n\txor d\n\tpush af\n\tbit 7,h\n\tjr z,.p1\n" NEG_HL
    ".p1:\n\tbit 7,d\n\tjr z,.p2\n" NEG_DE
    ".p2:\n\tcall @mulfix\n\tpop af\n\tbit 7,a\n\tret z\n" NEG_HL "\tret\n";
static const char *const rt_divfix =
    "@divfix:\t\t; HL = HL * 256 / DE: 8.8 divided by 8.8 (B:C:A, 24 bits, shifted through HL)\n"
    "\tld b,h\n\tld c,l\n\tld a,24\n\tld (.n),a\n\txor a\n\tld hl,0\n"
    ".loop:\n\tsla a\n\trl c\n\trl b\n\tadc hl,hl\n\tjr c,.sub\n\tsbc hl,de\n\tjr nc,.set\n\tadd "
    "hl,de\n\tjr .next\n"
    ".sub:\n\tor a\n\tsbc hl,de\n"
    ".set:\n\tinc a\n"
    ".next:\n\tpush hl\n\tld hl,.n\n\tdec (hl)\n\tpop hl\n\tjr nz,.loop\n\tld h,c\n\tld l,a\n"
    "\tret\n"
    ".n:\tdb 0\n";
static const char *const rt_divsfix =
    "@divsfix:\t\t; HL = HL * 256 / DE, signed\n"
    "\tld a,h\n\txor d\n\tpush af\n\tbit 7,h\n\tjr z,.p1\n" NEG_HL
    ".p1:\n\tbit 7,d\n\tjr z,.p2\n" NEG_DE
    ".p2:\n\tcall @divfix\n\tpop af\n\tbit 7,a\n\tret z\n" NEG_HL "\tret\n";

/* ---------------------------------------------------------------- data */

typedef struct {
    Z51 *r;
    char line[600];
    int n, kind; /* 1 db, 2 dw */
} dbuf;

static void db_flush(dbuf *d)
{
    if (d->n) {
        z51_out_line(d->r, d->line);
    }
    d->n = 0, d->kind = 0;
}

static void db_item(dbuf *d, int kind, const char *text)
{
    if (d->kind != kind || d->n >= (kind == 1 ? 16 : 8)) {
        db_flush(d);
        snprintf(d->line, sizeof d->line, "\t%s ", kind == 1 ? "db" : "dw");
        d->kind = kind;
    }
    size_t k = strlen(d->line);
    snprintf(d->line + k, sizeof d->line - k, "%s%s", d->n ? "," : "", text);
    d->n++;
}

static void db_byte(dbuf *d, int v)
{
    char t[8];
    snprintf(t, sizeof t, "%d", v & 0xFF);
    db_item(d, 1, t);
}

static void db_zeros(dbuf *d, int n)
{
    if (n >= 8) {
        db_flush(d);
        char t[32];
        snprintf(t, sizeof t, "\tds %d", n);
        z51_out_line(d->r, t);
        return;
    }
    while (n-- > 0) {
        db_byte(d, 0);
    }
}

/* the bytes of a value the compiler knows (computed parts: 0, written at run time) */
static void init_data(Z51 *r, dbuf *d, Z51Node *e, int type)
{
    int size = z51_size_of(r, type);
    if (!e) {
        db_zeros(d, size);
        return;
    }
    Z51TypeInfo *t = z51_ty(r, type);
    if (t->kind == Z51_TY_STRUCT) {
        if (e->kind != Z51_N_LIT) {
            db_zeros(d, size);
            return;
        }
        for (int i = 0; i < t->nfields; i++) {
            Z51Node *v = NULL;
            for (int k = 0; k < e->nargs; k++) {
                if (!strcmp(e->names[k], t->fields[i].name)) {
                    v = e->args[k];
                }
            }
            init_data(r, d, v, t->fields[i].type);
        }
        return;
    }
    if (t->kind == Z51_TY_ARRAY) {
        if (e->kind == Z51_N_STR) {
            for (int i = 0; i < e->nbytes && i < size; i++) {
                db_byte(d, e->bytes[i]);
            }
            db_zeros(d, size - e->nbytes);
        } else if (e->kind == Z51_N_ARRAY && e->a) {
            if (e->a->kind == Z51_N_NUM && !e->a->value) {
                db_zeros(d, size);
            } else {
                for (int i = 0; i < t->n; i++) {
                    init_data(r, d, e->a, t->elem);
                }
            }
        } else if (e->kind == Z51_N_ARRAY) {
            for (int i = 0; i < t->n; i++) {
                init_data(r, d, i < e->nargs ? e->args[i] : NULL, t->elem);
            }
        } else {
            db_zeros(d, size);
        }
        return;
    }
    if (z51_word_like(r, type)) {
        const char *b;
        int32_t o;
        if (e->kind == Z51_N_NUM) {
            char tx[16];
            snprintf(tx, sizeof tx, "%d", (int)(e->value & 0xFFFF));
            db_item(d, 2, tx);
        } else if ((e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY) &&
                   z51_fixed(r, e->a, &b, &o)) {
            db_item(d, 2, z51_addr_text(r, b, o));
        } else {
            db_zeros(d, 2);
        }
        return;
    }
    if (e->kind == Z51_N_NUM) {
        db_byte(d, (int)e->value);
    } else {
        db_zeros(d, size);
    }
}

/* the label of a string or a constant literal: its data, written after the code */
const char *z51_data_label(Z51 *r, Z51Node *e)
{
    if (e->label) {
        return e->label;
    }
    Z51Sym *s = z51_alloc(r, sizeof *s);
    s->kind = Z51_S_VAR, s->readonly = true, s->e = e, s->type = e->type, s->unit = r->unit;
    s->label = e->label = z51_strf(r, "@d%d", r->ndatas + 1);
    if (!r->far_args && r->ctx_bank >= 0) { /* with the code that uses it, in its bank */
        for (int i = 0; i < r->nbds && !s->bd; i++) {
            if (r->bds[i]->bank == r->ctx_bank) {
                s->bd = r->bds[i];
            }
        }
    }
    r->datas = z51_grow(r->datas, &r->capdatas, r->ndatas + 1, sizeof *r->datas);
    r->datas[r->ndatas++] = s;
    return s->label;
}

static void data_sym(Z51 *r, Z51Sym *s, bool with_label)
{
    dbuf d = { r, "", 0, 0 };
    char buf[300];
    if (s->align) {
        snprintf(buf, sizeof buf, "\talign %d", (int)s->align);
        z51_out_line(r, buf);
    }
    if (with_label) {
        z51_label(r, s->label);
    }
    init_data(r, &d, s->has_init || s->readonly ? s->e : NULL, s->type);
    db_flush(&d);
}

/* the data of one place: the memory always there (bank -1) or a bank. The program's globals and
 * constant data, then the literals its code made (more may come while writing these) */
static void gen_data(Z51 *r, int bank)
{
    r->ctx_bank = bank, r->cur = NULL;
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        r->unit = s->unit;
        if (s->kind == Z51_S_VAR && !s->at && s->needed && !s->in_hole && z51_sym_bank(s) == bank) {
            data_sym(r, s, true);
        }
    }
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind == Z51_S_CONST && s->readonly && s->needed && !s->in_hole &&
            z51_sym_bank(s) == bank) {
            r->unit = s->unit, data_sym(r, s, true);
        }
    }
    for (int i = 0; i < r->ndatas; i++) { /* (the list may grow) */
        if (z51_sym_bank(r->datas[i]) == bank && !r->datas[i]->in_hole) {
            data_sym(r, r->datas[i], true);
        }
    }
}

/* a call into another bank: the bank paged in around it, every register kept both ways (the
 * bank to go back to waits on the stack: recursion and the interrupt can go through it too) */
static void gen_far(Z51 *r, Z51Fn *f)
{
    char buf[300];
    snprintf(buf, sizeof buf, "@far.%s:\t\t; %s in bank %d", f->s->label, f->s->name,
             z51_fn_bank(f));
    z51_out_line(r, buf);
    z51_out_text(
        r,
        "\tpush hl\n\tld hl,(@bankm)\n\tex (sp),hl\n\tpush af\n\tpush bc\n\tld a,(@bankm)\n\tand "
        "0xF8\n");
    snprintf(buf, sizeof buf, "\tor %d", z51_fn_bank(f));
    z51_out_line(r, buf);
    z51_out_text(r, "\tld (@bankm),a\n\tld bc,0x7FFD\n\tout (c),a\n\tpop bc\n\tpop af\n");
    snprintf(buf, sizeof buf, "\tcall %s", f->s->label);
    z51_out_line(r, buf);
    z51_out_line(r, "\tjp @farret");
    snprintf(buf, sizeof buf, "@far.%s.@end:", f->s->label);
    z51_out_line(r, buf);
}
static const char *rt_farret =
    "; back from a bank: the one before paged in again\n"
    "@farret:\n"
    "\tex (sp),hl\n\tpush af\n\tpush bc\n\tld a,l\n\tld (@bankm),a\n\tld bc,0x7FFD\n\tout (c),a\n"
    "\tpop bc\n\tpop af\n\tpop hl\n\tret\n";

/* the locals' area: functions never active together share this memory */
static void gen_locals(Z51 *r)
{
    char buf[300];
    z51_out_line(r, "; the locals: functions never active together share this memory");
    snprintf(buf, sizeof buf, "@locals:\tds %d", r->overlay);
    z51_out_line(r, buf);
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!f->reach || f->is_inline) { /* (an inline fn's locals are its callers' copies) */
            continue;
        }
        if (f->recursive) { /* its frame, saved around the calls that can come back */
            snprintf(buf, sizeof buf, "%s.@frame\tequ @locals+%d", f->s->label, f->frame_off);
            z51_out_line(r, buf);
        }
        for (int k = 0; k < f->nlocals; k++) {
            snprintf(buf, sizeof buf, "%s\tequ @locals+%d", f->locals[k]->label,
                     f->frame_off + f->locals[k]->off);
            z51_out_line(r, buf);
        }
    }
}

/* data that may go round the interrupt's table: the memory always there's, not aligned */
static bool hole_data(const Z51Sym *s)
{
    if (s->align || z51_sym_bank(s) != -1 || !s->needed || s->in_hole) {
        return false;
    }
    return (s->kind == Z51_S_VAR && !s->at) || (s->kind == Z51_S_CONST && s->readonly);
}

/* one hole of n bytes filled, the largest pieces first (the locals' area one of them), the rest
 * zeros; what goes there is left out of the rest of the data */
static void fill_hole(Z51 *r, int n)
{
    char buf[300];
    for (;;) {
        Z51Sym *best = NULL;
        int best_n = 0;
        for (int pass = 0; pass < 2; pass++) {
            int count = pass ? r->ndatas : r->nsyms;
            for (int i = 0; i < count; i++) {
                Z51Sym *s = pass ? r->datas[i] : r->syms[i];
                int size = hole_data(s) ? z51_size_of(r, s->type) : 0;
                if (size > best_n && size <= n) {
                    best = s, best_n = size;
                }
            }
        }
        if (r->overlay && !r->locals_in_hole && r->overlay <= n && r->overlay > best_n) {
            r->locals_in_hole = true;
            gen_locals(r);
            n -= r->overlay;
            continue;
        }
        if (!best) {
            break;
        }
        best->in_hole = true;
        r->unit = best->unit;
        data_sym(r, best, true);
        r->im2_vars += best_n;
        n -= best_n;
    }
    if (n) {
        snprintf(buf, sizeof buf, "\tds %d,0", n);
        z51_out_line(r, buf);
        r->im2_lost += n;
    }
}

/* the interrupt's table at its page boundary (257 bytes, each the page after it: the bus may give
 * any one), before the interrupt fn where they point; before the table (an org not at a page's
 * start) and between it and the interrupt fn, the data that fits */
static void place_holes(Z51 *r)
{
    char buf[300];
    int page = (r->im2_table >> 8) + 1;
    r->ctx_bank = -1, r->cur = NULL;
    z51_out_line(r, "@code.end:");
    snprintf(buf, sizeof buf, "\torg %d", (int)r->org);
    z51_out_line(r, buf);
    fill_hole(r, r->im2_table - r->org);
    snprintf(buf, sizeof buf, "@im2table:\tds 257,%d", page);
    z51_out_line(r, buf);
    fill_hole(r, r->im2_jp - (r->im2_table + 257));
    snprintf(buf, sizeof buf, "\tassert $ == %s", r->interrupt->s->label);
    z51_out_line(r, buf);
    z51_out_line(r, "\torg @code.end");
}

void z51_gen_program(Z51 *r)
{
    char buf[600];
    r->at = (Z51SourcePos){ -1, 0, 0 };
    snprintf(buf, sizeof buf, "; Z51: %s", r->files[r->units[0].file].path);
    z51_out_line(r, buf);
    z51_out_line(r, r->machine == 128 ? "\tdevice zxspectrum128" : "\tdevice zxspectrum48");
    /* the interrupt's table first, from the first page boundary (org's own, 8000h by default), the
     * interrupt fn where its entries point ((page + 1) * 257), and the rest of the code after it;
     * the holes round them hold data (place_holes). Under 8000h (the I register there makes the
     * 48K's screen snow) the table goes after the data, with a jump to the interrupt fn */
    r->im2_table = r->im2_jp = -1, r->im2_lost = r->im2_vars = 0, r->locals_in_hole = false;
    int32_t code = r->org;
    if (r->interrupt && r->org >= 0x8000 && ((r->org + 255) & ~255) <= 0xFD00) {
        r->im2_table = (r->org + 255) & ~255;
        r->im2_jp = ((r->im2_table >> 8) + 1) * 257;
        code = r->im2_jp;
    }
    snprintf(buf, sizeof buf, "\torg %d", (int)code);
    z51_out_line(r, buf);
    if (r->im2_table >= 0) {
        z51_gen_fn(r, r->interrupt);
        r->at = (Z51SourcePos){ -1, 0, 0 };
        r->cur = NULL;
    }
    z51_out_line(r, "@start:");
    z51_out_line(r, "\tdi");
    /* the stack: with banks, under C000h (above it the bank changes); with the ROM, under its user
     * graphics; else at the top */
    z51_out_line(r, r->banks ? "\tld sp,0xC000" : r->rom ? "\tld sp,0xFF58" : "\tld sp,0");
    if (r->banks) { /* bank 0 at C000h, the 48 BASIC ROM (the characters at 3D00h), screen 5 */
        z51_out_line(r, "\tld a,0x10");
        z51_out_line(r, "\tld (@bankm),a");
        z51_out_line(r, "\tld bc,0x7FFD");
        z51_out_line(r, "\tout (c),a");
    }
    if (r->interrupt) { /* IM 2: I is the table's page; each entry points at a jump to the interrupt
                           fn */
        z51_out_line(r, "\tld a,@im2table>>8"); /* (a label after it, at its first page boundary) */
        z51_out_line(r, "\tld i,a");
        z51_out_line(r, "\tim 2");
    } else {
        z51_out_line(r, "\tim 1");
    }
    z51_out_line(r, "\tei");
    if (!r->module_allowed || z51_lookup(r, "main")) { /* (a module alone has none) */
        z51_out_line(r, "\tcall main");
    }
    z51_out_line(r, "@stop:"); /* main returned: the program stops here */
    z51_out_line(r, "\tdi");
    z51_out_line(r, "\thalt");
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->reach && !r->fns[i]->external && !r->fns[i]->is_inline &&
            !r->fns[i]->is_sig && z51_fn_bank(r->fns[i]) < 0 &&
            !(r->fns[i] == r->interrupt && r->im2_table >= 0)) {
            z51_gen_fn(r, r->fns[i]); /* only what the program uses */
        }
    }
    r->at = (Z51SourcePos){ -1, 0, 0 };
    r->cur = NULL, r->ctx_bank = -1;
    z51_out_line(r, "");
    if (r->use_div16) {
        r->use_div8 = true; /* (its division of bytes) */
    }
    if (r->use_mul8) {
        z51_out_rt(r, rt_mul8);
    }
    if (r->use_div8) {
        z51_out_rt(r, rt_div8);
    }
    if (r->use_mul16) {
        z51_out_rt(r, rt_mul16);
    }
    if (r->use_div16) {
        z51_out_rt(r, rt_div16);
    }
    if (r->use_div8s) {
        z51_out_rt(r, rt_div8s);
    }
    if (r->use_div16s) {
        z51_out_rt(r, rt_div16s);
    }
    if (r->use_mulfix) {
        z51_out_rt(r, rt_mulfix);
    }
    if (r->use_mulsfix) {
        z51_out_rt(r, rt_mulsfix);
    }
    if (r->use_divfix) {
        z51_out_rt(r, rt_divfix);
    }
    if (r->use_divsfix) {
        z51_out_rt(r, rt_divsfix);
    }
    for (int i = 0; i < r->nasm_files; i++) { /* import asm */
        snprintf(buf, sizeof buf, "\tinclude \"%s\"", r->asm_files[i]);
        z51_out_line(r, buf);
    }
    if (r->banks) {
        bool any = false;
        for (int i = 0; i < r->nfns; i++) {
            if (r->fns[i]->reach && r->fns[i]->far) {
                gen_far(r, r->fns[i]), any = true;
            }
        }
        if (any) {
            z51_out_rt(r, rt_farret);
        }
    }
    /* the data: no lines for the debugger. The main file's globals; a module's when used */
    for (int i = 0; i < r->nsyms; i++) {
        if (r->syms[i]->kind == Z51_S_VAR && r->syms[i]->unit == 0) {
            r->syms[i]->needed = true;
        }
    }
    for (bool more = true; more;) { /* what the needed ones' first values name */
        more = false;
        for (int i = 0; i < r->nsyms; i++) {
            Z51Sym *s = r->syms[i];
            if (!s->needed || !s->e || (!s->has_init && !s->readonly)) {
                continue;
            }
            Z51Node *st[64];
            int n = 0;
            st[n++] = s->e;
            while (n) {
                Z51Node *x = st[--n];
                if (!x) {
                    continue;
                }
                if (x->kind == Z51_N_NAME && x->sym && !x->sym->needed &&
                    (x->sym->kind == Z51_S_VAR || x->sym->readonly)) {
                    x->sym->needed = more = true;
                }
                if (n < 60) {
                    st[n++] = x->a, st[n++] = x->b;
                }
                for (int k = 0; k < x->nargs && n < 62; k++) {
                    st[n++] = x->args[k];
                }
            }
        }
    }
    /* each bank's code and data at C000h; then back to the memory always there for its data (the
     * banks' code may still add literals to it) */
    if (r->banks) {
        z51_out_line(r, "@common.code:");
        for (int b = 0; b < 8; b++) {
            bool used = false;
            for (int i = 0; i < r->nbds; i++) {
                used |= r->bds[i]->bank == b;
            }
            if (!used) {
                continue;
            }
            r->bank_from[b] = r->nmap;
            z51_out_line(r, "");
            snprintf(buf, sizeof buf, "; bank %d", b);
            z51_out_line(r, buf);
            snprintf(buf, sizeof buf, "\tpage %d", b);
            z51_out_line(r, buf);
            z51_out_line(r, "\torg 0xC000");
            for (int i = 0; i < r->nfns; i++) {
                if (r->fns[i]->reach && !r->fns[i]->external && z51_fn_bank(r->fns[i]) == b) {
                    z51_gen_fn(r, r->fns[i]);
                }
            }
            r->at = (Z51SourcePos){ -1, 0, 0 };
            snprintf(buf, sizeof buf, "@bank%d.data:", b);
            z51_out_line(r, buf);
            gen_data(r, b);
            snprintf(buf, sizeof buf, "@bank%d.end:", b);
            z51_out_line(r, buf);
            r->bank_to[b] = r->nmap;
        }
        z51_out_line(r, "\tpage 0");
        z51_out_line(r, "\torg @common.code");
    }
    if (r->im2_table >= 0) {
        place_holes(r);
    }
    z51_out_line(r, "; the variables");
    z51_out_line(r, "@data:");
    gen_data(r, -1);
    r->ctx_bank = -1;
    if (r->banks) { /* the page at C000h, as port 7FFDh has it (it cannot be read) */
        if (r->rom) {
            z51_out_line(r, "@bankm\tequ 0x5B5C"); /* the 128 ROM's BANKM */
        } else {
            z51_out_line(r, "@bankm:\tdb 0x10,0");
        }
    }
    z51_out_line(r, "@data.end:");
    if (r->overlay && !r->locals_in_hole) {
        gen_locals(r);
    }
    if (r->interrupt && r->im2_table < 0) { /* the table (257 bytes: the bus may give any one), then
                                               the jump where it points */
        z51_out_line(r, "\talign 256");
        z51_out_line(r, "@im2table:\tds 257,@im2jp&255");
        z51_out_line(r, "@im2jp\tequ (($>>8)+1)*257");
        z51_out_line(r, "\torg @im2jp");
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    }
    z51_out_line(
        r,
        "@common.end:"); /* where the memory always there ends: the stack is above (the summary) */
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind != Z51_S_VAR || !s->at || !s->needed) {
            continue;
        }
        if (!s->has_init) {
            snprintf(buf, sizeof buf, "%s\tequ %d", s->label, (int)s->addr);
            z51_out_line(r, buf);
        } else {
            if (z51_sym_bank(s) >= 0) {
                snprintf(buf, sizeof buf, "\tpage %d", z51_sym_bank(s));
                z51_out_line(r, buf);
            }
            snprintf(buf, sizeof buf, "\torg %d", (int)s->addr);
            z51_out_line(r, buf);
            r->ctx_bank = z51_sym_bank(s);
            data_sym(r, s, true);
            r->ctx_bank = -1;
            if (z51_sym_bank(s) >= 0) {
                z51_out_line(r, "\tpage 0");
            }
        }
    }
}
