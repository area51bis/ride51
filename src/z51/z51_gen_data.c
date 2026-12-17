/*
 * z51/z51_gen_data.c - Code generation: data, the interrupt table and the program.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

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
    "\tret\n";   /* (.n: runtime_vars) */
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
    ".next:\n\tpop de\n\tld a,(.n)\n\tdec a\n\tjr nz,.loop\n\tld h,b\n\tld l,c\n\tret\n";
    /* (.n: runtime_vars) */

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
    if (z51_is_far(r, type)) {   /* its address, then its bank (D-142) */
        const char *b;
        int32_t o;
        char tx[16];
        if (e->kind == Z51_N_NUM || (e->kind == Z51_N_CAST && e->a->kind == Z51_N_NUM)) {
            int32_t v = e->kind == Z51_N_NUM ? e->value : e->a->value;
            snprintf(tx, sizeof tx, "%d", (int)(v & 0xFFFF));
            db_item(d, 2, tx);
            db_byte(d, v ? z51_number_bank(r, v) : 0);
        } else if ((e->kind == Z51_N_ADDR || e->kind == Z51_N_DECAY) &&
                   z51_fixed(r, e->a, &b, &o)) {
            db_item(d, 2, z51_addr_text(r, b, o));
            db_byte(d, z51_place_bank(r, e->a));
        } else if (e->kind == Z51_N_STR) {
            db_item(d, 2, z51_data_label(r, e));
            db_byte(d, z51_place_bank(r, e));
        } else {
            db_zeros(d, 3);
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

/* a string's data already written where `bd` puts it with the same bytes and type (literals are
 * read-only: one copy serves them all); NULL if none */
static Z51Sym *same_string(Z51 *r, const Z51Node *e, const Z51BankDecl *bd)
{
    if (e->kind != Z51_N_STR || e->at) {
        return NULL;
    }
    for (int i = 0; i < r->ndatas; i++) {
        Z51Sym *d = r->datas[i];
        if (d->bd == bd && d->type == e->type && d->e->kind == Z51_N_STR && !d->e->at &&
            d->e->nbytes == e->nbytes && !memcmp(d->e->bytes, e->bytes, (size_t)e->nbytes)) {
            return d;
        }
    }
    return NULL;
}

/* the label of a string or a constant literal: its data, written after the code (a string the
 * same as one already there: that one's) */
const char *z51_data_label(Z51 *r, Z51Node *e)
{
    if (e->label) {
        return e->label;
    }
    Z51BankDecl *bd = NULL;
    if ((!r->far_args || r->far_ptrs) && r->ctx_bank >= 0) {   /* with the code that uses it,
                                                                   in its bank */
        for (int i = 0; i < r->nbds && !bd; i++) {
            if (r->bds[i]->bank == r->ctx_bank) {
                bd = r->bds[i];
            }
        }
    }
    Z51Sym *same = same_string(r, e, bd);
    if (same) {
        return e->label = same->label;
    }
    Z51Sym *s = z51_alloc(r, sizeof *s);
    s->kind = Z51_S_VAR, s->readonly = true, s->e = e, s->type = e->type, s->unit = r->unit;
    s->label = e->label = z51_strf(r, "@d%d", r->ndatas + 1);
    s->bd = bd;
    r->datas = z51_grow(r->datas, &r->capdatas, r->ndatas + 1, sizeof *r->datas);
    r->datas[r->ndatas++] = s;
    return s->label;
}

int z51_data_bank(const Z51 *r, const char *label)
{
    for (int i = 0; i < r->ndatas; i++) {
        if (r->datas[i]->label == label || !strcmp(r->datas[i]->label, label)) {
            return r->datas[i]->bd ? r->datas[i]->bd->bank : 0;
        }
    }
    return 0;
}

static void data_sym(Z51 *r, Z51Sym *s, bool with_label)
{
    dbuf d = { r, "", 0, 0 };
    if (with_label) {
        z51_label(r, s->label);
    }
    init_data(r, &d, s->has_init || s->readonly ? s->e : NULL, s->type);
    db_flush(&d);
}

static int32_t data_from(const Z51 *r, const Z51Sym *s);
static bool hole_data(const Z51 *r, const Z51Sym *s);

/* a global's data, a piece of the layout's (its alignment, its lowest address, whether it may go
 * in a hole) */
static void data_part(Z51 *r, Z51Sym *s, int bank)
{
    int n = z51_piece_begin(r, Z51_PIECE_DATA, s->align, data_from(r, s), hole_data(r, s), bank);
    data_sym(r, s, true);
    z51_piece_end(r, n);
}

/* what the needed globals' first values name needed too (again after a bank's code: what it
 * names, its constants' values name) */
static void need_named(Z51 *r)
{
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
}

/* The NES's DMC reads its samples from C000h-FFFFh, at 64 bytes' steps: there its constants
 * aligned to 64 or more */
enum { NES_DMC_FROM = 0xC000, NES_DMC_ALIGN = 64 };

/* the lowest address a global's data may start at (0: any) */
static int32_t data_from(const Z51 *r, const Z51Sym *s)
{
    return r->profile->family == Z51_NES_FAMILY && s->kind == Z51_S_CONST &&
                   s->align >= NES_DMC_ALIGN && z51_sym_bank(s) == -1
               ? NES_DMC_FROM
               : 0;
}

/* the constants and the literals the code made */
static void gen_consts(Z51 *r, int bank)
{
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind == Z51_S_CONST && s->readonly && s->needed && z51_sym_bank(s) == bank) {
            r->unit = s->unit, data_part(r, s, bank);
        }
    }
    for (int i = 0; i < r->ndatas; i++) { /* (the list may grow) */
        if (z51_sym_bank(r->datas[i]) == bank) {
            data_part(r, r->datas[i], bank);
        }
    }
}

static void gen_data(Z51 *r, int bank)
{
    r->ctx_bank = bank, r->cur = NULL;
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        r->unit = s->unit;
        if (s->kind == Z51_S_VAR && !s->at && s->needed && z51_sym_bank(s) == bank) {
            data_part(r, s, bank);
        }
    }
    gen_consts(r, bank);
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
    int window = r->profile->banks->window;
    snprintf(buf, sizeof buf, "\taround %d,%d,@part%d.end-@part%d", window,
             window + r->profile->banks->size, n, n);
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

/* The paging's value in A given to the machine and kept in @bankm (it cannot be read): out to
 * the profile's port (BC kept), or written to its register in memory (the Sega mapper's) */
static void gen_paging(Z51 *r)
{
    char buf[120];
    const Z51Banks *b = r->profile->banks;
    if (b->port) {
        snprintf(buf, sizeof buf, "\tld (@bankm),a\n\tpush bc\n\tld bc,%d\n\tout (c),a\n\tpop bc",
                 (int)b->port);
    } else {
        snprintf(buf, sizeof buf, "\tld (@bankm),a\n\tld (%d),a", (int)b->reg);
    }
    z51_out_text(r, buf);
}

/* a call into another bank: the bank paged in around it, every register kept both ways (the
 * bank to go back to waits on the stack: recursion and the interrupt can go through it too).
 * The paging's value is @bankm's with its bank bits (0-2) the bank's (the 128K's 7FFDh; the
 * Gate Array's 7Fxxh, C4h-C7h), or the bank itself (the Sega mapper's FFFFh) */
static void gen_far(Z51 *r, Z51Fn *f)
{
    char buf[300];
    int part = z51_piece_begin(r, Z51_PIECE_CODE, 1, 0, true, -1);
    snprintf(buf, sizeof buf, "@far.%s:\t\t; %s in bank %d", f->s->label, f->s->name,
             z51_fn_bank(f));
    z51_out_line(r, buf);
    z51_out_text(r, z51_z80_family(r)->far_keep);
    if (r->profile->banks->mask == 0xFF) {
        snprintf(buf, sizeof buf, "\tld a,%d", z51_fn_bank(f));
    } else {
        snprintf(buf, sizeof buf, "\tld a,(@bankm)\n\tand %d\n\tor %d",
                 0xFF & ~r->profile->banks->mask, z51_fn_bank(f));
    }
    z51_out_text(r, buf);
    gen_paging(r);
    z51_out_text(r, z51_z80_family(r)->far_back);
    snprintf(buf, sizeof buf, "\tcall %s", f->s->label);
    z51_out_line(r, buf);
    z51_out_line(r, "\tjp @farret");
    snprintf(buf, sizeof buf, "@far.%s.@end:", f->s->label);
    z51_out_line(r, buf);
    z51_piece_end(r, part);
}

/* back from a bank: the one before paged in again */
static void gen_farret(Z51 *r)
{
    int part = z51_piece_begin(r, Z51_PIECE_CODE, 1, 0, true, -1);
    z51_out_line(r, "; back from a bank: the one before paged in again");
    z51_out_line(r, "@farret:");
    z51_out_text(r, z51_z80_family(r)->ret_take);
    gen_paging(r);
    z51_out_text(r, z51_z80_family(r)->ret_back);
    z51_out_line(r, "@farret.@end:");
    z51_piece_end(r, part);
}

/* the locals' area: functions never active together share this memory */
static void gen_locals(Z51 *r, bool holes)
{
    char buf[300];
    z51_out_line(r, "; the locals: functions never active together share this memory");
    int n = z51_piece_begin(r, Z51_PIECE_LOCALS, 1, 0, holes, -1);
    snprintf(buf, sizeof buf, "@locals:\tds %d", r->overlay);
    z51_out_line(r, buf);
    z51_piece_end(r, n);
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

/* data that may go in a hole (the memory always there's): with the code in the ROM only what is
 * never written (constants, literals) */
static bool hole_data(const Z51 *r, const Z51Sym *s)
{
    return z51_sym_bank(s) == -1 && ((s->kind == Z51_S_VAR && !r->in_rom) || s->readonly);
}

/* the interrupt's table at its page boundary (257 bytes, each the page after it: the bus may give
 * any one), before the interrupt fn where they point (r->im2_jp); before the table (an org not
 * at a page's start) and between it and the interrupt fn, holes the layout fills */
static void place_holes(Z51 *r)
{
    char buf[300];
    z51_out_line(r, "@code.end:");
    snprintf(buf, sizeof buf, "\torg %d", (int)r->org);
    z51_out_line(r, buf);
    z51_hole(r, r->im2_table - r->org);
    snprintf(buf, sizeof buf, "@im2table:\tds 257,%d", (r->im2_table >> 8) + 1);
    z51_out_line(r, buf);
    z51_hole(r, r->im2_jp - (r->im2_table + 257));
    snprintf(buf, sizeof buf, "\tassert $ == %d", (int)r->im2_jp);
    z51_out_line(r, buf);
    z51_out_line(r, "\torg @code.end");
}

/* Each CPU's start-up lines round the machine's (Z51Cpu's order): the interrupts held, given
 * back (the 6502's IRQ stays held: the NMI is the frame's), main called, the stop. */
static const Z51StartLines START_LINES[] = {
    { "\tdi", "\tei", "\tcall main", "\tdi\n\thalt" },
    { "\tsei", NULL, "\tjsr main", "\tjmp @stop" },
    { "\tsei", NULL, "\tjsr main", "\tjmp @stop" },
    /* the SM83's: the NOP read twice by HALT's bug */
    { "\tdi", "\tei", "\tcall main", "\tdi\n\thalt\n\tnop\n\tjr @stop" },
};
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(START_LINES) == Z51_CPU_COUNT, start_lines_by_cpu);

/* The start-up: the machine's, then main; its stop */
static void gen_start(Z51 *r)
{
    const Z51StartLines *lines = z51_startup(r)->lines ? z51_startup(r)->lines
                                                       : &START_LINES[r->profile->cpu];
    z51_out_line(r, "@start:");
    z51_startup(r)->load(r);
    z51_out_line(r, "@take:");   /* where a snapshot starts: with the loading done */
    z51_out_line(r, lines->hold);
    z51_startup(r)->start(r);
    if (lines->give) {
        z51_out_line(r, lines->give);
    }
    if (!r->module_allowed || z51_lookup(r, "main")) { /* (a module alone has none) */
        z51_out_line(r, lines->call);
    }
    z51_out_line(r, "@stop:"); /* main returned: the program stops here */
    z51_out_text(r, lines->stop);
    z51_startup(r)->loads(r);
}

/* ---- The code in the ROM (z51_set_code): the variables in the RAM ---------------------------- */

/* Whether a value the compiler knows is all zeros (none: zeros). */
static bool zero_value(const Z51Node *e)
{
    if (!e) {
        return true;
    }
    switch (e->kind) {
    case Z51_N_NUM: return e->value == 0;
    case Z51_N_STR:
        for (int i = 0; i < e->nbytes; i++) {
            if (e->bytes[i]) {
                return false;
            }
        }
        return true;
    case Z51_N_ARRAY:
    case Z51_N_LIT:
        if (e->kind == Z51_N_ARRAY && e->a) {
            return zero_value(e->a);
        }
        for (int i = 0; i < e->nargs; i++) {
            if (!zero_value(e->args[i])) {
                return false;
            }
        }
        return true;
    }
    return false;
}

/* A variable of the RAM: the start-up copies it from the ROM (`with_value`) or clears it */
static bool ram_var(const Z51Sym *s, bool with_value)
{
    return s->kind == Z51_S_VAR && !s->readonly && !s->at && s->needed &&
           z51_sym_bank(s) == -1 && (s->has_init && !zero_value(s->e)) == with_value;
}

/* @bankm has a first value: the bank shown at the start, which a call back from a bank pages in;
 * a NES mapper's is any (code runs in a bank only after a call paged it in) */
static bool bankm_init(const Z51 *r)
{
    return r->banks && !r->profile->mapper;
}

/* The variables with a value in the RAM, in their order there (z51_place's from the RAM's
 * start: the aligned first, the others in their gaps): the symbols' indices in order; their count.
 * @init has their values in the same order, at the same offsets (the copy is one block). */
static int ram_init_order(Z51 *r, int *order)
{
    int n = 0;
    int *sym = core_alloc(((size_t)r->nsyms + 1) * sizeof *sym);
    Z51PlaceItem *it = core_alloc(((size_t)r->nsyms + 1) * sizeof *it);
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (ram_var(s, true)) {
            sym[n] = i;
            it[n++] = (Z51PlaceItem){ z51_size_of(r, s->type), s->align ? s->align : 1, 0 };
        }
    }
    bool *done = core_alloc_zero((size_t)n + 1);
    int m = z51_place(it, n, done, r->profile->ram, NULL, order);
    for (int k = 0; k < m; k++) {
        order[k] = sym[order[k]];
    }
    core_free(sym), core_free(it), core_free(done);
    return m;
}

/* whether the start-up copies values to the RAM (@init: variables', a call through a pointer's
 * JP, @bankm's) */
static bool ram_has_init(const Z51 *r)
{
    for (int i = 0; i < r->nsyms; i++) {
        if (ram_var(r->syms[i], true)) {
            return true;
        }
    }
    return r->nram_jumps > 0 || bankm_init(r);
}

/* The values the start-up copies to the RAM (@init), in the ROM */
static void gen_rom_data(Z51 *r)
{
    char buf[300];
    r->ctx_bank = -1, r->cur = NULL;
    z51_out_line(r, "; the variables' values, copied to the RAM by the start-up");
    z51_out_line(r, "@init:");
    int *order = core_alloc(((size_t)r->nsyms + 1) * sizeof *order);
    for (int k = 0, n = ram_init_order(r, order); k < n; k++) {
        Z51Sym *s = r->syms[order[k]];
        snprintf(buf, sizeof buf, "\tds %s-@data-($-@init)", s->label);   /* (its alignment) */
        z51_out_line(r, buf);
        r->unit = s->unit;
        data_sym(r, s, false);
    }
    core_free(order);
    for (int i = 0; i < r->nram_jumps; i++) { /* (gen_ram's JPs) */
        z51_out_line(r, "\tdb 0xC3,0,0");
    }
    if (bankm_init(r)) {   /* (gen_ram's @bankm) */
        snprintf(buf, sizeof buf, "\tdb %d", r->profile->banks->start);
        z51_out_line(r, buf);
    }
}

/* After the variables (@data.end): on a 6502 the zero page's bytes (the generator's), then the
 * locals in the fast page while they fit there (the zero page, the SM83's HRAM), else in the
 * memory */
static void gen_locals_where(Z51 *r)
{
    bool zp = z51_m6(r), hram = r->overlay && r->fast_locals && !zp;
    if (zp) {
        z51_m6_zero_page(r);
    } else if (hram) {
        char buf[32];
        snprintf(buf, sizeof buf, "\torg %d", Z51_SM83_HRAM_LOCALS);
        z51_out_line(r, buf);
    }
    if (r->overlay && r->fast_locals) {
        gen_locals(r, false);
    }
    if (zp || hram) {
        z51_out_line(r, "\torg @data.end");
    }
    if (r->overlay && !r->fast_locals) {
        gen_locals(r, !r->in_rom);
    }
}

/* Whether the locals go in the fast page: the 6502's zero page with the generator's bytes, the
 * SM83's HRAM */
static bool locals_fast(const Z51 *r)
{
    return z51_m6(r) ? z51_m6_locals_fit(r)
           : r->profile->cpu == Z51_CPU_SM83
               ? r->overlay <= Z51_SM83_HRAM_END - Z51_SM83_HRAM_LOCALS
               : false;
}

/* The Z80 family's runtime's bytes in the RAM (not in its code: the ROM's): the turns left of
 * @divfix's and @sqrtfix's loops */
static void runtime_vars(Z51 *r)
{
    if (z51_m6(r)) {
        return;
    }
    if (r->use_divfix || r->use_divsfix) {
        z51_out_line(r, "@divfix.n:\tds 1");
    }
    if (r->use_sqrtfix) {
        z51_out_line(r, "@sqrtfix.n:\tds 1");
    }
}

/* The RAM: the variables (those with a value first, as @init has them; the cleared from @zero),
 * the machine's, the locals */
static void gen_ram(Z51 *r)
{
    char buf[300];
    snprintf(buf, sizeof buf, "\torg %d", (int)r->profile->ram);
    z51_out_line(r, buf);
    z51_out_line(r, "; the variables");
    z51_out_line(r, "@data:");
    int *order = core_alloc(((size_t)r->nsyms + 1) * sizeof *order);
    int ninit = ram_init_order(r, order);
    for (int k = 0; k < ninit; k++) {   /* (@init's order: placed here, not by the layout) */
        Z51Sym *s = r->syms[order[k]];
        if (s->align) {
            snprintf(buf, sizeof buf, "\talign %d", (int)s->align);
            z51_out_line(r, buf);
        }
        snprintf(buf, sizeof buf, "%s:\tds %d", s->label, z51_size_of(r, s->type));
        z51_out_line(r, buf);
    }
    core_free(order);
    for (int pass = 0; pass < 2; pass++) {
        if (pass) {
            z51_out_line(r, "@zero:");
        }
        for (int i = 0; pass && i < r->nsyms; i++) {
            Z51Sym *s = r->syms[i];
            if (!ram_var(s, false)) {
                continue;
            }
            int n = z51_piece_begin(r, Z51_PIECE_VARS, s->align, 0, false, -1);
            snprintf(buf, sizeof buf, "%s:\tds %d", s->label, z51_size_of(r, s->type));
            z51_out_line(r, buf);
            z51_piece_end(r, n);
        }
        for (int i = 0; !pass && i < r->nram_jumps; i++) { /* a call through a pointer's JP */
            snprintf(buf, sizeof buf, "%s:\tds 3", r->ram_jumps[i]);
            z51_out_line(r, buf);
        }
        if (r->banks && !z51_banks_apart(r) && pass == !bankm_init(r)) {   /* the bank paged in
                                                                         (gen_paging, @page) */
            z51_out_line(r, "@bankm:\tds 1");
        }
    }
    runtime_vars(r);
    z51_startup(r)->vars(r);
    z51_out_line(r, "@data.end:");
    gen_locals_where(r);
}

/* With the code in the ROM: the constants (in the code's region), its vectors, the values the
 * start-up copies, the start-up and the machine's tail, then the RAM's */
static void gen_rom(Z51 *r)
{
    r->ctx_bank = -1, r->cur = NULL;
    z51_out_line(r, "; the constants (with the code: they fill its gaps)");
    gen_consts(r, -1);
    z51_startup(r)->vectors(r);
    r->ram_init = ram_has_init(r);
    gen_rom_data(r);
    r->at = (Z51SourcePos){ -1, 0, 0 };
    r->ctx_bank = -1;
    gen_start(r);
    z51_startup(r)->tail(r);
    z51_out_line(r, "@rom.end:");
    gen_ram(r);
    z51_out_line(r, "@common.end:");
}

/* With the code in the RAM: the data, the locals and the machine's tail after the code */
static void gen_memory(Z51 *r)
{
    char buf[300];
    z51_out_line(r, "; the variables and the constants (with the code: they fill its gaps)");
    gen_data(r, -1);
    r->ctx_bank = -1;
    int part = around_begin(r);
    z51_out_line(r, "@vars:");   /* (what is always here: the bank paged in, the machine's) */
    if (r->banks) { /* the bank paged in, as the port has it (it cannot be read) */
        if (r->rom && r->profile->banks->kept) {   /* the ROM's (the 128's BANKM) */
            snprintf(buf, sizeof buf, "@bankm\tequ %d", (int)r->profile->banks->kept);
            z51_out_line(r, buf);
        } else {
            snprintf(buf, sizeof buf, "@bankm:\tdb %d,0", r->profile->banks->start);
            z51_out_line(r, buf);
        }
    }
    runtime_vars(r);
    z51_startup(r)->vars(r);
    z51_out_line(r, "@data.end:");
    around_end(r, part);
    gen_locals_where(r);
    part = around_begin(r);
    z51_startup(r)->tail(r);
    around_end(r, part);
    z51_out_line(
        r,
        "@common.end:"); /* where the memory always there ends: the stack is above (the summary) */
}

/* The Z80 family's runtime routines the code uses (the SM83's lines made from them, D-154) */
static void z80_runtime(Z51 *r)
{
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
    if (r->use_sincos) {
        r->use_mulfix = true; /* (the angle in turns) */
        z51_out_rt(r, rt_sincos);
    }
    if (r->use_sqrtfix) {
        z51_out_rt(r, rt_sqrtfix);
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
}

/* each CPU's runtime routines (Z51Cpu's order) */
static void (*const RUNTIME[])(Z51 *r) = { z80_runtime, z51_m6_runtime, z51_m6_runtime,
                                           z80_runtime };
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(RUNTIME) == Z51_CPU_COUNT, runtime_by_cpu);

void z51_gen_program(Z51 *r)
{
    char buf[600];
    r->at = (Z51SourcePos){ -1, 0, 0 };
    snprintf(buf, sizeof buf, "; Z51: %s", r->files[r->units[0].file].path);
    z51_out_line(r, buf);
    z51_startup(r)->device(r);
    r->fast_locals = locals_fast(r);
    r->m6_tmax[0] = r->m6_tmax[1] = r->m6_fa[0] = r->m6_fa[1] = 0;
    for (int i = 0; i < r->nfns; i++) {
        r->fns[i]->m6_far = 0;
    }
    memset(r->m6_brt, 0, sizeof r->m6_brt), memset(r->m6_birt, 0, sizeof r->m6_birt);
    r->m6_near_icall = r->m6_near_halt = false;
    /* the interrupt's table first, from the first page boundary (org's own, 8000h by default), the
     * interrupt fn where its entries point ((page + 1) * 257), and the rest of the code after it;
     * the holes round them hold pieces (place_holes, D-152). Under 8000h (the I register there
     * makes the 48K's screen snow) the table goes after the data, with a jump to the interrupt fn
     */
    r->im2_table = r->im2_jp = -1;
    r->npieces = r->nregions = r->nholes = 0, r->piece_open = -1, r->region_open = false;
    int32_t code = r->org;
    if (r->interrupt && z51_startup(r)->im2 && r->org >= 0x8000 &&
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
    if (!r->in_rom) {   /* (in the ROM after the code: it copies the variables, known then) */
        gen_start(r);
    }
    for (int i = 0; i < r->nfns; i++) {
        if (r->fns[i]->reach && !r->fns[i]->external && !r->fns[i]->is_inline &&
            !r->fns[i]->is_sig && z51_fn_bank(r->fns[i]) < 0 &&
            !(r->fns[i] == r->interrupt && r->im2_table >= 0)) {
            int n = z51_piece_begin(r, Z51_PIECE_CODE, 1, 0, true, -1);
            z51_gen_fn(r, r->fns[i]); /* only what the program uses */
            z51_piece_end(r, n);
        }
    }
    r->at = (Z51SourcePos){ -1, 0, 0 };
    r->cur = NULL, r->ctx_bank = -1;
    z51_out_line(r, "");
    if (!r->banks) {   /* (with banks after theirs: what their code calls too) */
        RUNTIME[r->profile->cpu](r);
    }
    for (int i = 0; i < r->nasm_files; i++) { /* import asm */
        int n = z51_piece_begin(r, Z51_PIECE_CODE, 1, 0, true, -1);
        snprintf(buf, sizeof buf, "\tinclude \"%s\"", r->asm_files[i]);
        z51_out_line(r, buf);
        z51_piece_end(r, n);
    }
    if (r->banks && !z51_m6(r)) {   /* (the 6502's after the banks') */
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
    need_named(r);
    /* each bank's code and data at its window (C000h, 4000h); then back to the memory always
     * there for its data (the banks' code may still add literals to it) */
    if (r->banks) {
        z51_out_line(r, "@common.code:");
        for (int b = 0; b < Z51_BANK_COUNT; b++) {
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
            r->cur = NULL;
            if (z51_m6(r) && z51_banks_apart(r)) {
                z51_m6_bank_code(r, b);
            }
            need_named(r);
            gen_data(r, b);
            snprintf(buf, sizeof buf, "@bank%d.end:", b);
            z51_out_line(r, buf);
            r->bank_to[b] = r->nmap;
        }
        snprintf(buf, sizeof buf, "\tpage %d", r->profile->banks->home);
        z51_out_line(r, buf);
        z51_out_line(r, "\torg @common.code");
        if (z51_m6(r)) {   /* (the calls the banks' code made too, its runtime) */
            z51_m6_fars(r);
        }
        RUNTIME[r->profile->cpu](r);
    }
    if (r->im2_table >= 0) {
        place_holes(r);
    }
    if (r->in_rom) {
        gen_rom(r);
    } else {
        gen_memory(r);
    }
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind != Z51_S_VAR || !s->at || !s->needed) {
            continue;
        }
        if (!s->has_init) {
            snprintf(buf, sizeof buf, "%s\tequ %d", s->label, (int)s->addr);
            z51_out_line(r, buf);
        } else if (r->in_rom) {
            z51_err_at(r, s->line, s->col,
                       "%s is at an address and has a value: with the code in the ROM nothing "
                       "puts it there (give it its value in main)", s->name);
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
