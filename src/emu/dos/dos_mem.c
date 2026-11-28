/*
 * emu/dos/dos_mem.c - Guest memory: copies, and the MCB chain.
 *
 * Memory blocks are the real thing: a chain of Memory Control Blocks in
 * conventional memory ('M' for each block, 'Z' for the last; owner PSP,
 * size in paragraphs, the owner's name from DOS 4), so programs that walk
 * the chain see what DOS keeps. Free blocks next to each other are merged
 * when an allocation walks over them, as DOS does. Strategies: first,
 * best and last fit.
 *
 * Upper memory (DOS=UMB): the UMBs the XMS driver gives (the EMM's) are
 * taken at boot and chained behind a system block ('SC', owner 8) at the
 * top of conventional memory, whose type says whether they are linked.
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

/* ---- Copies ------------------------------------------------------------ */

#define ONE_MB 0x100000u

/* Host pointer to [physical, physical + size) when it is all plain RAM,
 * else NULL (the hole below 1 MB, devices, past the end). */
static uint8_t *ram_at(Dos *d, uint32_t physical, uint32_t size)
{
    uint32_t end = physical + size;
    if (end < physical) {
        return NULL;
    }
    if (end <= PC_CONVENTIONAL_KB * 1024u || (physical >= ONE_MB && end <= d->m->ram_size)) {
        return d->m->ram + physical;
    }
    return NULL;
}

/* The guest's linear memory a page at a time, through the page tables (or
 * A20) as the CPU sees it: `fn` gets each piece's physical address, or
 * nothing where the page is not present (reads FFh, writes vanish). */
typedef void (*PieceFn)(Dos *d, uint32_t physical, bool present, uint32_t offset,
                        uint32_t size, void *user);

static void each_piece(Dos *d, uint32_t linear, uint32_t size, PieceFn fn, void *user)
{
    uint32_t done = 0;
    while (done < size) {
        uint32_t at = linear + done;
        uint32_t piece = X86_PAGE_SIZE - (at & X86_PAGE_MASK);
        uint32_t physical = 0;
        bool present;
        if (piece > size - done) {
            piece = size - done;
        }
        present = x86_cpu_physical(d->cpu, at, &physical);
        fn(d, physical, present, done, piece, user);
        done += piece;
    }
}

static void read_piece(Dos *d, uint32_t physical, bool present, uint32_t offset, uint32_t size,
                       void *user)
{
    uint8_t *out = (uint8_t *)user + offset;
    uint8_t *p = present ? ram_at(d, physical, size) : NULL;
    uint32_t i;
    if (p != NULL) {
        memcpy(out, p, size);
        return;
    }
    for (i = 0; i < size; i++) {
        out[i] = present ? x86_memmap_read8(&d->m->memory, physical + i) : 0xFF;
    }
}

typedef struct WriteJob {
    const uint8_t *data;   /* NULL: fill with `value` */
    uint8_t        value;
} WriteJob;

static void write_piece(Dos *d, uint32_t physical, bool present, uint32_t offset, uint32_t size,
                        void *user)
{
    const WriteJob *job = (const WriteJob *)user;
    uint8_t *p = present ? ram_at(d, physical, size) : NULL;
    uint32_t i;
    if (!present) {
        return;
    }
    if (p != NULL) {
        if (job->data != NULL) {
            memcpy(p, job->data + offset, size);
        } else {
            memset(p, job->value, size);
        }
        x86_memmap_touch(&d->m->memory, physical, size);   /* code loaded over code */
        return;
    }
    for (i = 0; i < size; i++) {
        x86_memmap_write8(&d->m->memory, physical + i,
                          job->data != NULL ? job->data[offset + i] : job->value);
    }
}

void dos_read_guest(Dos *d, uint32_t linear, void *out, uint32_t size)
{
    each_piece(d, linear, size, read_piece, out);
}

void dos_write_guest(Dos *d, uint32_t linear, const void *data, uint32_t size)
{
    WriteJob job;
    job.data = (const uint8_t *)data;
    job.value = 0;
    each_piece(d, linear, size, write_piece, &job);
}

void dos_fill_guest(Dos *d, uint32_t linear, uint8_t value, uint32_t size)
{
    WriteJob job;
    job.data = NULL;
    job.value = value;
    each_piece(d, linear, size, write_piece, &job);
}

void dos_copy_physical(Dos *d, uint32_t to, uint32_t from, uint32_t size)
{
    X86MemMap *map = &d->m->memory;
    uint8_t *t = ram_at(d, to, size), *f = ram_at(d, from, size);
    uint32_t i;
    if (size == 0) {
        return;
    }
    if (t != NULL && f != NULL) {
        memmove(t, f, size);   /* RAM on both sides */
        x86_memmap_touch(map, to, size);
        return;
    }
    if (to > from && to < from + size) {
        for (i = size; i-- > 0;) {   /* backwards over an overlap */
            x86_memmap_write8(map, to + i, x86_memmap_read8(map, from + i));
        }
    } else {
        for (i = 0; i < size; i++) {
            x86_memmap_write8(map, to + i, x86_memmap_read8(map, from + i));
        }
    }
}

/* The physical address of byte `offset` of a span, and how many bytes
 * from there stay physically contiguous (up to the page's end when the
 * span is linear); false for a page not present. */
static bool span_at(Dos *d, uint32_t base, bool linear, uint32_t offset, uint32_t *physical,
                    uint32_t *run)
{
    uint32_t at = base + offset;
    if (!linear) {
        *physical = at;
        *run = 0xFFFFFFFFu;
        return true;
    }
    *run = X86_PAGE_SIZE - (at & X86_PAGE_MASK);
    return x86_cpu_physical(d->cpu, at, physical);
}

void dos_copy_memory(Dos *d, uint32_t to, bool to_linear, uint32_t from, bool from_linear,
                     uint32_t size)
{
    uint32_t done = 0;
    if (!to_linear && !from_linear) {
        dos_copy_physical(d, to, from, size);
        return;
    }
    while (done < size) {
        uint32_t t, f, t_run, f_run, piece = size - done;
        bool t_ok = span_at(d, to, to_linear, done, &t, &t_run);
        bool f_ok = span_at(d, from, from_linear, done, &f, &f_run);
        piece = piece < t_run ? piece : t_run;
        piece = piece < f_run ? piece : f_run;
        if (t_ok && f_ok) {
            dos_copy_physical(d, t, f, piece);
        } else if (t_ok) {
            uint32_t i;
            for (i = 0; i < piece; i++) {
                x86_memmap_write8(&d->m->memory, t + i, 0xFF);
            }
        }
        done += piece;
    }
}

bool dos_read_string(Dos *d, uint32_t linear, char *out, size_t max)
{
    size_t i;
    for (i = 0; i + 1 < max; i++) {
        out[i] = (char)dos_peek8(d, linear + (uint32_t)i);
        if (out[i] == '\0') {
            return true;
        }
    }
    out[i] = '\0';
    return false;
}

/* ---- MCB chain --------------------------------------------------------- */

enum { MCB_TYPE = 0, MCB_OWNER = 1, MCB_SIZE = 3, MCB_NAME = 8 };

typedef struct Mcb {
    uint16_t seg;     /* of the MCB itself */
    uint8_t  type;    /* 'M' or 'Z' */
    uint16_t owner;
    uint16_t size;
} Mcb;

static bool mcb_read(const Dos *d, uint16_t seg, Mcb *out)
{
    uint32_t at = (uint32_t)seg << 4;
    out->seg = seg;
    out->type = dos_peek8(d, at + MCB_TYPE);
    out->owner = dos_peek16(d, at + MCB_OWNER);
    out->size = dos_peek16(d, at + MCB_SIZE);
    return out->type == 'M' || out->type == 'Z';
}

static void mcb_write(Dos *d, const Mcb *b)
{
    uint32_t at = (uint32_t)b->seg << 4;
    dos_poke8(d, at + MCB_TYPE, b->type);
    dos_poke16(d, at + MCB_OWNER, b->owner);
    dos_poke16(d, at + MCB_SIZE, b->size);
}

static uint16_t first_mcb(const Dos *d)
{
    return dos_peek16(d, dos_linear(DOS_SEG, DG_FIRST_MCB));
}

/* Makes a new MCB at `seg` (its name cleared). */
static void mcb_make(Dos *d, uint16_t seg, uint8_t type, uint16_t owner, uint16_t size)
{
    Mcb b;
    b.seg = seg;
    b.type = type;
    b.owner = owner;
    b.size = size;
    mcb_write(d, &b);
    dos_fill_guest(d, ((uint32_t)seg << 4) + 5, 0, 11);
}

void dos_mem_init(Dos *d, uint16_t first, uint16_t end)
{
    dos_poke16(d, dos_linear(DOS_SEG, DG_FIRST_MCB), first);
    mcb_make(d, first, 'Z', 0, (uint16_t)(end - first - 1));
}

/* Merges the free blocks that follow a free block into it. */
static void merge_free(Dos *d, Mcb *b)
{
    Mcb next;
    while (b->type == 'M' && mcb_read(d, (uint16_t)(b->seg + b->size + 1), &next) &&
           next.owner == 0) {
        b->size = (uint16_t)(b->size + next.size + 1);
        b->type = next.type;
    }
    mcb_write(d, b);
}

/* Cuts `b` to `paras`; the rest becomes a free block after it. */
static void split(Dos *d, Mcb *b, uint16_t paras)
{
    if (b->size > paras) {
        mcb_make(d, (uint16_t)(b->seg + paras + 1), b->type, 0, (uint16_t)(b->size - paras - 1));
        b->type = 'M';
        b->size = paras;
    }
    mcb_write(d, b);
}

/* The block after `b` in the chain; with `all`, also past the upper
 * memory's system block while it is unlinked. False at the end. */
static bool next_mcb(const Dos *d, const Mcb *b, bool all, Mcb *next)
{
    if (b->type == 'Z' && !(all && b->seg == d->umb_spacer && d->umb_spacer != 0)) {
        return false;
    }
    return mcb_read(d, (uint16_t)(b->seg + b->size + 1), next);
}

/* Searches the free blocks of [low, high) (MCB segments) for `paras` by
 * the strategy's fit; the largest free block seen. */
static bool search(Dos *d, uint16_t paras, uint32_t low, uint32_t high, unsigned fit, Mcb *found,
                   uint16_t *largest, unsigned *error)
{
    Mcb b;
    bool have = false;
    if (!mcb_read(d, first_mcb(d), &b)) {
        *error = DE_MCB;
        return false;
    }
    for (;;) {
        if (b.owner == 0 && b.seg >= low && b.seg < high) {
            merge_free(d, &b);
            if (b.size > *largest) {
                *largest = b.size;
            }
            if (b.size >= paras && (!have || fit >= 2 || (fit == 1 && b.size < found->size))) {
                *found = b;
                have = true;
            }
        }
        if (b.type == 'Z') {
            break;
        }
        if (!next_mcb(d, &b, false, &b)) {
            *error = DE_MCB;
            return false;
        }
    }
    *error = have ? 0 : DE_MEMORY;
    return have;
}

unsigned dos_mem_alloc(Dos *d, uint16_t paras, uint16_t owner, uint16_t *seg, uint16_t *largest)
{
    unsigned fit = d->strategy & 0x03, error = 0;
    bool high = d->umb_linked && (d->strategy & 0xC0) != 0;
    Mcb found = { 0, 0, 0, 0 };
    bool have = false;
    *largest = 0;
    if (high) {   /* upper memory first (80h), or only (40h) */
        have = search(d, paras, d->umb_spacer + 1u, 0x10000u, fit, &found, largest, &error);
    }
    if (!have && !(high && (d->strategy & 0x40)) && error != DE_MCB) {
        /* low memory: with upper memory linked and a low strategy the
         * whole chain, as DOS walks it */
        have = search(d, paras, 0, high && d->umb_spacer != 0 ? d->umb_spacer : 0x10000u, fit,
                      &found, largest, &error);
    }
    if (!have) {
        return error;
    }
    if (fit >= 2 && found.size > paras) {
        /* last fit: the top of the block */
        Mcb top;
        top.seg = (uint16_t)(found.seg + found.size - paras);
        top.type = found.type;
        top.owner = owner;
        top.size = paras;
        found.size = (uint16_t)(found.size - paras - 1);
        found.type = 'M';
        mcb_write(d, &found);
        mcb_make(d, top.seg, top.type, owner, paras);
        *seg = (uint16_t)(top.seg + 1);
        return 0;
    }
    split(d, &found, paras);
    found.owner = owner;
    mcb_write(d, &found);
    dos_fill_guest(d, ((uint32_t)found.seg << 4) + MCB_NAME, 0, 8);
    *seg = (uint16_t)(found.seg + 1);
    return 0;
}

/* ---- Upper memory -------------------------------------------------------- */

static void system_block(Dos *d, uint16_t seg, uint8_t type, uint16_t size)
{
    mcb_make(d, seg, type, 8, size);
    dos_write_guest(d, ((uint32_t)seg << 4) + MCB_NAME, "SC\0\0\0\0\0\0", 8);
}

void dos_mem_add_umbs(Dos *d)
{
    uint16_t segs[EMM_UMBS], sizes[EMM_UMBS], seg, largest;
    unsigned n = 0, i;
    Mcb last;
    d->umb_spacer = 0;
    d->umb_linked = false;
    while (n < EMM_UMBS) {   /* the largest each time, until none is left */
        if (dos_emm_umb_alloc(d, 0xFFFF, &seg, &largest) != XE_NONE &&
            (largest < 2 || dos_emm_umb_alloc(d, largest, &seg, &largest) != XE_NONE)) {
            break;
        }
        for (i = n; i > 0 && segs[i - 1] > seg; i--) {   /* by address */
            segs[i] = segs[i - 1];
            sizes[i] = sizes[i - 1];
        }
        segs[i] = seg;
        sizes[i] = largest;
        n++;
    }
    if (n == 0 || !mcb_read(d, first_mcb(d), &last)) {
        return;
    }
    while (last.type != 'Z' && next_mcb(d, &last, false, &last)) {
    }
    if (last.owner != 0 || last.size < 1) {
        return;
    }
    /* the last paragraph of conventional memory: the system block over the
     * hole, unlinked ('Z') */
    last.size = (uint16_t)(last.size - 1);
    last.type = 'M';
    mcb_write(d, &last);
    d->umb_spacer = (uint16_t)(last.seg + last.size + 1);
    system_block(d, d->umb_spacer, 'Z', (uint16_t)(segs[0] - d->umb_spacer - 1));
    for (i = 0; i < n; i++) {
        if (i + 1 < n) {   /* its last paragraph spans the gap to the next */
            uint16_t gap = (uint16_t)(segs[i] + sizes[i] - 1);
            mcb_make(d, segs[i], 'M', 0, (uint16_t)(sizes[i] - 2));
            system_block(d, gap, 'M', (uint16_t)(segs[i + 1] - gap - 1));
        } else {
            mcb_make(d, segs[i], 'Z', 0, (uint16_t)(sizes[i] - 1));
        }
    }
}

/* Links (or unlinks) upper memory: the system block's type. */
static unsigned link_umbs(Dos *d, bool linked)
{
    Mcb b;
    if (d->umb_spacer == 0 || !mcb_read(d, d->umb_spacer, &b)) {
        return DE_FUNCTION;
    }
    b.type = linked ? 'M' : 'Z';
    mcb_write(d, &b);
    d->umb_linked = linked;
    return 0;
}

unsigned dos_mem_free(Dos *d, uint16_t seg)
{
    Mcb b;
    if (!mcb_read(d, (uint16_t)(seg - 1), &b)) {
        return DE_BLOCK;
    }
    b.owner = 0;
    mcb_write(d, &b);
    return 0;
}

unsigned dos_mem_resize(Dos *d, uint16_t seg, uint16_t paras, uint16_t *largest)
{
    Mcb b, next;
    uint32_t avail;
    if (!mcb_read(d, (uint16_t)(seg - 1), &b)) {
        return DE_BLOCK;
    }
    avail = b.size;
    if (paras > b.size) {
        uint16_t at = (uint16_t)(b.seg + b.size + 1);
        uint8_t type = b.type;
        while (type == 'M' && mcb_read(d, at, &next) && next.owner == 0) {
            avail += next.size + 1u;
            type = next.type;
            at = (uint16_t)(next.seg + next.size + 1);
        }
        if (avail < paras) {
            *largest = (uint16_t)avail;
            return DE_MEMORY;
        }
        b.size = (uint16_t)avail;
        b.type = type;
    }
    split(d, &b, paras);
    return 0;
}

void dos_mem_free_owned(Dos *d, uint16_t owner)
{
    Mcb b;
    bool more = mcb_read(d, first_mcb(d), &b);
    while (more) {
        if (b.owner == owner) {
            b.owner = 0;
            mcb_write(d, &b);
        }
        more = next_mcb(d, &b, true, &b);   /* upper memory too, linked or not */
    }
}

void dos_mem_set_name(Dos *d, uint16_t seg, const char *name)
{
    uint32_t at = ((uint32_t)(seg - 1) << 4) + MCB_NAME;
    size_t i;
    for (i = 0; i < 8; i++) {
        dos_poke8(d, at + (uint32_t)i, *name != '\0' ? (uint8_t)*name++ : 0);
    }
}

void dos_mem_set_owner(Dos *d, uint16_t seg, uint16_t owner)
{
    dos_poke16(d, ((uint32_t)(seg - 1) << 4) + MCB_OWNER, owner);
}

uint16_t dos_mem_size(const Dos *d, uint16_t seg)
{
    Mcb b;
    return mcb_read(d, (uint16_t)(seg - 1), &b) ? b.size : 0;
}

/* ---- INT 21h ------------------------------------------------------------- */

DosStatus dos_int21_alloc(Dos *d, DosFrame *f)
{
    uint16_t seg, largest;
    unsigned e = dos_mem_alloc(d, (uint16_t)dos_r16(f, X86_EBX), d->psp, &seg, &largest);
    if (e != 0) {
        dos_set_r16(f, X86_EBX, largest);
        return dos_error(d, f, e);
    }
    dos_set_r16(f, X86_EAX, seg);
    return dos_ok(f);
}

DosStatus dos_int21_free(Dos *d, DosFrame *f)
{
    unsigned e = dos_mem_free(d, f->r.es);
    return e != 0 ? dos_error(d, f, e) : dos_ok(f);
}

DosStatus dos_int21_resize(Dos *d, DosFrame *f)
{
    uint16_t largest;
    unsigned e = dos_mem_resize(d, f->r.es, (uint16_t)dos_r16(f, X86_EBX), &largest);
    if (e != 0) {
        if (e == DE_MEMORY) {
            dos_set_r16(f, X86_EBX, largest);
        }
        return dos_error(d, f, e);
    }
    return dos_ok(f);
}

DosStatus dos_int21_strategy(Dos *d, DosFrame *f)
{
    switch (dos_r8(f, X86_AL)) {
    case 0x00:
        dos_set_r16(f, X86_EAX, d->strategy);
        return dos_ok(f);
    case 0x01: {
        unsigned strategy = dos_r8(f, X86_BL);
        if ((strategy & 0x03) == 3 || (strategy & 0x3C) != 0 || (strategy & 0xC0) == 0xC0) {
            return dos_error(d, f, DE_FUNCTION);
        }
        d->strategy = (uint8_t)strategy;
        return dos_ok(f);
    }
    case 0x02:
        dos_set_r8(f, X86_AL, d->umb_linked ? 1 : 0);
        return dos_ok(f);
    case 0x03:
        if (dos_r16(f, X86_EBX) > 1) {
            return dos_error(d, f, DE_FUNCTION);
        }
        if (d->umb_spacer == 0) {
            return dos_r16(f, X86_EBX) == 0 ? dos_ok(f) : dos_error(d, f, DE_FUNCTION);
        }
        return link_umbs(d, dos_r16(f, X86_EBX) != 0) == 0 ? dos_ok(f)
                                                          : dos_error(d, f, DE_MCB);
    default:
        return dos_error(d, f, DE_FUNCTION);
    }
}
