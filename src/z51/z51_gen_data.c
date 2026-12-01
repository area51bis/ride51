/*
 * z51/z51_gen_data.c - Code generation: data, the interrupt table and the program.
 */
#include "z51/z51_internal.h"

#include "fileformat/cpc/fmt_cpc_amsdos.h"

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

/* sin (C 0) and cos (C 64) of 8.8 radians: the angle in 256ths of a turn (times 256 / 2 pi,
 * going round by itself), a quarter's table of 65 values, between two of them a straight line;
 * the other quarters by symmetry */
static const char *const rt_sincos =
    "@sincos:\t\t; HL = sin (C 0) or cos (C 64) of the sfix HL (radians), an sfix\n"
    "\tld b,0\n\tbit 7,h\n\tjr z,.pos\n" NEG_HL
    "\tld a,c\n\tor a\n\tjr nz,.pos\n\tld b,128\n" /* sin(-x) = -sin(x); cos(-x) = cos(x) */
    ".pos:\n\tpush bc\n\tld de,10430\n\tcall @mulfix\n\tpop bc\n"
    "\tld a,h\n\tadd a,c\n\tld c,a\n\tand 0x3F\n\tld h,a\n" /* HL: the place in its quarter */
    "\tbit 6,c\n\tjr z,.up\n\tex de,hl\n\tld hl,16384\n\tor a\n\tsbc hl,de\n"
    ".up:\n\tld a,c\n\tand 128\n\txor b\n\tld b,a\n" /* the second half: negated */
    "\tld a,h\n\tcp 64\n\tjr c,.look\n\tld hl,256\n\tjr .sign\n"
    ".look:\n\tld c,l\n\tld l,h\n\tld h,0\n\tadd hl,hl\n\tld de,.table\n\tadd hl,de\n"
    "\tld e,(hl)\n\tinc hl\n\tld d,(hl)\n\tinc hl\n\tld a,(hl)\n\tsub e\n" /* A: to the next */
    "\tpush bc\n\tpush de\n\tld b,a\n\tld e,c\n\tld d,0\n\tld hl,128\n\tinc b\n\tjr .mt\n"
    ".ma:\n\tadd hl,de\n"
    ".mt:\n\tdjnz .ma\n\tld a,h\n\tpop de\n\tpop bc\n\tld l,a\n\tld h,0\n\tadd hl,de\n"
    ".sign:\n\tbit 7,b\n\tret z\n" NEG_HL "\tret\n"
    ".table:\n"
    "\tdw 0,6,13,19,25,31,38,44,50,56,62,68,74\n"
    "\tdw 80,86,92,98,104,109,115,121,126,132,137,142,147\n"
    "\tdw 152,157,162,167,172,177,181,185,190,194,198,202,206\n"
    "\tdw 209,213,216,220,223,226,229,231,234,237,239,241,243\n"
    "\tdw 245,247,248,250,251,252,253,254,255,255,256,256,256\n";
/* the square root of an 8.8 number: of HL * 256, 12 bits, two of its bits each turn */
static const char *const rt_sqrtfix =
    "@sqrtfix:\t\t; HL = the square root of the fix HL, a fix\n"
    "\tex de,hl\n\tld hl,0\n\tld b,h\n\tld c,l\n\tld a,12\n"
    ".loop:\n\tld (.n),a\n\tsla e\n\trl d\n\tadc hl,hl\n\tsla e\n\trl d\n\tadc hl,hl\n"
    "\tsla c\n\trl b\n\tpush de\n\tld d,b\n\tld e,c\n\tsla e\n\trl d\n\tinc e\n"
    "\tor a\n\tsbc hl,de\n\tjr nc,.one\n\tadd hl,de\n\tjr .next\n"
    ".one:\n\tinc c\n"
    ".next:\n\tpop de\n\tld a,(.n)\n\tdec a\n\tjr nz,.loop\n\tld h,b\n\tld l,c\n\tret\n"
    ".n:\tdb 0\n";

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
static int around_begin(Z51 *r);
static void around_end(Z51 *r, int n);

/* a global's data; in the memory always there, a part round the banks' window */
static void data_part(Z51 *r, Z51Sym *s, int bank)
{
    int part = bank < 0 ? around_begin(r) : -1;
    data_sym(r, s, true);
    around_end(r, part);
}

static void gen_data(Z51 *r, int bank)
{
    r->ctx_bank = bank, r->cur = NULL;
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        r->unit = s->unit;
        if (s->kind == Z51_S_VAR && !s->at && s->needed && !s->in_hole && z51_sym_bank(s) == bank) {
            data_part(r, s, bank);
        }
    }
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind == Z51_S_CONST && s->readonly && s->needed && !s->in_hole &&
            z51_sym_bank(s) == bank) {
            r->unit = s->unit, data_part(r, s, bank);
        }
    }
    for (int i = 0; i < r->ndatas; i++) { /* (the list may grow) */
        if (z51_sym_bank(r->datas[i]) == bank && !r->datas[i]->in_hole) {
            data_part(r, r->datas[i], bank);
        }
    }
}

/* A part of the memory always there that goes round the banks' window when it would cross it
 * (z51_bank_hole: the 6128's at 4000h, D-087): AROUND with its size, its start; its end after
 * it. Nothing without such a window. */
static int around_begin(Z51 *r)
{
    char buf[160];
    if (!z51_bank_hole(r)) {
        return -1;
    }
    int n = r->narounds++;
    snprintf(buf, sizeof buf, "\taround %d,%d,@part%d.end-@part%d",
             (int)r->profile->banks->window, (int)r->profile->banks->window + 0x4000, n, n);
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, "@part%d:", n);
    z51_out_line(r, buf);
    return n;
}

static void around_end(Z51 *r, int n)
{
    char buf[32];
    if (n >= 0) {
        snprintf(buf, sizeof buf, "@part%d.end:", n);
        z51_out_line(r, buf);
    }
}

/* a call into another bank: the bank paged in around it, every register kept both ways (the
 * bank to go back to waits on the stack: recursion and the interrupt can go through it too).
 * The paging's value is @bankm's with its bank bits (0-2) the bank's, out to the profile's
 * port (the 128K's 7FFDh; the Gate Array's 7Fxxh, C4h-C7h) */
static void gen_far(Z51 *r, Z51Fn *f)
{
    char buf[300];
    int part = around_begin(r);
    snprintf(buf, sizeof buf, "@far.%s:\t\t; %s in bank %d", f->s->label, f->s->name,
             z51_fn_bank(f));
    z51_out_line(r, buf);
    z51_out_text(
        r,
        "\tpush hl\n\tld hl,(@bankm)\n\tex (sp),hl\n\tpush af\n\tpush bc\n\tld a,(@bankm)\n\tand "
        "0xF8\n");
    snprintf(buf, sizeof buf, "\tor %d", z51_fn_bank(f));
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, "\tld (@bankm),a\n\tld bc,%d\n\tout (c),a\n\tpop bc\n\tpop af",
             (int)r->profile->banks->port);
    z51_out_text(r, buf);
    snprintf(buf, sizeof buf, "\tcall %s", f->s->label);
    z51_out_line(r, buf);
    z51_out_line(r, "\tjp @farret");
    snprintf(buf, sizeof buf, "@far.%s.@end:", f->s->label);
    z51_out_line(r, buf);
    around_end(r, part);
}

/* back from a bank: the one before paged in again */
static void gen_farret(Z51 *r)
{
    char buf[200];
    int part = around_begin(r);
    z51_out_line(r, "; back from a bank: the one before paged in again");
    z51_out_line(r, "@farret:");
    snprintf(buf, sizeof buf,
             "\tex (sp),hl\n\tpush af\n\tpush bc\n\tld a,l\n\tld (@bankm),a\n\tld bc,%d\n"
             "\tout (c),a\n\tpop bc\n\tpop af\n\tpop hl\n\tret",
             (int)r->profile->banks->port);
    z51_out_text(r, buf);
    z51_out_line(r, "@farret.@end:");
    around_end(r, part);
}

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

/* ---- Each machine's start-up (14 §E, Machine profiles) ---------------------------------- */

/* The Spectrum's: its device (the memory as its ROM leaves it), the stack, the 128K's bank 0,
 * IM 2 to the interrupt fn (its table placed by z51_gen_program) or the ROM's IM 1 */
static void device_spectrum(Z51 *r)
{
    z51_out_line(r, r->profile->banks ? "\tdevice zxspectrum128" : "\tdevice zxspectrum48");
}

static void start_spectrum(Z51 *r)
{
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
}

/* The CPC's: no device (64K of RAM, nothing in it); the ROMs paged out and the program's mode
 * (CPC_MODE, 1 by default) through the Gate Array's RMR, the firmware's inks and border, the
 * stack under the screen, IM 1 to @isr (its jump written at 0038h now: a tape or disk loads the
 * program while the firmware's restarts are there) */
static void device_cpc(Z51 *r)
{
    if (r->banks) {   /* the 6128's banks 4-7 at 4000h */
        z51_out_line(r, "\tdevice amstradcpc6128");
    }
}

/* Before the program takes the machine, the firmware still there. From a disk (@load.disk, set
 * by the .dsk's writer) AMSDOS first, when the program reads files (its banks, import "rom"):
 * RUN" started the program with the firmware reset, the cassette's CAS IN back (KL INIT BACK
 * of ROM 7, its memory under ABFFh, above the program's). With banks (D-087), each part in
 * @loads read from its file (a tape's next ones, a disk's NAME.B4...) with CAS IN, its bank
 * paged in at 4000h, the firmware's cassette messages off; the memory's own banks after */
static void load_cpc(Z51 *r)
{
    static const char *const DISK[] = {
        "\tld a,(@load.disk)", "\tor a", "\tjr z,@load.tape",
        "\tld c,7", "\tld de,0x0040", "\tld hl,0xABFF", "\tcall 0xBCCE",   /* KL INIT BACK */
        "@load.tape:",
    };
    static const char *const LOAD[] = {
        "\tld a,1", "\tcall 0xBC6B",                       /* CAS NOISY: no messages */
        "\tld hl,@loads",
        "@load.next:", "\tld a,(hl)", "\tor a", "\tjr z,@load.done",
        "\tpush hl", "\tld b,0x7F", "\tout (c),a",         /* its bank at 4000h */
        "\tinc hl", "\tld e,(hl)", "\tinc hl", "\tld d,(hl)", "\tinc hl", "\tpush de",
        "\tld e,(hl)", "\tinc hl", "\tld d,(hl)", "\tinc hl",   /* the firmware's 2 KB */
        "\tld b,(hl)", "\tinc hl",                           /* the name */
        "\tcall 0xBC77",                                       /* CAS IN OPEN */
        "\tpop hl", "\tcall 0xBC83",                         /* CAS IN DIRECT */
        "\tcall 0xBC7A",                                       /* CAS IN CLOSE */
        "\tpop hl", "\tld de,@load.size", "\tadd hl,de", "\tjr @load.next",
        "@load.done:", "\tld bc,0x7FC0", "\tout (c),c",
    };
    if (!r->banks && !r->rom) {
        return;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(DISK); i++) {
        z51_out_line(r, DISK[i]);
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(LOAD) && r->banks; i++) {
        z51_out_line(r, LOAD[i]);
    }
}

/* load_cpc's list: for each bank used, its configuration (C4h-C7h), where it loads (4000h),
 * the firmware's buffer (8000h: not loaded yet), its name; then the memory from 8000h if the
 * program reaches it (its buffer 4000h, the memory's own bank 1 there); a 0 ends it */
static void loads_cpc(Z51 *r)
{
    char name[FMT_CPC_AMSDOS_NAME + 1], file[16], buf[160];
    if (r->banks || r->rom) {
        z51_out_line(r, "@load.disk:\tdb 0");   /* (1 on a disk) */
    }
    if (!r->banks) {
        return;
    }
    fmt_cpc_amsdos_name(r->name, name);
    z51_out_line(r, "@loads:");
    for (int b = 0; b < 8; b++) {
        bool used = false;
        for (int i = 0; i < r->nbds; i++) {
            used |= r->bds[i]->bank == b;
        }
        if (used) {
            snprintf(file, sizeof file, "%s.B%d", name, b);
            snprintf(buf, sizeof buf, "\tdb 0x%02X\n\tdw 0x4000,0x8000\n\tdb %d\n\tdm \"%-12s\"",
                     0xC0 | b, (int)strlen(file), file);
            z51_out_text(r, buf);
        }
    }
    snprintf(file, sizeof file, "%s.B2", name);
    snprintf(buf, sizeof buf,
             "\tdb 0xC0*((@common.end-1)>>15)\n\tdw 0x8000,0x4000\n\tdb %d\n\tdm \"%-12s\"",
             (int)strlen(file), file);
    z51_out_text(r, buf);
    z51_out_line(r, "\tdb 0");
    z51_out_line(r, "@load.size\tequ 18");
}

/* the firmware's inks for pens 0-15 and the border, as hardware colours */
static const char CPC_INKS[] = "\tdb 0x04,0x0A,0x13,0x0C,0x0B,0x14,0x15,0x0D,0x06,0x1E,0x1F,0x07,"
                               "0x12,0x19,0x04,0x07,0x04";

static void start_cpc(Z51 *r)
{
    char buf[64];
    Z51Define *d = z51_find_define(r, "CPC_MODE", 8, -1, 0);   /* (z51_predefine's, or given) */
    int mode = d && d->has_value && d->value >= 0 && d->value <= 2 ? (int)d->value : 1;
    z51_out_line(r, "\tld sp,0xC000");
    if (r->rom) {   /* import "rom": the firmware kept, its interrupt, its inks; its mode set */
        snprintf(buf, sizeof buf, "\tld a,%d", mode);
        z51_out_line(r, buf);
        z51_out_line(r, "\tcall 0xBC0E");   /* SCR SET MODE */
        return;
    }
    snprintf(buf, sizeof buf, "\tld bc,0x7F%02X", 0x8C | mode);   /* RMR: both ROMs off, the mode */
    z51_out_line(r, buf);
    z51_out_line(r, "\tout (c),c");
    z51_out_line(r, "\tld hl,@inks");
    z51_out_line(r, "\tld e,0");
    z51_out_line(r, "@inks.next:");
    z51_out_line(r, "\tout (c),e");                  /* the pen (16: the border) */
    z51_out_line(r, "\tld a,(hl)");
    z51_out_line(r, "\tor 0x40");
    z51_out_line(r, "\tout (c),a");                  /* its colour */
    z51_out_line(r, "\tinc hl");
    z51_out_line(r, "\tinc e");
    z51_out_line(r, "\tld a,e");
    z51_out_line(r, "\tcp 17");
    z51_out_line(r, "\tjr nz,@inks.next");
    z51_out_line(r, "\tld a,0xC3");                  /* 0038h: jp @isr */
    z51_out_line(r, "\tld (0x0038),a");
    z51_out_line(r, "\tld hl,@isr");
    z51_out_line(r, "\tld (0x0039),hl");
    z51_out_line(r, "\tim 1");
}

/* The CPC's interrupt, six a frame: the one during the VSYNC (PPI port B bit 0) is the frame's:
 * it sets @frame (halt(): @halt waits for it) and goes on in the interrupt fn, if any (it keeps
 * every register and returns with EI, RETI); the others return at once */
static void tail_cpc(Z51 *r)
{
    static const char *const VSYNC[] = {   /* import "rom": halt() waits for the next VSYNC */
        "@halt:", "\tld b,0xF5", "@halt.in:", "\tin a,(c)", "\trra", "\tjr c,@halt.in",
        "@halt.out:", "\tin a,(c)", "\trra", "\tjr nc,@halt.out", "\tret",
    };
    static const char *const ISR[] = {
        "@isr:", "\tpush af", "\tpush bc", "\tld b,0xF5", "\tin a,(c)", "\tpop bc", "\trra",
        "\tjr c,@isr.frame", "\tpop af", "\tei", "\tret",
        "@isr.frame:", "\tld a,1", "\tld (@frame),a", "\tpop af",
    };
    static const char *const HALT[] = {
        "@halt:", "\txor a", "\tld (@frame),a", "@halt.wait:", "\thalt", "\tld a,(@frame)",
        "\tor a", "\tjr z,@halt.wait", "\tret", "@frame:\tdb 0",
    };
    char buf[160];
    if (r->rom) {
        for (size_t i = 0; i < CORE_ARRAY_COUNT(VSYNC); i++) {
            z51_out_line(r, VSYNC[i]);
        }
        return;
    }
    z51_out_line(r, "@inks:");
    z51_out_line(r, CPC_INKS);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ISR); i++) {
        z51_out_line(r, ISR[i]);
    }
    if (r->interrupt) {
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    } else {
        z51_out_line(r, "\tei");
        z51_out_line(r, "\tret");
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(HALT); i++) {
        z51_out_line(r, HALT[i]);
    }
}

static void tail_spectrum(Z51 *r)
{
    char buf[160];
    if (r->interrupt && r->im2_table < 0) { /* the table (257 bytes: the bus may give any one), then
                                               the jump where it points */
        z51_out_line(r, "\talign 256");
        z51_out_line(r, "@im2table:\tds 257,@im2jp&255");
        z51_out_line(r, "@im2jp\tequ (($>>8)+1)*257");
        z51_out_line(r, "\torg @im2jp");
        snprintf(buf, sizeof buf, "\tjp %s", r->interrupt->s->label);
        z51_out_line(r, buf);
    }
}

static void no_load(Z51 *r)
{
    CORE_UNUSED(r);
}

/* by Z51Family */
static const struct {
    void (*device)(Z51 *r);
    bool im2;                  /* the interrupt fn through IM 2's table, placed first if it can */
    void (*load)(Z51 *r);      /* at @start, before its DI */
    void (*start)(Z51 *r);     /* after @start's DI */
    void (*loads)(Z51 *r);     /* after @stop: what `load` reads */
    void (*tail)(Z51 *r);      /* after the data */
} STARTUP[] = {
    { device_spectrum, true, no_load, start_spectrum, no_load, tail_spectrum },
    { device_cpc, false, load_cpc, start_cpc, loads_cpc, tail_cpc },
};

/* a runtime routine, as a part round the banks' window */
static void out_rt_part(Z51 *r, const char *t)
{
    int part = around_begin(r);
    z51_out_rt(r, t);
    around_end(r, part);
}

void z51_gen_program(Z51 *r)
{
    char buf[600];
    r->at = (Z51SourcePos){ -1, 0, 0 };
    snprintf(buf, sizeof buf, "; Z51: %s", r->files[r->units[0].file].path);
    z51_out_line(r, buf);
    STARTUP[r->profile->family].device(r);
    /* the interrupt's table first, from the first page boundary (org's own, 8000h by default), the
     * interrupt fn where its entries point ((page + 1) * 257), and the rest of the code after it;
     * the holes round them hold data (place_holes). Under 8000h (the I register there makes the
     * 48K's screen snow) the table goes after the data, with a jump to the interrupt fn */
    r->im2_table = r->im2_jp = -1, r->im2_lost = r->im2_vars = 0, r->locals_in_hole = false;
    int32_t code = r->org;
    if (r->interrupt && STARTUP[r->profile->family].im2 && r->org >= 0x8000 &&
        ((r->org + 255) & ~255) <= 0xFD00) {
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
    STARTUP[r->profile->family].load(r);
    z51_out_line(r, "@take:");   /* where a snapshot starts: with the loading done */
    z51_out_line(r, "\tdi");
    STARTUP[r->profile->family].start(r);
    z51_out_line(r, "\tei");
    if (!r->module_allowed || z51_lookup(r, "main")) { /* (a module alone has none) */
        z51_out_line(r, "\tcall main");
    }
    z51_out_line(r, "@stop:"); /* main returned: the program stops here */
    z51_out_line(r, "\tdi");
    z51_out_line(r, "\thalt");
    STARTUP[r->profile->family].loads(r);
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->reach && !r->fns[i]->external && !r->fns[i]->is_inline &&
            !r->fns[i]->is_sig && z51_fn_bank(r->fns[i]) < 0 &&
            !(r->fns[i] == r->interrupt && r->im2_table >= 0)) {
            int part = around_begin(r);
            z51_gen_fn(r, r->fns[i]); /* only what the program uses */
            around_end(r, part);
        }
    }
    r->at = (Z51SourcePos){ -1, 0, 0 };
    r->cur = NULL, r->ctx_bank = -1;
    z51_out_line(r, "");
    if (r->use_div16) {
        r->use_div8 = true; /* (its division of bytes) */
    }
    if (r->use_mul8) {
        out_rt_part(r, rt_mul8);
    }
    if (r->use_div8) {
        out_rt_part(r, rt_div8);
    }
    if (r->use_mul16) {
        out_rt_part(r, rt_mul16);
    }
    if (r->use_div16) {
        out_rt_part(r, rt_div16);
    }
    if (r->use_div8s) {
        out_rt_part(r, rt_div8s);
    }
    if (r->use_div16s) {
        out_rt_part(r, rt_div16s);
    }
    if (r->use_sincos) {
        r->use_mulfix = true; /* (the angle in turns) */
        out_rt_part(r, rt_sincos);
    }
    if (r->use_sqrtfix) {
        out_rt_part(r, rt_sqrtfix);
    }
    if (r->use_mulfix) {
        out_rt_part(r, rt_mulfix);
    }
    if (r->use_mulsfix) {
        out_rt_part(r, rt_mulsfix);
    }
    if (r->use_divfix) {
        out_rt_part(r, rt_divfix);
    }
    if (r->use_divsfix) {
        out_rt_part(r, rt_divsfix);
    }
    for (int i = 0; i < r->nasm_files; i++) { /* import asm */
        int part = around_begin(r);
        snprintf(buf, sizeof buf, "\tinclude \"%s\"", r->asm_files[i]);
        z51_out_line(r, buf);
        around_end(r, part);
    }
    if (r->banks) {
        bool any = false;
        for (int i = 0; i < r->nfns; i++) {
            if (r->fns[i]->reach && r->fns[i]->far) {
                gen_far(r, r->fns[i]), any = true;
            }
        }
        if (any) {
            gen_farret(r);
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
    /* each bank's code and data at its window (C000h, 4000h); then back to the memory always
     * there for its data (the banks' code may still add literals to it) */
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
            snprintf(buf, sizeof buf, "\tpage %d\n\torg %d", b, (int)r->profile->banks->window);
            z51_out_text(r, buf);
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
        snprintf(buf, sizeof buf, "\tpage %d", r->profile->banks->home);
        z51_out_line(r, buf);
        z51_out_line(r, "\torg @common.code");
    }
    if (r->im2_table >= 0) {
        place_holes(r);
    }
    z51_out_line(r, "; the variables");
    z51_out_line(r, "@data:");
    gen_data(r, -1);
    r->ctx_bank = -1;
    int part = around_begin(r);
    if (r->banks) { /* the bank paged in, as the port has it (it cannot be read) */
        if (r->rom) {
            z51_out_line(r, "@bankm\tequ 0x5B5C"); /* the 128 ROM's BANKM */
        } else {
            snprintf(buf, sizeof buf, "@bankm:\tdb %d,0", r->profile->banks->start);
            z51_out_line(r, buf);
        }
    }
    z51_out_line(r, "@data.end:");
    around_end(r, part);
    if (r->overlay && !r->locals_in_hole) {
        part = around_begin(r);
        gen_locals(r);
        around_end(r, part);
    }
    part = around_begin(r);
    STARTUP[r->profile->family].tail(r);
    around_end(r, part);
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
                snprintf(buf, sizeof buf, "\tpage %d", r->profile->banks->home);
                z51_out_line(r, buf);
            }
        }
    }
}
